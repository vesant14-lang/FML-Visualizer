#include "Vfs.hpp"

#include "../fml_core/Hash.hpp"
#include "../fml_core/TextEncoding.hpp"
#include "../../third_party/miniz/miniz.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <atomic>
#include <chrono>
#include <climits>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace fml {
namespace {

bool hasUnsafeSegments(const std::string& input) {
    if (input.empty() || input.size()>4096 || input.find('\0')!=std::string::npos || input.find(':')!=std::string::npos) return true;
    if (input.front() == '/' || input.front() == '\\') return true;
    if (input.size() >= 2 && std::isalpha(static_cast<unsigned char>(input[0])) &&
        input[1] == ':') return true;
    std::string normalized = input;
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    size_t begin = 0;
    while (begin <= normalized.size()) {
        const size_t end = normalized.find('/', begin);
        const std::string part = normalized.substr(begin,
            end == std::string::npos ? std::string::npos : end - begin);
        if (part == "..") return true;
        if (end == std::string::npos) break;
        begin = end + 1;
    }
    return false;
}

std::string fileFingerprint(const fs::path& path) {
    std::error_code ec;
    const auto size = fs::is_regular_file(path, ec) ? fs::file_size(path, ec) : 0;
    ec.clear();
    const auto stamp = fs::last_write_time(path, ec);
    const auto ticks = ec ? 0 : stamp.time_since_epoch().count();
    return sha256Hex(path.lexically_normal().u8string() + "\n" +
                     std::to_string(size) + "\n" + std::to_string(ticks));
}

std::filesystem::path conflictPath(const Vfs::Root& root, const Vfs::Entry& entry) {
    if (!entry.real.empty()) return entry.real;
    return root.path / fs::u8path(entry.virtualPath);
}

size_t zipRead(void* opaque, mz_uint64 offset, void* buffer, size_t bytes) {
    auto* stream = static_cast<std::ifstream*>(opaque);
    stream->clear();
    stream->seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!*stream) return 0;
    stream->read(static_cast<char*>(buffer), static_cast<std::streamsize>(bytes));
    return static_cast<size_t>(stream->gcount());
}

struct ZipReader {
    std::ifstream stream;
    mz_zip_archive archive{};
    bool initialized = false;

    bool open(const fs::path& path) {
        stream.open(path, std::ios::binary);
        if (!stream) return false;
        std::error_code ec;
        const auto size = fs::file_size(path, ec);
        if (ec) return false;
        archive.m_pRead = zipRead;
        archive.m_pIO_opaque = &stream;
        initialized = mz_zip_reader_init(&archive, static_cast<mz_uint64>(size), 0) != 0;
        return initialized;
    }

    ~ZipReader() {
        if (initialized) mz_zip_reader_end(&archive);
    }
};

struct ExtractTarget {
#ifdef _WIN32
    HANDLE handle=INVALID_HANDLE_VALUE;
    bool open(const fs::path& path){handle=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);return handle!=INVALID_HANDLE_VALUE;}
    void close(){if(handle!=INVALID_HANDLE_VALUE){CloseHandle(handle);handle=INVALID_HANDLE_VALUE;}}
#else
    int handle=-1;
    bool open(const fs::path& path){handle=::open(path.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW,0600);return handle>=0;}
    void close(){if(handle>=0){::close(handle);handle=-1;}}
#endif
    std::uint64_t limit=0;
    ~ExtractTarget(){close();}
};

size_t zipWrite(void* opaque, mz_uint64 offset, const void* buffer, size_t bytes) {
    auto* target=static_cast<ExtractTarget*>(opaque);
    if(offset>target->limit || bytes>target->limit-offset)return 0;
#ifdef _WIN32
    if(bytes>MAXDWORD || offset>LLONG_MAX)return 0;
    LARGE_INTEGER at;at.QuadPart=static_cast<LONGLONG>(offset);DWORD written=0;
    return SetFilePointerEx(target->handle,at,nullptr,FILE_BEGIN) && WriteFile(target->handle,buffer,static_cast<DWORD>(bytes),&written,nullptr)?written:0;
#else
    auto n=pwrite(target->handle,buffer,bytes,static_cast<off_t>(offset));return n<0?0:static_cast<size_t>(n);
#endif
}

