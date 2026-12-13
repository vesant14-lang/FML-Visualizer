#include "Recents.hpp"

#include "../../third_party/json.hpp"
#include "../fml_core/TextEncoding.hpp"
#include "../fml_io/SafeWrite.hpp"
#include "../fml_io/AtomicFile.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

using ojson = nlohmann::ordered_json;
namespace fs = std::filesystem;

namespace fml {

// %APPDATA% en UTF-16: con getenv llegaba en ANSI y `u8path` lanzaba con un
// usuario como "José", y FML se cerraba al arrancar (TextEncoding.hpp).
fs::path Recents::configDir() {
#ifdef _WIN32
    const fs::path appdata = environmentPath("APPDATA");
    if (!appdata.empty()) return appdata / "FunkinModLab";
#else
    const fs::path home = environmentPath("HOME");
    if (!home.empty()) return home / ".config" / "FunkinModLab";
#endif
    return {};
}

void Recents::load() {
    m_items.clear();
    m_preserveSource = false;
    m_loaded = true;
    m_baseline.reset();
    m_saveError.clear();
    try {
        const fs::path dir = storageDirectory();
        if (dir.empty()) return;
        const fs::path path = dir / "recent.json";
        std::error_code ec;
        if (!fs::exists(path, ec) && !ec) return;
        std::ifstream in(path, std::ios::binary);
        if (!in) { m_preserveSource = true; return; }

        // Bound the actual read, not a prior file_size that can change.
        constexpr size_t maxBytes = 1024 * 1024;
        std::string text(maxBytes + 1, '\0');
        in.read(text.data(), static_cast<std::streamsize>(text.size()));
        const auto bytes = in.gcount();
        if (in.bad() || bytes <= 0 || bytes > static_cast<std::streamsize>(maxBytes)) {
            m_preserveSource = true;
            return;
        }
        text.resize(static_cast<size_t>(bytes));
        m_baseline = text;
        const auto doc = ojson::parse(text, [](int depth, ojson::parse_event_t, ojson&) {
            if (depth > 16) throw std::runtime_error("recent.json nesting limit");
            return true;
        }, true, /*ignore_comments=*/true);
        if (!doc.is_array() || doc.size() > 256) { m_preserveSource = true; return; }

        for (const auto& raw : doc) {
            if (!raw.is_object()) { m_preserveSource = true; continue; }
            try {
                bool valid = true;
                auto field = [&](const char* key) -> std::string {
                    const auto it = raw.find(key);
                    if (it == raw.end()) return {};
                    if (!it->is_string()) { valid = false; return {}; }
                    const auto& value = it->get_ref<const std::string&>();
                    if (value.size() > 32768 || value.find('\0') != std::string::npos) {
                        valid = false;
                        return {};
                    }
                    return value;
                };
                RecentProject item;
                item.path = field("path");
                item.mod = field("mod");
                item.externalBase = field("externalBase");
                item.displayName = field("displayName");
                item.engine = field("engine");
                item.lastOpened = field("lastOpened");
                const auto baseOnly = raw.find("baseOnly");
                if (baseOnly != raw.end()) {
                    if (!baseOnly->is_boolean()) valid = false;
                    else item.baseOnly = baseOnly->get<bool>();
                }
                if (!valid || item.path.empty()) { m_preserveSource = true; continue; }
                // A disconnected drive is not a corrupt entry: retain it.
                item.missing = !fs::is_directory(fs::u8path(item.path), ec);
                if (m_items.size() < kMax) m_items.push_back(std::move(item));
            } catch (const std::exception&) {
                m_preserveSource = true;
            }
        }
    } catch (const std::exception&) {
        // Keep the original bytes even after touch/remove. A partial in-memory
        // recovery must not silently replace the user's damaged source file.
        m_preserveSource = true;
    }
}

bool Recents::save() {
    if (m_preserveSource) return false;
    if (!m_loaded) {
        m_saveError = "Load the recent-project list before saving it.";
        return false;
    }
    const fs::path dir = storageDirectory();
    m_saveError = "Recent projects could not be saved. Your current list remains in memory; the previous file is preserved.";
    if (dir.empty()) return false;

    try {
    ojson doc = ojson::array();
    for (const auto& item : m_items) {
        ojson entry = ojson::object();
        entry["path"]        = item.path;
        entry["mod"]         = item.mod;
        if (!item.externalBase.empty())
            entry["externalBase"] = item.externalBase;
        entry["displayName"] = item.displayName;
        entry["engine"]      = item.engine;
        entry["lastOpened"]  = item.lastOpened;
        entry["baseOnly"]    = item.baseOnly;
        doc.push_back(std::move(entry));
    }

    const std::string text = doc.dump(1, '\t', false, ojson::error_handler_t::replace);
    const auto result = commitSmallFile(dir / "recent.json", text, m_baseline);
    if (result) { m_baseline = text; m_saveError.clear(); return true; }
    if (result.status == FileCommitStatus::Conflict)
        m_saveError = "Recent projects changed on disk. Reload the list before saving; your current list remains in memory.";
    else if (result.status == FileCommitStatus::Busy)
        m_saveError = "Another instance is saving recent projects. Try again.";
    } catch (const std::exception&) {}
    return false;
}

void Recents::touch(const std::string& path, const std::string& mod,
                    const std::string& displayName, const std::string& engine,
                    bool baseOnly, const std::string& externalBase) {
    // Misma ruta + mismo mod = misma entrada. Un proyecto con dos mods son dos
    // entradas distintas a proposito: abrir uno u otro es abrir otra cosa.
    m_items.erase(std::remove_if(m_items.begin(), m_items.end(),
                                 [&](const RecentProject& r) {
                                     return r.path == path && r.mod == mod &&
                                            r.baseOnly == baseOnly;
                                 }),
                  m_items.end());

    RecentProject item;
    item.path        = path;
    item.mod         = mod;
    item.externalBase = externalBase;
    item.displayName = displayName;
    item.engine      = engine;
    item.lastOpened  = SafeWriter::timestamp();
    item.baseOnly    = baseOnly;
    m_items.insert(m_items.begin(), std::move(item));
    if (m_items.size() > kMax) m_items.resize(kMax);
    save();
}

void Recents::remove(size_t index) {
    if (index >= m_items.size()) return;
    m_items.erase(m_items.begin() + index);
    save();
}

}  // namespace fml
