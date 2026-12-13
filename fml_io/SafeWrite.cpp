#include "SafeWrite.hpp"
#include "AtomicFile.hpp"
#include "../fml_core/Hash.hpp"
#include "../../third_party/json.hpp"
#include <stdexcept>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <unistd.h>
#include <fcntl.h>
#include <sys/file.h>
#endif

namespace fs = std::filesystem;

namespace fml {
namespace {

// Escapado minimo para JSON. Estas cadenas son rutas y etiquetas cortas, no
// texto libre, asi que no hace falta arrastrar una libreria entera.
std::string esc(const std::string& v) {
    std::string out;
    out.reserve(v.size());
    for (char c : v) {
        if      (c == '\\') out += "\\\\";
        else if (c == '"')  out += "\\\"";
        else if (c == '\n') out += "\\n";
        else                out += c;
    }
    return out;
}

std::string unesc(const std::string& v) {
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '\\' && i + 1 < v.size()) {
            ++i;
            out += (v[i] == 'n') ? '\n' : v[i];
        } else {
            out += v[i];
        }
    }
    return out;
}

std::string field(const std::string& line, const std::string& key) {
    const std::string pat = "\"" + key + "\":\"";
    const size_t a = line.find(pat);
    if (a == std::string::npos) return {};
    size_t i = a + pat.size();
    std::string out;
    while (i < line.size() && line[i] != '"') {
        if (line[i] == '\\' && i + 1 < line.size()) { out += line[i]; ++i; }
        out += line[i];
        ++i;
    }
    return unesc(out);
}

std::string readAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

bool readAllChecked(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !f.bad();
}

std::string uniqueToken() {
    static std::atomic<unsigned long long> sequence{0};
    const auto ticks = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    std::ostringstream out;
    out << std::hex << ticks << '-' << sequence.fetch_add(1, std::memory_order_relaxed);
    return out.str();
}