bool samePhysicalPath(const fs::path& a,const fs::path& b) {
#ifdef _WIN32
    const auto x=a.lexically_normal().native(),y=b.lexically_normal().native();
    return CompareStringOrdinal(x.c_str(),static_cast<int>(x.size()),y.c_str(),static_cast<int>(y.size()),TRUE)==CSTR_EQUAL;
#else
    return a.lexically_normal()==b.lexically_normal();
#endif
}
bool pathStaysInside(const fs::path& root,const fs::path& candidate) {
    auto a=root.begin(),b=candidate.begin();
    for(;a!=root.end();++a,++b)if(b==candidate.end() || !samePhysicalPath(*a,*b))return false;
    return true;
}
std::optional<fs::path> providerPath(const Vfs::Root& root,const fs::path& candidate) {
    std::error_code ec;const auto current=fs::canonical(root.path,ec);
    if(ec || root.authorizedPath.empty() || !samePhysicalPath(current,root.authorizedPath))return std::nullopt;
    const auto resolved=fs::weakly_canonical(candidate,ec);
    if(ec || !pathStaysInside(root.authorizedPath,resolved))return std::nullopt;
    return resolved;
}
bool cachePathSafe(const Vfs::Root& root,const fs::path& candidate) {
    if(root.cacheAnchor.empty())return false;
    std::error_code ec;const auto cache=fs::weakly_canonical(root.cachePath,ec);
    if(ec || !samePhysicalPath(cache,root.cachePath) || !pathStaysInside(root.cacheAnchor,cache))return false;
    const auto target=fs::weakly_canonical(candidate,ec);
    return !ec && pathStaysInside(cache,target);
}
bool crcMatches(const fs::path& path,std::uint32_t expected) {
    std::ifstream stream(path,std::ios::binary);if(!stream)return false;
    char buffer[65536];mz_ulong crc=MZ_CRC32_INIT;
    while(stream){stream.read(buffer,sizeof(buffer));crc=mz_crc32(crc,reinterpret_cast<const unsigned char*>(buffer),static_cast<size_t>(stream.gcount()));}
    return stream.eof() && static_cast<std::uint32_t>(crc)==expected;
}

}  // namespace

std::string Vfs::toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string Vfs::normalize(std::string p) {
    for (char& c : p) if (c == '\\') c = '/';
    std::string out;
    out.reserve(p.size());
    bool prevSlash = false;
    for (char c : p) {
        if (c == '/') {
            if (prevSlash) continue;
            prevSlash = true;
        } else {
            prevSlash = false;
        }
        out.push_back(c);
    }
    while (!out.empty() && out.front() == '/') out.erase(out.begin());
    while (!out.empty() && out.back() == '/') out.pop_back();
    return out;
}

size_t Vfs::pushRoot(const fs::path& path, std::string label, MountProviderKind kind) {
    detachCatalog();
    if (m_frozen) {
        m_issues.push_back({"FML-VFS-001", "se intento modificar una instantanea VFS congelada",
                            path.u8string()});
        return 0;
    }
    std::error_code ec;
    if (fs::is_regular_file(path, ec) && toLower(path.extension().u8string()) == ".zip")
        return pushZip(path, std::move(label));
    ec.clear();
    if (!fs::exists(path, ec) || !fs::is_directory(path, ec)) return 0;

    const size_t rootIndex = m_roots.size();
    Root root;
    root.path = path;
    root.authorizedPath=fs::canonical(path,ec);
    if(ec)return 0;
    root.label = std::move(label);
    root.kind = kind;
    root.fingerprint = fileFingerprint(path);
    m_roots.push_back(std::move(root));

    size_t added = 0;
    // Ningun mod real pasa de unas decenas de niveles; una union de carpetas
    // que apunta a un antecesor si, y sin tope el recorrido no terminaba.
    constexpr int kMaxScanDepth = 64;

    fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if(scanCancelled())break;
        if(m_scanProgress && m_catalog->entries.size()%128==0)m_scanProgress(m_catalog->entries.size());
        if (ec) { ec.clear(); continue; }
        if (it.depth() >= kMaxScanDepth) it.disable_recursion_pending();
        if (m_scanLimit > 0 && m_catalog->entries.size() >= m_scanLimit) {
            m_scanLimitReached = true;
            m_issues.push_back({"FML-VFS-006", "demasiados archivos: el indice se detuvo en " +
                                std::to_string(m_scanLimit) + " entradas", path.u8string()});
            break;
        }
        const fs::path& real = it->path();
        std::string virt = normalize(real.lexically_relative(path).u8string());
        if (virt.empty()) continue;
        const auto first=toLower(virt.substr(0,virt.find('/')));
        if(first==".fml" || first==".git" || first==".codex") {it.disable_recursion_pending();continue;}
        if(virt.size()>4096){it.disable_recursion_pending();continue;}

        Entry entry;
        const auto physical=providerPath(m_roots[rootIndex],real);
        if(!physical){it.disable_recursion_pending();continue;}
        entry.real = real;
        entry.virtualPath = virt;
        entry.rootIndex = rootIndex;
        entry.isDir = it->is_directory(ec);
        if (ec) { ec.clear(); entry.isDir = false; }
        if (!entry.isDir) {
            entry.size = it->file_size(ec);
            if (ec) { ec.clear(); entry.size = 0; }
            ++added;
        }
        entry.discoveryOrder = m_catalog->entries.size();
        m_catalog->entries.push_back(entry);

        const std::string key = toLower(virt);
        if (const auto previous = m_catalog->index.find(key); previous != m_catalog->index.end()) {
            if (!previous->second.isDir && !entry.isDir) {
                m_conflicts.push_back({virt, previous->second.rootIndex, rootIndex,
                    conflictPath(m_roots[previous->second.rootIndex], previous->second), real});
            }
            continue;
        }
        if (!entry.isDir) ++m_fileCount;
        m_catalog->index.emplace(key, std::move(entry));
    }
    m_roots[rootIndex].files = added;
    return added;
}

bool Vfs::pushFile(const fs::path& path, const std::string& virtualPath,
                   std::string label) {
    detachCatalog();
    if (m_frozen) return false;
    const std::string virt = normalize(virtualPath);
    if (virt.empty() || hasUnsafeSegments(virt) || m_catalog->index.count(toLower(virt)))
        return false;
    std::error_code ec;
    const fs::path physical = fs::weakly_canonical(path, ec);
    if (ec || !fs::is_regular_file(physical, ec)) return false;
    Root root;
    root.path = physical.parent_path();
    root.authorizedPath=root.path;
    root.label = std::move(label);
    root.files = 1;
    root.fingerprint = fileFingerprint(physical);
    const size_t rootIndex = m_roots.size();
    m_roots.push_back(std::move(root));
    Entry entry;
    entry.real = physical;
    entry.virtualPath = virt;
    entry.rootIndex = rootIndex;
    entry.size = fs::file_size(physical, ec);
    if (ec) entry.size = 0;
    entry.discoveryOrder = m_catalog->entries.size();
    m_catalog->entries.push_back(entry);
    m_catalog->index.emplace(toLower(virt), std::move(entry));
    ++m_fileCount;
    return true;
}