bool relativeInside(const fs::path& root, const fs::path& candidate,
                    fs::path& absoluteCandidate, fs::path& relative,
                    std::error_code& ec) {
    ec.clear();
    fs::path absoluteRoot = fs::absolute(root, ec);
    if (ec) return false;
    absoluteRoot = fs::weakly_canonical(absoluteRoot, ec);
    if (ec) return false;

    absoluteCandidate = candidate.is_absolute() ? candidate : absoluteRoot / candidate;
    absoluteCandidate = fs::absolute(absoluteCandidate, ec).lexically_normal();
    if (ec) return false;

    // La STL incluida con VS2019 puede hacer fallar weakly_canonical() cuando
    // el archivo final (o varias carpetas) aun no existe. Resolver primero el
    // ancestro existente conserva la defensa contra junctions/symlinks y luego
    // permite anexar lexicalmente la cola nueva. Esto habilita crear overrides
    // nuevos sin confundirlos con una salida de la raiz editable.
    fs::path existing = absoluteCandidate;
    std::vector<fs::path> missingTail;
    while (!fs::exists(existing, ec)) {
        if (ec || !existing.has_parent_path() || existing.parent_path() == existing)
            return false;
        missingTail.push_back(existing.filename());
        existing = existing.parent_path();
    }
    existing = fs::weakly_canonical(existing, ec);
    if (ec) return false;
    absoluteCandidate = existing;
    for (auto it = missingTail.rbegin(); it != missingTail.rend(); ++it)
        absoluteCandidate /= *it;
    absoluteCandidate = absoluteCandidate.lexically_normal();

    // std::filesystem::relative de MSVC puede devolver error para un archivo
    // final que aun no existe, aunque weakly_canonical haya resuelto bien su
    // padre. Comparar componentes canonicos evita ese falso rechazo y mantiene
    // la defensa contra `..` y junctions que escapan de la raiz.
    auto rootIt = absoluteRoot.begin();
    auto candidateIt = absoluteCandidate.begin();
    for (; rootIt != absoluteRoot.end(); ++rootIt, ++candidateIt) {
        if (candidateIt == absoluteCandidate.end()) return false;
        std::string rootPart = rootIt->generic_u8string();
        std::string candidatePart = candidateIt->generic_u8string();
#ifdef _WIN32
        std::transform(rootPart.begin(), rootPart.end(), rootPart.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        std::transform(candidatePart.begin(), candidatePart.end(), candidatePart.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
        if (rootPart != candidatePart) return false;
    }
    if (candidateIt == absoluteCandidate.end()) return false;  // no escribir la raiz misma
    relative.clear();
    for (; candidateIt != absoluteCandidate.end(); ++candidateIt)
        relative /= *candidateIt;
    return !relative.empty() && !relative.is_absolute();
}

std::string pathKey(const fs::path& path) {
    std::string key = path.lexically_normal().generic_u8string();
#ifdef _WIN32
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
#endif
    return key;
}

bool metadataInside(const fs::path& root,const fs::path& backup,DiagnosticSink& sink) {
    std::error_code ec;const auto absoluteRoot=fs::absolute(root,ec);if(ec)return false;
    const auto absoluteBackup=fs::absolute(backup,ec);if(ec)return false;
    for(const auto& candidate:{absoluteRoot/".fml"/"history.jsonl",absoluteRoot/".fml"/"transactions"/".guard",absoluteBackup/".guard"}) {
        fs::path resolved,relative;
        if(!relativeInside(absoluteRoot,candidate,resolved,relative,ec)) {
            sink.error("FML-SEC-504","backup or history path resolves outside the editable root",candidate.u8string());return false;
        }
    }
    return true;
}

bool relativeLexicallyInside(const fs::path& root, const fs::path& candidate,
                             fs::path& absoluteCandidate, fs::path& relative,
                             std::error_code& ec) {
    ec.clear();
    fs::path absoluteRoot = fs::absolute(root, ec).lexically_normal();
    if (ec) return false;
    absoluteCandidate = fs::absolute(candidate, ec).lexically_normal();
    if (ec) return false;

    auto rootIt = absoluteRoot.begin();
    auto candidateIt = absoluteCandidate.begin();
    for (; rootIt != absoluteRoot.end(); ++rootIt, ++candidateIt) {
        if (candidateIt == absoluteCandidate.end()) return false;
        std::string rootPart = rootIt->generic_u8string();
        std::string candidatePart = candidateIt->generic_u8string();
#ifdef _WIN32
        std::transform(rootPart.begin(), rootPart.end(), rootPart.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        std::transform(candidatePart.begin(), candidatePart.end(), candidatePart.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
        if (rootPart != candidatePart) return false;
    }
    if (candidateIt == absoluteCandidate.end()) return false;
    relative.clear();
    for (; candidateIt != absoluteCandidate.end(); ++candidateIt) relative /= *candidateIt;
    return !relative.empty() && !relative.is_absolute();
}

bool writeFile(const fs::path& path, const std::string& content,
               DiagnosticSink& sink, const char* openCode, const char* writeCode) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        sink.error(openCode, "no se pudo abrir el archivo temporal", path.u8string());
        return false;
    }
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
    file.flush();
    if (!file) {
        sink.error(writeCode, "fallo al escribir el archivo temporal", path.u8string());
        file.close();
        std::error_code ignored;
        fs::remove(path, ignored);
        return false;
    }
    file.close();
    return true;
}

// El reemplazo nunca elimina primero el destino. ReplaceFileW conserva el
// original si falla; rename tiene esa misma garantia en POSIX.
bool atomicReplace(const fs::path& temporary, const fs::path& target,
                   std::error_code& ec) {
    ec.clear();
#ifdef _WIN32
    std::error_code existsError;
    const bool exists = fs::exists(target, existsError);
    if (existsError) { ec = existsError; return false; }
    if (exists) {
        if (::ReplaceFileW(target.c_str(), temporary.c_str(), nullptr,
                           REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr))
            return true;
    } else if (::MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    ec = std::error_code(static_cast<int>(::GetLastError()), std::system_category());
    return false;
#else
    fs::rename(temporary, target, ec);
    return !ec;
#endif
}

void appendHistoryLine(std::ofstream& f, const fs::path& rel,
                       const fs::path& relBackup, const std::string& detail) {
    f << "{\"stamp\":\""    << esc(SafeWriter::timestamp())
      << "\",\"file\":\""   << esc(rel.generic_u8string())
      << "\",\"backup\":\"" << esc(relBackup.generic_u8string())
      << "\",\"detail\":\"" << esc(detail) << "\"}" << "\n";
}

void appendHistoryLine(const fs::path& root, const fs::path& rel,
                       const fs::path& relBackup, const std::string& detail) {
    std::error_code ec;
    const fs::path dir = root / ".fml";
    fs::create_directories(dir, ec);
    std::ofstream f(dir / "history.jsonl", std::ios::app | std::ios::binary);
    if (f) appendHistoryLine(f, rel, relBackup, detail);
}

// Una raiz editable ya creada y canonizada no cambia durante la sesion. Cada
// escritura segura volvia a crearla y a canonizarla -una consulta al disco por
// componente de la ruta-, y una importacion escribe cientos de archivos.
// Tambien se recuerda que su `.fml/` ya existe.
struct PreparedRoot {
    fs::path canonical;
    bool     historyDir = false;
};
std::mutex& preparedRootsMutex() {
    static std::mutex mutex;
    return mutex;
}
std::unordered_map<std::string, PreparedRoot>& preparedRoots() {
    static std::unordered_map<std::string, PreparedRoot> roots;
    return roots;
}

unsigned long long fnv1a64(const std::string& value) {
    unsigned long long hash = 1469598103934665603ull;
    for (unsigned char c : value) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    return hash;
}

void appendRecoveryField(std::string& out, const std::string& value) {
    out += std::to_string(value.size());
    out += '\n';
    out.append(value.data(), value.size());
    out += '\n';
}

}  // namespace

FileCommitResult commitSmallFile(const fs::path& requestedTarget,
    const std::string& content, const std::optional<std::string>& expected,
    size_t maxBytes) {
    if (content.size() > maxBytes || maxBytes > 16 * 1024 * 1024)
        return {FileCommitStatus::IoError, "preference size limit"};
    try {
        std::error_code ec;
        const fs::path target = fs::weakly_canonical(fs::absolute(requestedTarget), ec);
        if (ec || target.filename().empty()) return {FileCommitStatus::IoError, "invalid target"};
        fs::create_directories(target.parent_path(), ec);
        if (ec) return {FileCommitStatus::IoError, ec.message()};
#ifdef _WIN32
        std::wstring key = target.native();
        std::wstring folded(key.size(), L'\0');
        if (!key.empty() && LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
            key.data(), static_cast<int>(key.size()), folded.data(),
            static_cast<int>(folded.size()), nullptr, nullptr, 0)) key = std::move(folded);
        unsigned long long hash = 14695981039346656037ull;
        for (const wchar_t c : key) { hash ^= static_cast<unsigned int>(c); hash *= 1099511628211ull; }
        const std::wstring lockName = L"Local\\FML-FileCommit-" + std::to_wstring(hash);
        struct Lock {
            HANDLE handle = nullptr; bool acquired = false;
            ~Lock() { if (acquired) ReleaseMutex(handle); if (handle) CloseHandle(handle); }
        } lock;
        lock.handle = CreateMutexW(nullptr, FALSE, lockName.c_str());
        if (!lock.handle) return {FileCommitStatus::IoError, "could not create commit lock"};
        const DWORD waited = WaitForSingleObject(lock.handle, 0);
        if (waited == WAIT_TIMEOUT) return {FileCommitStatus::Busy, "another writer owns the target"};
        if (waited != WAIT_OBJECT_0 && waited != WAIT_ABANDONED)
            return {FileCommitStatus::IoError, "could not acquire commit lock"};
        lock.acquired = true;
#else
        struct Lock {
            int fd = -1;
            ~Lock() { if (fd >= 0) { flock(fd, LOCK_UN); close(fd); } }
        } lock;
        fs::path lockFile = target; lockFile += ".fml-write.lock";
        lock.fd = open(lockFile.c_str(), O_CREAT | O_RDWR, 0600);
        if (lock.fd < 0) return {FileCommitStatus::IoError, "could not open commit lock"};
        if (flock(lock.fd, LOCK_EX | LOCK_NB) != 0)
            return {FileCommitStatus::Busy, "another writer owns the target"};
        // Keep this lock inode; unlinking it would let a third writer bypass it.
#endif
        auto unchanged = [&]() -> FileCommitResult {
            std::error_code readError;
            const bool exists = fs::exists(target, readError);
            if (readError) return {FileCommitStatus::IoError, readError.message()};
            if (!exists) return {expected ? FileCommitStatus::Conflict : FileCommitStatus::Committed, {}};
            if (!expected) return {FileCommitStatus::Conflict, "target appeared"};
            std::ifstream in(target, std::ios::binary);
            if (!in) return {FileCommitStatus::IoError, "could not read target"};
            std::string current(maxBytes + 1, '\0');
            in.read(current.data(), static_cast<std::streamsize>(current.size()));
            if (in.bad()) return {FileCommitStatus::IoError, "could not read target"};
            current.resize(static_cast<size_t>(in.gcount()));
            return {current == *expected ? FileCommitStatus::Committed : FileCommitStatus::Conflict, {}};
        };
        auto checked = unchanged();
        if (!checked) return checked;
        struct Scratch {
            fs::path directory, file;
            ~Scratch() {
                std::error_code ignored;
                if (!file.empty()) fs::remove(file, ignored);
                if (!directory.empty()) fs::remove(directory, ignored);
            }
        } scratch;
        for (int attempt = 0; attempt < 16; ++attempt) {
            const auto candidate = target.parent_path() / fs::u8path(".fml-write-" + uniqueToken());
            if (fs::create_directory(candidate, ec)) { scratch.directory = candidate; break; }
            if (ec) return {FileCommitStatus::IoError, ec.message()};
        }
        if (scratch.directory.empty()) return {FileCommitStatus::IoError, "could not reserve temporary directory"};
        scratch.file = scratch.directory / "content.tmp";
        std::ofstream out(scratch.file, std::ios::binary | std::ios::trunc);
        if (!out) return {FileCommitStatus::IoError, "could not open temporary file"};
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        out.close();
        if (!out) return {FileCommitStatus::IoError, "could not finish temporary file"};
        checked = unchanged();
        if (!checked) return checked;
        if (!atomicReplace(scratch.file, target, ec))
            return {FileCommitStatus::IoError, ec.message()};
        return {FileCommitStatus::Committed, {}};
    } catch (const std::exception& error) {
        return {FileCommitStatus::IoError, error.what()};
    }
}

std::string SafeWriter::timestamp() {
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04d%02d%02d-%02d%02d%02d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

SafeWriter::SafeWriter(fs::path projectRoot, std::string sessionStamp)
    : m_root(std::move(projectRoot)), m_sessionStamp(std::move(sessionStamp)) {
    m_backupDir = m_root / ".fml" / "backups" / fs::u8path(m_sessionStamp);
}

bool SafeWriter::write(const fs::path& target, const std::string& content,
                       DiagnosticSink& sink) {
    if(m_batch)return m_batch->stage(target,content,false,sink);
    SafeWriteTransaction transaction(m_root, m_sessionStamp);
    transaction.add(target, content, m_detail);
    if (!transaction.commit(sink)) return false;
    m_written += transaction.filesWritten();
    return true;
}

namespace {
bool flushDurable(const fs::path& path) {
#ifdef _WIN32
    HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    const bool ok=FlushFileBuffers(file)!=FALSE;CloseHandle(file);return ok;
#else
    int file=::open(path.c_str(),O_RDWR);if(file<0)return false;bool ok=fsync(file)==0;::close(file);return ok;
#endif
}
struct TransactionLock {
#ifdef _WIN32
    HANDLE handle=nullptr;bool acquired=false;
    explicit TransactionLock(const fs::path& root) {
        auto key=sha256Hex(pathKey(root));std::wstring name=L"Local\\FML-Transaction-"+std::wstring(key.begin(),key.end());
        handle=CreateMutexW(nullptr,FALSE,name.c_str());if(!handle)return;
        auto result=WaitForSingleObject(handle,0);acquired=result==WAIT_OBJECT_0||result==WAIT_ABANDONED;
    }
    ~TransactionLock(){if(acquired)ReleaseMutex(handle);if(handle)CloseHandle(handle);}
#else
    int fd=-1;bool acquired=false;
    explicit TransactionLock(const fs::path& root){fd=::open((root/".fml/transactions/.lock").c_str(),O_CREAT|O_RDWR,0600);acquired=fd>=0 && flock(fd,LOCK_EX|LOCK_NB)==0;}
    ~TransactionLock(){if(fd>=0){if(acquired)flock(fd,LOCK_UN);::close(fd);}}
#endif
};
std::optional<std::string> fileHash(const fs::path& path,bool& valid) {
    std::error_code ec;bool exists=fs::exists(path,ec);valid=!ec;
    if(!valid || !exists)return {};
    auto hash=sha256File(path);valid=hash.has_value();return hash;
}
bool recoverTransactionsLocked(const fs::path& root,DiagnosticSink& sink) {
    const auto transactions=root/".fml/transactions";std::error_code ec;
    if(!fs::exists(transactions,ec))return !ec;
    struct Item {fs::path target,rollback,temp;std::optional<std::string> before,after;};
    try {
        size_t visited=0;
        for(fs::directory_iterator it(transactions,ec),end;!ec && it!=end;it.increment(ec)) {
            if(++visited>4096){sink.error("FML-SAVE-019","too many interrupted transactions",transactions.u8string());return false;}
            if(!it->is_directory(ec))continue;
            const auto dir=it->path(),journal=dir/"journal.json";
            if(!fs::exists(journal,ec))continue; // no replacements start without a journal
            if(fs::file_size(journal,ec)>16u*1024u*1024u || ec)throw std::runtime_error("invalid recovery journal size");
            fs::path resolved,relative;
            if(!relativeInside(root,journal,resolved,relative,ec))throw std::runtime_error("recovery journal leaves root");
            std::string text;if(!readAllChecked(journal,text))throw std::runtime_error("cannot read recovery journal");
            auto j=nlohmann::json::parse(text,[](int depth,nlohmann::json::parse_event_t,const nlohmann::json&){if(depth>16)throw std::runtime_error("recovery journal nesting limit");return true;});
            if(!j.is_object() || j.at("version")!=1 || !j.at("items").is_array() || j["items"].size()>65536)throw std::runtime_error("invalid recovery journal");
            const bool complete=fs::exists(dir/"complete",ec) && readAll(dir/"complete")=="FML-COMMIT-1";
            std::vector<Item> plan;std::unordered_set<std::string> targets;
            auto hashValue=[](const nlohmann::json& h)->std::optional<std::string>{
                if(h.is_null())return {};if(!h.is_string())throw std::runtime_error("invalid recovery fingerprint");
                auto value=h.get<std::string>();if(value.size()!=64 || value.find_first_not_of("0123456789abcdef")!=std::string::npos)throw std::runtime_error("invalid recovery fingerprint");return value;
            };
            for(size_t n=0;n<j["items"].size();++n) {
                const auto& row=j["items"][n];auto rel=fs::u8path(row.at("target").get<std::string>());
                if(rel.is_absolute() || rel.empty())throw std::runtime_error("invalid recovery target");
                Item item;
                if(!relativeInside(root,root/rel,item.target,relative,ec) || relative!=rel ||
                   relative.generic_u8string().rfind(".fml/",0)==0 || !targets.insert(pathKey(item.target)).second)throw std::runtime_error("unsafe recovery target");
                item.rollback=dir/rel;item.temp=item.target;item.temp+=fs::u8path(".fml-tmp-"+dir.filename().u8string()+"-"+std::to_string(n));
                item.before=hashValue(row.at("before"));item.after=hashValue(row.at("after"));
                bool valid=false;auto current=fileHash(item.target,valid);
                if(!complete && (!valid || (current!=item.before && current!=item.after))) {
                    sink.error("FML-SAVE-020","interrupted save conflicts with external edits; recovery files were retained",item.target.u8string());return false;
                }
                if(!complete && item.before){fs::path rb,rbr;
                    if(!relativeInside(dir,item.rollback,rb,rbr,ec))throw std::runtime_error("unsafe rollback path");
                    auto prior=fileHash(item.rollback,valid);if(!valid || prior!=item.before)throw std::runtime_error("recovery copy missing or changed");}
                plan.push_back(std::move(item));
            }
            if(!complete)for(auto at=plan.rbegin();at!=plan.rend();++at) {
                bool valid;auto current=fileHash(at->target,valid);
                if(!valid || (current!=at->before && current!=at->after))return false;
                if(current==at->before)continue;
                if(!at->before) {if(!fs::remove(at->target,ec)||ec)return false;}
                else {auto restore=at->target;restore+=fs::u8path(".fml-recover-"+dir.filename().u8string());
                    fs::copy_file(at->rollback,restore,fs::copy_options::none,ec);
                    if(ec || !flushDurable(restore) || !atomicReplace(restore,at->target,ec))return false;}
            }
            for(const auto& item:plan)fs::remove(item.temp,ec);
            fs::remove_all(dir,ec);if(ec)return false;
            if(!complete)sink.info("FML-SAVE-021","interrupted transaction recovered; previous documents restored",root.u8string());
        }
        return !ec;
    }catch(const std::exception& error){sink.error("FML-SAVE-022",std::string("recovery requires review: ")+error.what(),transactions.u8string());return false;}
}
}
bool SafeWriteTransaction::recoverInterrupted(const fs::path& projectRoot,DiagnosticSink& sink) {
    std::error_code ec;const auto root=fs::weakly_canonical(fs::absolute(projectRoot,ec),ec);
    if(ec || !metadataInside(root,root/".fml/backups",sink))return false;
    TransactionLock lock(root);if(!lock.acquired){sink.error("FML-SAVE-023","another window is saving this project",root.u8string());return false;}
    return recoverTransactionsLocked(root,sink);
}

SafeWriteTransaction::SafeWriteTransaction(fs::path projectRoot,
                                           std::string sessionStamp)
    : m_root(std::move(projectRoot)), m_sessionStamp(std::move(sessionStamp)) {}

void SafeWriteTransaction::add(fs::path target, std::string content,
                               std::string detail) {
    m_pending.push_back({std::move(target), std::move(content), std::move(detail), {}});
}

void SafeWriteTransaction::addCopy(fs::path target,fs::path source,std::string detail) {
    m_pending.push_back({std::move(target), {}, std::move(detail), std::move(source)});
}
void SafeWriteTransaction::expectUnchanged(fs::path target,std::optional<std::string> previous) {
    m_conditions.emplace_back(std::move(target),std::move(previous));
}
void SafeWriteTransaction::expectSourceUnchanged(fs::path source,std::uintmax_t size,fs::file_time_type modified) {
    m_sourceConditions.push_back({std::move(source),size,modified});
}

void SafeWriteTransaction::expectFingerprint(fs::path source,std::optional<std::string> hash) {m_fingerprints.emplace_back(std::move(source),std::move(hash));}

SafeWriter::Batch::Batch(SafeWriter& writer):m_writer(writer),m_parent(writer.m_batch){writer.m_batch=this;}
SafeWriter::Batch::~Batch(){m_writer.m_batch=m_parent;}
bool SafeWriter::Batch::stage(const fs::path& target,const std::string& content,bool remove,DiagnosticSink& sink) {
    if(m_done)return false;
    if(m_parent)return m_parent->stage(target,content,remove,sink);
    fs::path absolute,relative;std::error_code ec;
    if(!relativeInside(m_writer.m_root,target,absolute,relative,ec)){m_failed=true;sink.error("FML-SAVE-004","destination outside editable root",target.u8string());return false;}
    auto key=pathKey(absolute);auto found=m_changes.find(key);
    if(found==m_changes.end()) {
        bool valid;auto hash=fileHash(absolute,valid);if(!valid){m_failed=true;return false;}
        Change change;change.path=absolute;change.baseline=hash;
        found=m_changes.emplace(key,std::move(change)).first;
    }
    auto& change=found->second;change.content=content;change.source.clear();change.remove=remove;change.detail=m_writer.m_detail;return true;
}
bool SafeWriter::Batch::requireAbsent(const fs::path& target,DiagnosticSink& sink) {
    if(m_parent)return m_parent->requireAbsent(target,sink);
    if(!stage(target,{},false,sink))return false;
    fs::path absolute,relative;std::error_code ec;
    if(!relativeInside(m_writer.m_root,target,absolute,relative,ec))return false;
    auto& c=m_changes.at(pathKey(absolute));
    if(c.baseline){m_failed=true;sink.error("FML-SAVE-018","destination already exists",target.u8string());return false;}
    return true;
}
bool SafeWriter::copyFile(const fs::path& target,const fs::path& source,DiagnosticSink& sink) {
    if(m_batch)return m_batch->copy(target,source,sink);
    SafeWriter::Batch batch(*this);return batch.copy(target,source,sink) && batch.commit(sink);
}
bool SafeWriter::Batch::copy(const fs::path& target,const fs::path& source,DiagnosticSink& sink) {
    if(m_parent)return m_parent->copy(target,source,sink);
    if(!stage(target,{},false,sink))return false;
    fs::path absolute,relative;std::error_code ec;relativeInside(m_writer.m_root,target,absolute,relative,ec);
    bool valid;auto hash=fileHash(source,valid);if(!valid || !hash){m_failed=true;return false;}
    auto& change=m_changes.at(pathKey(absolute));change.source=source;change.sourceHash=std::move(hash);return true;
}
bool SafeWriter::Batch::commit(DiagnosticSink& sink) {
    if(m_done || m_failed)return false;
    if(m_parent){if(m_parent->m_failed)return false;m_done=true;return true;}
    SafeWriteTransaction tx(m_writer.m_root,m_writer.m_sessionStamp);
    for(const auto& pair:m_changes){const auto& c=pair.second;tx.expectFingerprint(c.path,c.baseline);
        if(c.remove)tx.addRemove(c.path,c.detail);else if(!c.source.empty()){tx.expectFingerprint(c.source,c.sourceHash);tx.addCopy(c.path,c.source,c.detail);}else tx.add(c.path,c.content,c.detail);}
    if(!tx.commit(sink))return false;
    m_writer.m_written+=tx.filesWritten();m_done=true;return true;
}

void SafeWriteTransaction::addRemove(fs::path target,std::string detail){m_pending.push_back({std::move(target),{},std::move(detail),{},true});}

bool SafeWriteTransaction::commit(DiagnosticSink& sink) {
    if (m_pending.empty()) return true;
    if(m_pending.size()>65536){sink.error("FML-SAVE-027","transaction file limit exceeded");return false;}

    struct PreparedWrite {
        PendingWrite* pending = nullptr;
        fs::path target;
        fs::path relative;
        fs::path temporary;
        fs::path rollback;
        fs::path permanentBackup;
        bool existed = false;
        std::optional<std::string> before,after;
    };

    std::error_code ec;
    fs::path absoluteRoot = fs::absolute(m_root, ec);
    if (ec) {
        sink.error("FML-SAVE-001", "no se pudo resolver la raiz editable: " + ec.message(),
                   m_root.u8string());
        return false;
    }
    const std::string rootKey = absoluteRoot.lexically_normal().u8string();
    bool rootKnown = false, historyDirReady = false;
    {
        std::lock_guard<std::mutex> lock(preparedRootsMutex());
        const auto known = preparedRoots().find(rootKey);
        if (known != preparedRoots().end()) {
            absoluteRoot = known->second.canonical;
            historyDirReady = known->second.historyDir;
            rootKnown = true;
        }
    }
    if (!rootKnown) {
        fs::create_directories(absoluteRoot, ec);
        if (ec) {
            sink.error("FML-SAVE-002", "no se pudo preparar la raiz editable: " + ec.message(),
                       absoluteRoot.u8string());
            return false;
        }
        absoluteRoot = fs::weakly_canonical(absoluteRoot, ec);
        if (ec) {
            sink.error("FML-SAVE-003", "no se pudo canonizar la raiz editable: " + ec.message(),
                       absoluteRoot.u8string());
            return false;
        }
        std::lock_guard<std::mutex> lock(preparedRootsMutex());
        preparedRoots()[rootKey].canonical = absoluteRoot;
    }

    const std::string token = uniqueToken();
    const fs::path transactionDir = absoluteRoot / ".fml" / "transactions" /
                                    fs::u8path(token);
    const fs::path backupDir = absoluteRoot / ".fml" / "backups" /
                               fs::u8path(m_sessionStamp);
    if(!metadataInside(absoluteRoot,backupDir,sink))return false;
    TransactionLock transactionLock(absoluteRoot);
    if(!transactionLock.acquired){sink.error("FML-SAVE-023","another window is saving this project",absoluteRoot.u8string());return false;}
    if(!recoverTransactionsLocked(absoluteRoot,sink))return false;
    std::vector<PreparedWrite> prepared;
    prepared.reserve(m_pending.size());
    std::unordered_set<std::string> destinations;
    std::vector<fs::path> createdDirectories;

    auto cleanup = [&] {
        std::error_code ignored;
        for (const PreparedWrite& item : prepared) fs::remove(item.temporary, ignored);
        fs::remove_all(transactionDir, ignored);
        for (auto at=createdDirectories.rbegin();at!=createdDirectories.rend();++at) fs::remove(*at,ignored);
    };

    auto unchanged = [&] {
        for(const auto& item:m_fingerprints){
            std::error_code check;bool exists=fs::exists(item.first,check);
            if(check || exists!=item.second.has_value())return false;
            if(exists){auto hash=sha256File(item.first);if(!hash || hash!=item.second)return false;}
        }
        for(const auto& condition:m_sourceConditions) {
            std::error_code checkError;const auto& source=condition.source;
            const auto size=fs::file_size(source,checkError);if(checkError || size!=condition.size)return false;
            const auto modified=fs::last_write_time(source,checkError);if(checkError || modified!=condition.modified)return false;
        }
        for(const auto& condition:m_conditions) {
            fs::path target,relative;std::error_code checkError;
            if(!relativeInside(absoluteRoot,condition.first,target,relative,checkError))return false;
            bool exists=fs::exists(target,checkError);if(checkError)return false;
            if(exists!=condition.second.has_value())return false;
            if(exists){std::string current;if(!readAllChecked(target,current) || current!=*condition.second)return false;}
        }
        return true;
    };
    if(!unchanged()){sink.error("FML-SAVE-018","destination changed; prepare the export again",absoluteRoot.u8string());cleanup();return false;}
    // Preflight: rutas, duplicados, temporales y copias de rollback. No se
    // reemplaza ningun destino antes de completar esta fase.
    for (size_t i = 0; i < m_pending.size(); ++i) {
        PendingWrite& pending = m_pending[i];
        PreparedWrite item;
        item.pending = &pending;
        if (!relativeInside(absoluteRoot, pending.target, item.target, item.relative, ec)) {
            sink.error("FML-SAVE-004", "destino fuera de la raiz editable",
                       pending.target.u8string());
            cleanup();
            return false;
        }
        if (!destinations.insert(pathKey(item.target)).second) {
            sink.error("FML-SAVE-005", "el mismo archivo aparece dos veces en la transaccion",
                       item.target.u8string());
            cleanup();
            return false;
        }

        std::vector<fs::path> missing;
        for (auto dir=item.target.parent_path();dir!=absoluteRoot && !fs::exists(dir,ec);dir=dir.parent_path()) {
            if(ec || dir==dir.parent_path()) break;
            missing.push_back(dir);
        }
        for(auto at=missing.rbegin();at!=missing.rend();++at)createdDirectories.push_back(*at);
        fs::create_directories(item.target.parent_path(), ec);
        if (ec) {
            sink.error("FML-SAVE-006", "no se pudo crear la carpeta destino: " + ec.message(),
                       item.target.parent_path().u8string());
            cleanup();
            return false;
        }
        item.existed = fs::exists(item.target, ec);
        if (ec || (item.existed && !fs::is_regular_file(item.target, ec))) {
            sink.error("FML-SAVE-007", "el destino no es un archivo regular",
                       item.target.u8string());
            cleanup();
            return false;
        }

        item.temporary = item.target;
        item.temporary += fs::u8path(".fml-tmp-" + token + "-" + std::to_string(i));
        bool staged = pending.remove;
        if(pending.remove) {}
        else if (!pending.source.empty()) {
            fs::copy_file(pending.source,item.temporary,fs::copy_options::none,ec);
            staged = !ec;
            if(!staged)sink.error("FML-SAVE-008","could not stage source: "+ec.message(),pending.source.u8string());
        } else staged = writeFile(item.temporary, pending.content, sink,"FML-SAVE-008", "FML-SAVE-009");
        if (!staged) {
            fs::remove(item.temporary,ec);
            cleanup();
            return false;
        }

        if (item.existed) {
            item.rollback = transactionDir / item.relative;
            fs::create_directories(item.rollback.parent_path(), ec);
            if (ec) {
                sink.error("FML-SAVE-010", "no se pudo preparar el rollback: " + ec.message(),
                           item.rollback.parent_path().u8string());
                prepared.push_back(std::move(item));
                cleanup();
                return false;
            }
            fs::copy_file(item.target, item.rollback, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                sink.error("FML-SAVE-011", "no se pudo copiar el estado previo: " + ec.message(),
                           item.target.u8string());
                prepared.push_back(std::move(item));
                cleanup();
                return false;
            }

            item.permanentBackup = pending.remove ? backupDir / ".deleted" / fs::u8path(token) / item.relative : backupDir / item.relative;
            if (!fs::exists(item.permanentBackup, ec)) {
                fs::create_directories(item.permanentBackup.parent_path(), ec);
                if (!ec)
                    fs::copy_file(item.rollback, item.permanentBackup,
                                  fs::copy_options::overwrite_existing, ec);
                if (ec) {
                    sink.error("FML-SAVE-012", "no se pudo crear la copia permanente: " +
                               ec.message(), item.permanentBackup.u8string());
                    prepared.push_back(std::move(item));
                    cleanup();
                    return false;
                }
            }
        }
        bool valid=true;
        item.before=fileHash(item.target,valid);
        if(!valid || (item.existed && sha256File(item.rollback)!=item.before)){prepared.push_back(std::move(item));cleanup();return false;}
        if(!pending.remove){item.after=sha256File(item.temporary);if(!item.after || !flushDurable(item.temporary)){prepared.push_back(std::move(item));cleanup();return false;}}
        if(item.existed && !flushDurable(item.rollback)){prepared.push_back(std::move(item));cleanup();return false;}
        prepared.push_back(std::move(item));
    }

    if(!unchanged() || !metadataInside(absoluteRoot,backupDir,sink)){sink.error("FML-SAVE-018","destination changed while preparing; export cancelled",absoluteRoot.u8string());cleanup();return false;}
    nlohmann::json journal={{"version",1},{"items",nlohmann::json::array()}};
    for(const auto& item:prepared) {
        if(item.relative.generic_u8string().rfind(".fml/",0)==0){sink.error("FML-SAVE-024","transaction destinations cannot use internal recovery metadata",item.target.u8string());cleanup();return false;}
        journal["items"].push_back({{"target",item.relative.generic_u8string()},
            {"before",item.before?nlohmann::json(*item.before):nlohmann::json(nullptr)},
            {"after",item.after?nlohmann::json(*item.after):nlohmann::json(nullptr)}});
    }
    fs::create_directories(transactionDir,ec);
    const auto journalPath=transactionDir/"journal.json";
    auto journalText=journal.dump();
    if(journalText.size()>16u*1024u*1024u || !writeFile(journalPath,journalText,sink,"FML-SAVE-025","FML-SAVE-025") || !flushDurable(journalPath)){cleanup();return false;}
    try{if(m_observer)m_observer(0);}catch(...){cleanup();return false;}
    size_t committed = 0;
    for (; committed < prepared.size(); ++committed) {
        PreparedWrite& item = prepared[committed];
        bool valid;const auto current=fileHash(item.target,valid);
        bool applied=false;
        if(valid && current==item.before) {
            if(item.pending->remove){fs::remove(item.target,ec);applied=!ec;}
            else applied=atomicReplace(item.temporary,item.target,ec);
        } else ec=std::make_error_code(std::errc::state_not_recoverable);
        if(applied){try{if(m_observer)m_observer(committed+1);}catch(...){recoverTransactionsLocked(absoluteRoot,sink);return false;}continue;}

        sink.error("FML-SAVE-013", "fallo el commit; se inicia rollback: " + ec.message(),
                   item.target.u8string());
        bool rollbackOk = true;
        for (size_t r = committed; r > 0; --r) {
            PreparedWrite& previous = prepared[r - 1];
            bool valid;const auto now=fileHash(previous.target,valid);
            if(!valid || now!=previous.after){rollbackOk=false;sink.error("FML-SAVE-020","rollback conflicts with external edits; recovery retained",previous.target.u8string());continue;}
            if (!previous.existed) {
                std::error_code removeError;
                fs::remove(previous.target, removeError);
                if (removeError) {
                    rollbackOk = false;
                    sink.error("FML-SAVE-014", "no se pudo retirar un archivo nuevo durante rollback: " +
                               removeError.message(), previous.target.u8string());
                }
                continue;
            }

            fs::path restoreTemp = previous.target;
            restoreTemp += fs::u8path(".fml-rollback-" + token);
            std::error_code restoreError;
            fs::copy_file(previous.rollback, restoreTemp,
                          fs::copy_options::overwrite_existing, restoreError);
            if (!restoreError) atomicReplace(restoreTemp, previous.target, restoreError);
            if (restoreError) {
                rollbackOk = false;
                sink.error("FML-SAVE-015", "no se pudo restaurar durante rollback: " +
                           restoreError.message(), previous.target.u8string());
                fs::remove(restoreTemp, restoreError);
            }
        }
        if(rollbackOk)cleanup(); // Failed rollback retains its durable journal and copies.
        if (rollbackOk)
            sink.info("FML-SAVE-016", "rollback completado; el proyecto conserva su estado anterior",
                      absoluteRoot.u8string());
        return false;
    }

    if(!writeFile(transactionDir/"complete","FML-COMMIT-1",sink,"FML-SAVE-026","FML-SAVE-026") || !flushDurable(transactionDir/"complete")) {
        sink.error("FML-SAVE-026","commit marker failed; recovery retained",transactionDir.u8string());return false;
    }
    {
        // Un historial abierto una vez por transaccion, no una vez por archivo.
        const fs::path historyDir = absoluteRoot / ".fml";
        auto openHistory = [&] {
            return std::ofstream(historyDir / "history.jsonl", std::ios::app | std::ios::binary);
        };
        if (!historyDirReady) fs::create_directories(historyDir, ec);
        ec.clear();
        std::ofstream history = openHistory();
        if (!history && historyDirReady) {
            // Recordado como creado, pero alguien lo borro durante la sesion.
            fs::create_directories(historyDir, ec);
            ec.clear();
            history = openHistory();
        }
        if (history && !historyDirReady) {
            std::lock_guard<std::mutex> lock(preparedRootsMutex());
            preparedRoots()[rootKey].historyDir = true;
        }
        if (history) for (const PreparedWrite& item : prepared) {
            fs::path relativeBackup;
            if (item.existed) {
                relativeBackup = fs::relative(item.permanentBackup, absoluteRoot, ec);
                if (ec) { ec.clear(); relativeBackup = item.permanentBackup; }
            }
            appendHistoryLine(history, item.relative, relativeBackup,
                              item.pending->detail);
        }
    }
    m_written += prepared.size();
    cleanup();
    sink.info("FML-SAVE-017", "transaccion de guardado completada (" +
              std::to_string(prepared.size()) + " archivos)", absoluteRoot.u8string());
    return true;
}

bool SafeWriter::removeFile(const fs::path& target, DiagnosticSink& sink) {
    if(m_batch)return m_batch->stage(target,{},true,sink);
    if(!metadataInside(m_root,m_backupDir,sink))return false;
    std::error_code ec;
    fs::path absoluteTarget, rel;
    if (!relativeInside(m_root, target, absoluteTarget, rel, ec)) {
        sink.error("FML-SEC-501", "se rechazo borrar fuera de la raiz editable",
                   target.u8string());
        return false;
    }
    const bool exists = fs::exists(absoluteTarget, ec);
    if (ec) {
        sink.error("FML-5021", "no se pudo comprobar el archivo: " + ec.message(), target.u8string());
        return false;
    }
    if (!exists) return true;
    const fs::path requested = target.is_absolute() ? target : m_root / target;
    const auto status = fs::symlink_status(requested, ec);
    if (ec || !fs::is_regular_file(status)) {
        sink.error("FML-5021", "solo se pueden borrar archivos regulares, no enlaces ni carpetas", target.u8string());
        return false;
    }

    // Preserve the session baseline AND the actual revision being deleted.
    // Moving into the backup also avoids the copy-then-delete window: a changed
    // source cannot disappear without its bytes reaching a recovery location.
    fs::path backup = m_backupDir / rel;
    const bool baselineExists = fs::exists(backup, ec);
    if (ec) return false;
    if (baselineExists)
        backup = m_root / ".fml" / "deletions" / fs::u8path(m_sessionStamp) /
                 fs::u8path(uniqueToken()) / rel;
    if (!metadataInside(m_root, backup.parent_path(), sink)) return false;
    fs::create_directories(backup.parent_path(), ec);
    if (ec) {
        sink.error("FML-5020", "no se pudo crear la carpeta de copias: " + ec.message(), backup.parent_path().u8string());
        return false;
    }
    // Do not fall back to deleting the source when a rename is blocked or
    // crosses filesystems. Failure must leave the original available.
    fs::rename(absoluteTarget, backup, ec);
    if (ec) {
        sink.error("FML-5022", "no se pudo mover el archivo a su respaldo: " + ec.message(), absoluteTarget.u8string());
        return false;
    }

    fs::path relBackup = fs::relative(backup, m_root, ec);
    if (ec) { ec.clear(); relBackup = backup; }
    appendHistory(rel, relBackup);
    sink.info("FML-5023", "borrado con copia de seguridad", backup.u8string());
    return true;
}

bool SafeWriter::removeEmptyDirectory(const fs::path& target, DiagnosticSink& sink) {
    std::error_code ec;
    fs::path absoluteTarget, relative;
    if (!relativeInside(m_root, target, absoluteTarget, relative, ec)) {
        sink.error("FML-SEC-501", "se rechazo borrar una carpeta fuera de la raiz editable", target.u8string());
        return false;
    }
    // A directory-only OS operation cannot remove a file that appeared after
    // enumeration, even if the directory path was replaced in the meantime.
#ifdef _WIN32
    if (!RemoveDirectoryW(absoluteTarget.c_str()))
        ec = std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
    if (::rmdir(absoluteTarget.c_str()) != 0)
        ec = std::error_code(errno, std::generic_category());
#endif
    if (ec) {
        sink.error("FML-5024", "se conserva la carpeta: no esta vacia o no se pudo retirar: " + ec.message(), target.u8string());
        return false;
    }
    return true;
}

void SafeWriter::appendHistory(const fs::path& rel, const fs::path& relBackup) {
    appendHistoryLine(m_root, rel, relBackup, m_detail);
}

std::vector<SafeWriter::HistoryEntry> SafeWriter::readHistory(const fs::path& root,
                                                              size_t maxEntries) {
    std::vector<HistoryEntry> out;
    std::ifstream f(root / ".fml" / "history.jsonl", std::ios::binary);
    if (!f) return out;
    std::string line;
    while (std::getline(f, line)) {
        if (line.find("\"file\"") == std::string::npos) continue;
        HistoryEntry e;
        e.stamp  = field(line, "stamp");
        e.file   = field(line, "file");
        e.backup = field(line, "backup");
        e.detail = field(line, "detail");
        if (!e.file.empty()) out.push_back(std::move(e));
    }
    std::reverse(out.begin(), out.end());   // mas recientes primero
    if (out.size() > maxEntries) out.resize(maxEntries);
    return out;
}

bool SafeWriter::restore(const fs::path& root, const HistoryEntry& e, DiagnosticSink& sink) {
    std::error_code ec;
    fs::path target, targetRelative;
    if (!relativeInside(root, root / fs::u8path(e.file), target, targetRelative, ec)) {
        sink.error("FML-SEC-502", "el historial apunta fuera de la raiz editable", e.file);
        return false;
    }

    // Una entrada sin backup representa un archivo que no existia antes del
    // guardado. Restaurarla significa retirarlo de forma reversible.
    if (e.backup.empty()) {
        SafeWriter writer(root, timestamp() + "-restore-created");
        writer.setDetail("restaurar creacion de " + e.stamp);
        return writer.removeFile(target, sink);
    }

    fs::path backup, backupRelative;
    if (!relativeInside(root, root / fs::u8path(e.backup), backup, backupRelative, ec)) {
        sink.error("FML-SEC-503", "la copia del historial apunta fuera de la raiz editable",
                   e.backup);
        return false;
    }

    if (!fs::exists(backup, ec)) {
        sink.error("FML-5010", "la copia de seguridad ya no existe", backup.u8string());
        return false;
    }

    // Antes de restaurar se guarda el estado ACTUAL: revertir tambien es
    // reversible. Nunca se pierde trabajo por deshacer de mas.
    std::string current;
    if (fs::exists(target, ec) && readAllChecked(target, current)) {
        SafeWriter pre(root, timestamp() + "-pre-restore");
        pre.setDetail("estado previo a restaurar");
        pre.write(target, current, sink);
    }

    std::string content;
    if (!readAllChecked(backup, content)) {
        sink.error("FML-5011", "no se pudo leer la copia", backup.u8string());
        return false;
    }

    SafeWriter w(root, timestamp() + "-restore");
    w.setDetail("restaurado desde " + e.stamp);
    return w.write(target, content, sink);
}

Result<RecoveryArchive> readRecoverySnapshot(const fs::path& path,bool metadataOnly) {
    try {
        std::error_code ec;auto bytes=fs::file_size(path,ec);
        if(ec || bytes>72ull*1024*1024)return Result<RecoveryArchive>::fail("Recovery copy is unreadable or exceeds its size limit.");
        std::ifstream file(path,std::ios::binary);if(!file)return Result<RecoveryArchive>::fail("Could not read the recovery copy.");
        std::string text;
        if(metadataOnly){text.resize(static_cast<size_t>(std::min<std::uintmax_t>(bytes,32768)));file.read(text.data(),text.size());text.resize(static_cast<size_t>(file.gcount()));}
        else {text.assign(std::istreambuf_iterator<char>(file),{});if(file.bad())return Result<RecoveryArchive>::fail("Could not read the recovery copy.");}
        size_t pos=0;
        auto line=[&](){auto end=text.find('\n',pos);if(end==std::string::npos || end-pos>32)throw std::runtime_error("invalid recovery length");auto value=text.substr(pos,end-pos);pos=end+1;return value;};
        auto length=[&](){auto value=line();if(value.empty() || value.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("invalid recovery length");
            size_t n=0;for(char c:value){if(n>(72ull*1024*1024-static_cast<unsigned>(c-'0'))/10)throw std::runtime_error("recovery length overflow");n=n*10+static_cast<unsigned>(c-'0');}return n;};
        auto field=[&](size_t cap){auto n=length();if(n>cap || n>text.size()-pos || text.size()-pos-n<1 || text[pos+n]!='\n')throw std::runtime_error("truncated recovery field");auto value=text.substr(pos,n);pos+=n+1;return value;};
        auto header=line();const bool v2=header=="FML-RECOVERY-V2";
        if(!v2 && header!="FML-RECOVERY-V1")throw std::runtime_error("unknown recovery format");
        RecoveryArchive out;out.path=path;out.session=field(128);out.logicalKey=field(16384);out.projectRoot=field(4096);
        const auto count=length();if(count==0 || count>4096)throw std::runtime_error("recovery document count limit");out.documentCount=count;
        if(metadataOnly)return Result<RecoveryArchive>::ok(std::move(out));
        size_t total=0;std::unordered_set<std::string> paths;
        for(size_t i=0;i<count;++i){
            RecoveryDocument doc;doc.virtualPath=field(4096);doc.content=field(16u*1024u*1024u);if(v2)doc.baselineHash=field(64);
            const auto virtualPath=fs::u8path(doc.virtualPath);
            if(virtualPath.empty() || virtualPath.has_root_path() || doc.virtualPath.find('\0')!=std::string::npos || doc.virtualPath.find('\\')!=std::string::npos || doc.virtualPath.find(':')!=std::string::npos)
                throw std::runtime_error("unsafe recovery document path");
            for(const auto& part:virtualPath)if(part==".." || part==".")throw std::runtime_error("unsafe recovery document path");
            if(!paths.insert(pathKey(virtualPath)).second)throw std::runtime_error("duplicate recovery document");
            total+=doc.content.size();if(total>64u*1024u*1024u)throw std::runtime_error("recovery payload limit");
            if(!doc.baselineHash.empty() && (doc.baselineHash.size()!=64 || doc.baselineHash.find_first_not_of("0123456789abcdef")!=std::string::npos))throw std::runtime_error("invalid recovery baseline");
            out.documents.push_back(std::move(doc));
        }
        if(v2){auto footer=pos;const auto hash=field(64);if(pos!=text.size())throw std::runtime_error("trailing recovery data");text.resize(footer);
            if(hash!=sha256Hex(text))throw std::runtime_error("Recovery integrity check failed.");out.integrityVerified=true;
        } else if(pos!=text.size())throw std::runtime_error("trailing recovery data");
        return Result<RecoveryArchive>::ok(std::move(out));
    }catch(const std::exception& e){return Result<RecoveryArchive>::fail(e.what());}
    catch(...){return Result<RecoveryArchive>::fail("Could not decode the recovery copy.");}
}

bool writeRecoverySnapshot(const fs::path& recoveryRoot,
                           const std::string& sessionStamp,
                           const std::string& logicalKey,
                           const std::string& projectRoot,
                           const std::vector<RecoveryDocument>& documents,
                           DiagnosticSink& sink,
                           fs::path* writtenPath) {
    if(sessionStamp.empty() || sessionStamp.size()>128 || sessionStamp.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")!=std::string::npos || logicalKey.size()>16384 || projectRoot.size()>4096) {
        sink.error("FML-RECOVERY-009","invalid recovery identity");return false;
    }
    if(documents.size()>4096){sink.error("FML-RECOVERY-009","recovery document count limit");return false;}
    size_t total=0;std::unordered_set<std::string> paths;
    for(const auto& doc:documents){
        const auto path=fs::u8path(doc.virtualPath);bool safe=!doc.virtualPath.empty() && doc.virtualPath.size()<=4096 && !path.has_root_path() && doc.virtualPath.find('\\')==std::string::npos && doc.virtualPath.find(':')==std::string::npos && doc.virtualPath.find('\0')==std::string::npos;
        for(const auto& part:path)if(part==".."||part==".")safe=false;
        if(!safe || !paths.insert(pathKey(path)).second || doc.content.size()>16u*1024u*1024u || total>64u*1024u*1024u-doc.content.size()) {sink.error("FML-RECOVERY-009","recovery payload/path limit");return false;}total+=doc.content.size();
        if(!doc.baselineHash.empty() && (doc.baselineHash.size()!=64 || doc.baselineHash.find_first_not_of("0123456789abcdef")!=std::string::npos)){sink.error("FML-RECOVERY-009","invalid recovery baseline");return false;}
    }
    if (documents.empty()) {
        sink.error("FML-RECOVERY-001", "no hay documentos para recuperar");
        return false;
    }

    std::error_code ec;
    fs::create_directories(recoveryRoot, ec);
    if (ec) {
        sink.error("FML-RECOVERY-002", "no se pudo crear la carpeta de recuperacion: " +
                   ec.message(), recoveryRoot.u8string());
        return false;
    }

    std::ostringstream name;
    name << sha256Hex(logicalKey);
    const fs::path sessionDir = recoveryRoot / fs::u8path(sessionStamp);
    fs::create_directories(sessionDir, ec);
    if (ec) {
        sink.error("FML-RECOVERY-003", "no se pudo preparar la sesion de recuperacion: " +
                   ec.message(), sessionDir.u8string());
        return false;
    }
    const fs::path target = sessionDir / fs::u8path(name.str() + ".fml-recovery");
    fs::path absoluteTarget, relative;
    // recoveryRoot lo crea la propia aplicacion fuera del mod. Se usa una
    // comprobacion lexical porque algunos entornos restringidos de Windows
    // niegan weakly_canonical sobre LOCALAPPDATA aunque permitan escribir ahi.
    if (!relativeLexicallyInside(recoveryRoot, target, absoluteTarget, relative, ec)) {
        sink.error("FML-SEC-504", "se rechazo un snapshot fuera de recoveryRoot; root=" +
                   recoveryRoot.u8string() + ", resolved=" + absoluteTarget.u8string() +
                   (ec ? ", error=" + ec.message() : std::string()),
                   target.u8string());
        return false;
    }

    std::string archive = "FML-RECOVERY-V2\n";
    appendRecoveryField(archive, sessionStamp);
    appendRecoveryField(archive, logicalKey);
    appendRecoveryField(archive, projectRoot);
    archive += std::to_string(documents.size()) + "\n";
    for (const RecoveryDocument& document : documents) {
        appendRecoveryField(archive, document.virtualPath);
        appendRecoveryField(archive, document.content);
        appendRecoveryField(archive, document.baselineHash);
    }
    appendRecoveryField(archive,sha256Hex(archive));

    fs::path temporary = absoluteTarget;
    temporary += fs::u8path(".tmp-" + uniqueToken());
    if (!writeFile(temporary, archive, sink, "FML-RECOVERY-004", "FML-RECOVERY-005"))
        return false;
    if(!flushDurable(temporary)){fs::remove(temporary,ec);sink.error("FML-RECOVERY-006","could not flush recovery copy",absoluteTarget.u8string());return false;}
    if (!atomicReplace(temporary, absoluteTarget, ec)) {
        sink.error("FML-RECOVERY-006", "no se pudo publicar el snapshot: " + ec.message(),
                   absoluteTarget.u8string());
        fs::remove(temporary, ec);
        return false;
    }
    if (writtenPath) *writtenPath = absoluteTarget;
    sink.info("FML-RECOVERY-007", "snapshot de recuperacion actualizado",
              absoluteTarget.u8string());
    return true;
}

bool removeRecoverySnapshot(const fs::path& recoveryRoot, const fs::path& snapshot,
                            DiagnosticSink& sink) {
    if (snapshot.empty()) return true;
    std::error_code ec;
    fs::path absoluteSnapshot, relative;
    if (!relativeLexicallyInside(recoveryRoot, snapshot, absoluteSnapshot, relative, ec) ||
        absoluteSnapshot.extension() != ".fml-recovery") {
        sink.error("FML-SEC-505", "se rechazo borrar un snapshot fuera de recoveryRoot",
                   snapshot.u8string());
        return false;
    }
    if (!fs::exists(absoluteSnapshot, ec)) return true;
    fs::remove(absoluteSnapshot, ec);
    if (ec) {
        sink.warn("FML-RECOVERY-008", "no se pudo retirar el snapshot ya guardado: " +
                  ec.message(), absoluteSnapshot.u8string());
        return false;
    }
    return true;
}

}  // namespace fml