size_t Vfs::pushZip(const fs::path& path, std::string label, const ZipLimits& limits) {
    detachCatalog();
    if (m_frozen) {
        m_issues.push_back({"FML-VFS-001", "se intento modificar una instantanea VFS congelada",
                            path.u8string()});
        return 0;
    }
    ZipReader reader;
    if (!reader.open(path)) {
        m_issues.push_back({"FML-VFS-200", "ZIP ilegible o truncado", path.u8string()});
        return 0;
    }
    const mz_uint count = mz_zip_reader_get_num_files(&reader.archive);
    if (count > limits.maxEntries) {
        m_issues.push_back({"FML-VFS-203", "ZIP rechazado: demasiadas entradas (" +
                            std::to_string(count) + ")", path.u8string()});
        return 0;
    }

    struct Pending {
        std::string raw;
        std::string path;
        mz_uint index = 0;
        std::uint64_t size = 0;
        std::uint64_t compressed = 0;
        std::uint32_t crc = 0;
        bool directory = false;
    };
    std::vector<Pending> pending;
    std::uint64_t total = 0;
    for (mz_uint i = 0; i < count; ++i) {
        if(scanCancelled())return 0;
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&reader.archive, i, &stat)) {
            m_issues.push_back({"FML-VFS-204", "entrada ZIP sin metadata",
                                path.u8string() + "::#" + std::to_string(i)});
            continue;
        }
        // El nombre en UTF-8: un ZIP de la compresion clasica de Windows lo
        // guarda en CP437, y esos bytes acababan en `u8path` (que lanza) al
        // extraer la entrada. La entrada se sigue leyendo por su indice.
        const std::string raw = zipEntryNameToUtf8(stat.m_filename ? stat.m_filename : "");
        if (hasUnsafeSegments(raw)) {
            m_issues.push_back({"FML-VFS-201", "entrada ZIP bloqueada por ruta insegura",
                                path.u8string() + "::" + raw});
            continue;
        }
        if (stat.m_is_encrypted || !mz_zip_reader_is_file_supported(&reader.archive, i)) {
            m_issues.push_back({"FML-VFS-205", "entrada ZIP cifrada o no soportada",
                                path.u8string() + "::" + raw});
            continue;
        }
        if (!stat.m_is_directory) {
            if (stat.m_uncomp_size > limits.maxFileBytes) {
                m_issues.push_back({"FML-VFS-202", "entrada ZIP demasiado grande",
                                    path.u8string() + "::" + raw});
                continue;
            }
            const double ratio = stat.m_comp_size == 0
                ? (stat.m_uncomp_size == 0 ? 1.0 : limits.maxCompressionRatio + 1.0)
                : static_cast<double>(stat.m_uncomp_size) /
                  static_cast<double>(stat.m_comp_size);
            if (stat.m_uncomp_size >= 1024u * 1024u && ratio > limits.maxCompressionRatio) {
                m_issues.push_back({"FML-VFS-202", "entrada ZIP con ratio de compresion peligroso",
                                    path.u8string() + "::" + raw});
                continue;
            }
            if (stat.m_uncomp_size>limits.maxTotalBytes || total > limits.maxTotalBytes - stat.m_uncomp_size) {
                m_issues.push_back({"FML-VFS-203", "ZIP rechazado: contenido expandido excesivo",
                                    path.u8string()});
                return 0;
            }
            total += stat.m_uncomp_size;
        }
        pending.push_back({raw, normalize(raw), i, stat.m_uncomp_size,
                           stat.m_comp_size, stat.m_crc32, stat.m_is_directory != 0});
    }

    // Los ZIP distribuidos suelen envolver el mod en una unica carpeta. Solo
    // se quita cuando TODOS los archivos comparten ese primer segmento.
    std::string wrapper;
    bool commonWrapper = true;
    for (const auto& item : pending) {
        if (item.directory) continue;
        const size_t slash = item.path.find('/');
        if (slash == std::string::npos) { commonWrapper = false; break; }
        const std::string first = item.path.substr(0, slash);
        if (wrapper.empty()) wrapper = first;
        else if (toLower(wrapper) != toLower(first)) { commonWrapper = false; break; }
    }
    if (!commonWrapper) wrapper.clear();

    const size_t rootIndex = m_roots.size();
    Root root;
    root.path = path;
    root.label = std::move(label);
    std::error_code physicalError;root.authorizedPath=fs::canonical(path,physicalError);if(physicalError)return 0;
    root.kind = MountProviderKind::Zip;
    root.writable = false;
    root.fingerprint = fileFingerprint(root.authorizedPath);
    std::error_code tempError;
    root.cacheAnchor=fs::canonical(fs::temp_directory_path(tempError),tempError);if(tempError)return 0;
    root.cachePath = root.cacheAnchor / "FunkinModLab" / "zip-cache" /
                     root.fingerprint.substr(0, 24);
    m_roots.push_back(std::move(root));

    size_t added = 0;
    auto addDirectory = [&](const std::string& directory) {
        if (directory.empty()) return;
        const std::string key = toLower(directory);
        if (m_catalog->index.count(key)) return;
        if(m_scanLimit && m_catalog->entries.size()>=m_scanLimit){m_scanLimitReached=true;return;}
        Entry entry;
        entry.virtualPath = directory;
        entry.rootIndex = rootIndex;
        entry.isDir = true;
        entry.fromArchive = true;
        entry.discoveryOrder = m_catalog->entries.size();
        m_catalog->entries.push_back(entry);
        m_catalog->index.emplace(key, std::move(entry));
    };

    for (auto item : pending) {
        if(scanCancelled())break;
        if(m_scanProgress && m_catalog->entries.size()%128==0)m_scanProgress(m_catalog->entries.size());
        if(m_scanLimit && m_catalog->entries.size()>=m_scanLimit){m_scanLimitReached=true;break;}
        if (!wrapper.empty()) {
            if (toLower(item.path) == toLower(wrapper)) continue;
            const std::string prefix = wrapper + "/";
            if (toLower(item.path).rfind(toLower(prefix), 0) == 0)
                item.path.erase(0, prefix.size());
        }
        item.path = normalize(item.path);
        if (item.path.empty()) continue;

        size_t slash = item.path.find('/');
        while (slash != std::string::npos) {
            addDirectory(item.path.substr(0, slash));
            slash = item.path.find('/', slash + 1);
        }
        if (item.directory) { addDirectory(item.path); continue; }
        if(m_scanLimitReached || (m_scanLimit && m_catalog->entries.size()>=m_scanLimit)){m_scanLimitReached=true;break;}

        Entry entry;
        entry.virtualPath = item.path;
        entry.rootIndex = rootIndex;
        entry.isDir = false;
        entry.size = item.size;
        entry.compressedSize = item.compressed;
        entry.archiveFileIndex = item.index;
        entry.archiveCrc32 = item.crc;
        entry.fromArchive = true;
        entry.discoveryOrder = m_catalog->entries.size();
        m_catalog->entries.push_back(entry);
        ++added;

        const std::string key = toLower(item.path);
        if (const auto previous = m_catalog->index.find(key); previous != m_catalog->index.end()) {
            if (!previous->second.isDir) {
                m_conflicts.push_back({item.path, previous->second.rootIndex, rootIndex,
                    conflictPath(m_roots[previous->second.rootIndex], previous->second),
                    path / fs::u8path(item.raw)});
            }
            continue;
        }
        m_catalog->index.emplace(key, std::move(entry));
        ++m_fileCount;
    }
    m_roots[rootIndex].files = added;
    return added;
}

std::optional<fs::path> Vfs::resolveForWrite(const std::string& virtualPath) const {
    const std::string norm = normalize(virtualPath);
    if (hasUnsafeSegments(norm)) return std::nullopt;
    if (m_roots.empty() || m_writeRoot >= m_roots.size() || !isRootWritable(m_writeRoot))
        return std::nullopt;

    if (const auto entry = find(norm)) {
        if (isRootWritable(entry->rootIndex) && !entry->fromArchive)return providerPath(m_roots[entry->rootIndex],entry->real);
        return providerPath(m_roots[m_writeRoot],m_roots[m_writeRoot].path / fs::u8path(entry->virtualPath));
    }

    std::string parent = norm;
    while (true) {
        const size_t slash = parent.find_last_of('/');
        if (slash == std::string::npos) break;
        parent.resize(slash);
        if (const auto directory = find(parent)) {
            if (isRootWritable(directory->rootIndex) && !directory->fromArchive)
                return providerPath(m_roots[directory->rootIndex],m_roots[directory->rootIndex].path / fs::u8path(norm));
            break;
        }
    }
    return providerPath(m_roots[m_writeRoot],m_roots[m_writeRoot].path / fs::u8path(norm));
}

bool Vfs::notifyFileWritten(const std::string& virtualPath) {
    detachCatalog();
    const std::string norm = normalize(virtualPath);
    if (norm.empty() || hasUnsafeSegments(norm)) return false;

    const auto target = resolveForWrite(norm);
    if (!target) return false;

    // Sigue exactamente la misma regla que resolveForWrite(): un recurso que
    // ya venia de una capa editable se actualiza ahi; uno heredado se crea en
    // la raiz de escritura del mod. No se desbloquea ni se anade un provider
    // nuevo a la instantanea congelada.
    const auto previous = find(norm);
    size_t rootIndex = m_writeRoot;
    if (previous && isRootWritable(previous->rootIndex) && !previous->fromArchive)
        rootIndex = previous->rootIndex;
    if (rootIndex >= m_roots.size() || !isRootWritable(rootIndex)) return false;

    std::error_code ec;
    if (!fs::is_regular_file(*target, ec) || ec) return false;
    const std::uintmax_t size = fs::file_size(*target, ec);
    if (ec) return false;

    const std::string key = toLower(norm);
    Entry entry;
    entry.real = *target;
    entry.virtualPath = previous ? previous->virtualPath : norm;
    entry.rootIndex = rootIndex;
    entry.isDir = false;
    entry.size = size;
    entry.fromArchive = false;

    // Actualizar la entrada de ESTA raiz evita que findAll()/ScriptPack vean
    // varias copias artificiales del mismo archivo despues de varios guardados.
    bool knownInRoot = false;
    for (auto it = m_catalog->entries.rbegin(); it != m_catalog->entries.rend(); ++it) {
        if (it->rootIndex != rootIndex || toLower(it->virtualPath) != key) continue;
        it->real = entry.real;
        it->virtualPath = entry.virtualPath;
        it->isDir = false;
        it->size = entry.size;
        it->compressedSize = 0;
        it->archiveFileIndex = UINT32_MAX;
        it->fromArchive = false;
        entry.discoveryOrder = it->discoveryOrder;
        knownInRoot = true;
        break;
    }
    if (!knownInRoot) {
        entry.discoveryOrder = m_catalog->entries.size();
        m_catalog->entries.push_back(entry);
        ++m_roots[rootIndex].files;
    }

    auto winner = m_catalog->index.find(key);
    if (winner == m_catalog->index.end()) {
        m_catalog->index.emplace(key, entry);
        ++m_fileCount;
        return true;
    }

    // Las raices se montan de mayor a menor prioridad. Solo reemplazamos el
    // ganador si la escritura pertenece a la misma capa o a una de mayor
    // prioridad que el proveedor visible actual.
    if (winner->second.isDir || rootIndex <= winner->second.rootIndex) {
        if (winner->second.isDir) ++m_fileCount;
        winner->second = entry;
    }
    return true;
}

std::optional<Vfs::Entry> Vfs::find(const std::string& virtualPath) const {
    const std::string norm = normalize(virtualPath);
    const auto it = m_catalog->index.find(toLower(norm));
    if (it == m_catalog->index.end()) return std::nullopt;
    if (it->second.virtualPath != norm)
        if(m_caseMismatches.size()<4096)m_caseMismatches.insert(norm + " -> " + it->second.virtualPath);
    return it->second;
}

std::vector<Vfs::Entry> Vfs::findAll(const std::string& virtualPath) const {
    const std::string key = toLower(normalize(virtualPath));
    std::vector<Entry> result;
    for (const auto& entry : m_catalog->entries)
        if (toLower(entry.virtualPath) == key) result.push_back(entry);
    return result;
}

std::vector<Vfs::Entry> Vfs::allEntries(bool includeDirectories) const {
    std::vector<Entry> result;
    result.reserve(m_catalog->entries.size());
    for (const auto& entry : m_catalog->entries)
        if (includeDirectories || !entry.isDir) result.push_back(entry);
    return result;
}

std::optional<fs::path> Vfs::materializeArchiveEntry(const Entry& entry) const {
    if (!knownEntry(entry) || !entry.fromArchive || entry.rootIndex >= m_roots.size() || entry.isDir)
        return std::nullopt;
    const Root& root = m_roots[entry.rootIndex];
    const fs::path target = root.cachePath / fs::u8path(entry.virtualPath);
    if(!currentArchive(root))return std::nullopt;
    if (!cachePathSafe(root, target)) {
        m_issues.push_back({"FML-VFS-206", "la ruta de cache escaparia del directorio aislado",
                            entry.virtualPath});
        return std::nullopt;
    }
    std::error_code ec;
    const auto cacheKey=target.u8string();
    auto validCache=[&]{
        if(!fs::is_regular_file(target,ec) || ec || fs::file_size(target,ec)!=entry.size || ec)return false;
        const auto fingerprint=fileFingerprint(target);const auto verified=m_verifiedArchiveFiles.find(cacheKey);
        if(verified!=m_verifiedArchiveFiles.end() && verified->second==fingerprint)return true;
        if(!crcMatches(target,entry.archiveCrc32))return false;
        m_verifiedArchiveFiles[cacheKey]=fingerprint;return true;
    };
    if(validCache())return target;
    ec.clear();
    fs::create_directories(target.parent_path(), ec);
    if (ec || !cachePathSafe(root,target)) return std::nullopt;

    ZipReader reader;
    if (!reader.open(root.authorizedPath)) return std::nullopt;
    fs::path temporary = target;
    static std::atomic<unsigned long> serial{0};
    temporary += ".fml-partial-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(++serial);
    if (!cachePathSafe(root,temporary)) return std::nullopt;
    ExtractTarget writer;writer.limit=entry.size;
    if(!writer.open(temporary))return std::nullopt;
    const bool extracted = mz_zip_reader_extract_to_callback(&reader.archive,
        entry.archiveFileIndex, zipWrite, &writer, 0) != 0;
    writer.close();
    if (!extracted || fs::file_size(temporary, ec) != entry.size) {
        fs::remove(temporary, ec);
        m_issues.push_back({"FML-VFS-207", "fallo al extraer una entrada ZIP",
                            root.path.u8string() + "::" + entry.virtualPath});
        return std::nullopt;
    }
    fs::rename(temporary, target, ec);
    if (ec) {
        // Otra lectura simultanea puede haber terminado primero.
        if (validCache()) {
            ec.clear();
            fs::remove(temporary, ec);
            return target;
        }
        fs::remove(temporary,ec);return std::nullopt;
    }
    m_verifiedArchiveFiles[cacheKey]=fileFingerprint(target);
    return target;
}

bool Vfs::knownEntry(const Entry& entry) const {
    if(entry.discoveryOrder>=m_catalog->entries.size())return false;
    const auto& trusted=m_catalog->entries[entry.discoveryOrder];
    return entry.real==trusted.real && entry.virtualPath==trusted.virtualPath && entry.rootIndex==trusted.rootIndex && entry.isDir==trusted.isDir && entry.fromArchive==trusted.fromArchive && entry.archiveFileIndex==trusted.archiveFileIndex && entry.archiveCrc32==trusted.archiveCrc32 && entry.size==trusted.size;
}

bool Vfs::currentArchive(const Root& root) const {
    std::error_code ec;const auto path=fs::canonical(root.path,ec);
    return !ec && samePhysicalPath(path,root.authorizedPath) && fileFingerprint(path)==root.fingerprint;
}

std::optional<fs::path> Vfs::resolve(const std::string& virtualPath) const {
    if (auto entry = find(virtualPath)) {
        return resolve(*entry);
    }
    return std::nullopt;
}

std::optional<fs::path> Vfs::resolve(const Entry& entry) const {
    if(!knownEntry(entry) || entry.rootIndex>=m_roots.size())return std::nullopt;
    if (entry.fromArchive) return materializeArchiveEntry(entry);
    if (entry.real.empty()) return std::nullopt;
    return providerPath(m_roots[entry.rootIndex],entry.real);
}

bool Vfs::exists(const std::string& virtualPath) const {
    return m_catalog->index.count(toLower(normalize(virtualPath))) > 0;
}

std::vector<Vfs::Entry> Vfs::listDir(const std::string& virtualDir, bool recursive) const {
    std::vector<Entry> out;
    const std::string dir = normalize(virtualDir);
    const std::string prefix = dir.empty() ? std::string() : toLower(dir) + "/";
    for (const auto& entry : m_catalog->entries) {
        const std::string key = toLower(entry.virtualPath);
        const auto winner = m_catalog->index.find(key);
        if (winner == m_catalog->index.end() ||
            winner->second.discoveryOrder != entry.discoveryOrder) continue;
        if (!prefix.empty()) {
            if (key.size() <= prefix.size()) continue;
            if (key.compare(0, prefix.size(), prefix) != 0) continue;
        }
        if (!recursive && key.find('/', prefix.size()) != std::string::npos) continue;
        out.push_back(entry);
    }
    return out;
}

std::vector<Vfs::Entry> Vfs::listFiles(const std::string& virtualDir,
                                       const std::string& ext,
                                       bool recursive) const {
    const std::string wanted = toLower(ext);
    std::vector<Entry> out;
    for (auto entry : listDir(virtualDir, recursive)) {
        if (entry.isDir) continue;
        const std::string path = toLower(entry.virtualPath);
        const size_t dot = path.rfind('.');
        if (dot != std::string::npos && path.compare(dot + 1, std::string::npos, wanted) == 0)
            out.push_back(std::move(entry));
    }
    return out;
}

std::optional<std::vector<unsigned char>> Vfs::readBytes(const std::string& virtualPath,
                                                          size_t maxBytes) const {
    const auto entry = find(virtualPath);
    if (!entry) return std::nullopt;
    return readBytes(*entry, maxBytes);
}

std::optional<std::vector<unsigned char>> Vfs::readBytes(const Entry& entry,
                                                          size_t maxBytes) const {
    if (scanCancelled() || !knownEntry(entry) || entry.isDir || entry.rootIndex >= m_roots.size())
        return std::nullopt;
    if (entry.fromArchive) {
        if (entry.size > maxBytes) return std::nullopt;
        std::vector<unsigned char> bytes(static_cast<size_t>(entry.size));
        const Root& root = m_roots[entry.rootIndex];
        ZipReader reader;
        if (!currentArchive(root) || !reader.open(root.authorizedPath)) return std::nullopt;
        if (!bytes.empty() && !mz_zip_reader_extract_to_mem(&reader.archive,
                entry.archiveFileIndex, bytes.data(), bytes.size(), 0)) return std::nullopt;
        return bytes;
    }

    // La lista de rutas de una VFS congelada es estable, pero una raiz editable
    // puede cambiar de contenido mediante SafeWriter/hot reload. `entry.size`
    // pertenece al instante de indexacion: usarlo despues de guardar truncaba
    // archivos que crecieron y rechazaba los que se hicieron mas pequenos.
    std::error_code ec;
    const auto path=resolve(entry);if(!path)return std::nullopt;
    const std::uintmax_t currentSize = fs::file_size(*path, ec);
    if (ec || currentSize > maxBytes) return std::nullopt;
    std::vector<unsigned char> bytes(static_cast<size_t>(currentSize));
    std::ifstream stream(*path, std::ios::binary);
    if (!stream) return std::nullopt;
    if (!bytes.empty()) {
        stream.read(reinterpret_cast<char*>(bytes.data()),
                    static_cast<std::streamsize>(bytes.size()));
        if (stream.gcount() != static_cast<std::streamsize>(bytes.size()))
            return std::nullopt;
    }
    if(stream.peek()!=std::char_traits<char>::eof())return std::nullopt;
    return bytes;
}

std::optional<std::string> Vfs::readText(const std::string& virtualPath) const {
    constexpr size_t kMaxTextBytes = 64u * 1024u * 1024u;
    const auto bytes = readBytes(virtualPath, kMaxTextBytes);
    if (!bytes) return std::nullopt;
    std::string text(bytes->begin(), bytes->end());
    if (m_utf8Text) text = ensureUtf8(std::move(text));
    return text;
}

std::optional<std::string> Vfs::readText(const Entry& entry, size_t maxBytes) const {
    const auto bytes = readBytes(entry, maxBytes);
    if (!bytes) return std::nullopt;
    std::string text(bytes->begin(), bytes->end());
    if (m_utf8Text) text = ensureUtf8(std::move(text));
    return text;
}

std::string Vfs::fingerprint() const {
    std::string material;
    for (const auto& root : m_roots) {
        material += std::to_string(static_cast<int>(root.kind)) + "|" + root.label + "|" +
                    root.path.lexically_normal().u8string() + "|" + root.fingerprint + "\n";
    }
    for (const auto& entry : m_catalog->entries)
        if (!entry.isDir)
            material += toLower(entry.virtualPath) + "|" + std::to_string(entry.rootIndex) + "|" +
                        std::to_string(entry.size) + "\n";
    return sha256Hex(material);
}

}  // namespace fml
