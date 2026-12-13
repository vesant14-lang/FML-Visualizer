#include "LibraryDependencies.hpp"

#include "../../third_party/json.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fml {
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::string lowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

std::string trim(std::string value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
        value.pop_back();
    std::size_t begin = 0;
    while (begin < value.size() &&
           std::isspace(static_cast<unsigned char>(value[begin]))) ++begin;
    return value.substr(begin);
}

std::string readText(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return {};
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

std::string normalizedPathKey(const fs::path& path) {
    std::string key = path.lexically_normal().generic_u8string();
#ifdef _WIN32
    key = lowerAscii(std::move(key));
#endif
    return key;
}

std::string peArchitecture(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return {};
    unsigned char dos[64]{};
    input.read(reinterpret_cast<char*>(dos), sizeof dos);
    if (input.gcount() != sizeof dos || dos[0] != 'M' || dos[1] != 'Z')
        return "not-pe";
    const std::uint32_t offset = static_cast<std::uint32_t>(dos[0x3c]) |
        (static_cast<std::uint32_t>(dos[0x3d]) << 8) |
        (static_cast<std::uint32_t>(dos[0x3e]) << 16) |
        (static_cast<std::uint32_t>(dos[0x3f]) << 24);
    input.seekg(offset, std::ios::beg);
    unsigned char header[6]{};
    input.read(reinterpret_cast<char*>(header), sizeof header);
    if (input.gcount() != sizeof header || header[0] != 'P' ||
        header[1] != 'E' || header[2] != 0 || header[3] != 0)
        return "invalid-pe";
    const std::uint16_t machine = static_cast<std::uint16_t>(header[4]) |
                                  (static_cast<std::uint16_t>(header[5]) << 8);
    if (machine == 0x8664) return "x64";
    if (machine == 0x014c) return "x86";
    if (machine == 0xaa64) return "arm64";
    return "machine-0x" + [&] {
        const char* digits = "0123456789abcdef";
        std::string value(4, '0');
        for (int i = 3; i >= 0; --i) {
            value[static_cast<std::size_t>(i)] = digits[machine >> ((3 - i) * 4) & 15];
        }
        return value;
    }();
}

bool looksLikeVersionDirectory(const fs::path& path) {
    const std::string name = path.filename().u8string();
    return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isdigit(c) || c == ',' || c == '.' || c == '-';
    });
}

fs::path packageDirectoryFromRoot(const fs::path& declared,
                                  const std::string& package,
                                  std::error_code& ec) {
    if (!fs::is_directory(declared, ec)) return {};
    if (lowerAscii(declared.filename().u8string()) == lowerAscii(package))
        return declared;
    if (fs::is_regular_file(declared / "haxelib.json", ec) &&
        lowerAscii(declared.parent_path().filename().u8string()) == lowerAscii(package))
        return declared.parent_path();
    const fs::path direct = declared / fs::u8path(package);
    if (fs::is_directory(direct, ec)) return direct;
    return {};
}

fs::path selectedVersionDirectory(const fs::path& packageRoot,
                                  std::string& version,
                                  std::error_code& ec) {
    std::string current = trim(readText(packageRoot / ".current"));
    if (!current.empty()) {
        version = current;
        std::string encoded = current;
        std::replace(encoded.begin(), encoded.end(), '.', ',');
        const fs::path selected = packageRoot / fs::u8path(encoded);
        if (fs::is_directory(selected, ec)) return selected;
    }
    if (fs::is_regular_file(packageRoot / "haxelib.json", ec)) return packageRoot;
    for (const auto& entry : fs::directory_iterator(
             packageRoot, fs::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        if (!entry.is_directory(ec) || !looksLikeVersionDirectory(entry.path())) continue;
        if (fs::is_regular_file(entry.path() / "haxelib.json", ec)) {
            if (version.empty()) {
                version = entry.path().filename().u8string();
                std::replace(version.begin(), version.end(), ',', '.');
            }
            return entry.path();
        }
    }
    return {};
}

json loadConfig(const fs::path& file) {
    const std::string text = readText(file);
    if (text.empty()) return json::object();
    try {
        json parsed = json::parse(text);
        return parsed.is_object() ? parsed : json::object();
    } catch (...) {
        return json::object();
    }
}

}  // namespace

std::string haxelibPackageForImport(const std::string& dottedImport) {
    if (dottedImport.empty()) return {};
    const std::size_t dot = dottedImport.find('.');
    const std::string first = lowerAscii(dottedImport.substr(0, dot));
    static const std::set<std::string> core = {
        "array", "bool", "class", "date", "dynamic", "enum", "float",
        "int", "iterable", "iterator", "map", "null", "reflect", "std",
        "string", "stringbuf", "stringtools", "sys", "type", "uint", "void",
        "haxe"
    };
    if (core.count(first)) return {};
    // Estos prefijos coinciden con el nombre publicado en haxelib. Para un
    // paquete desconocido se devuelve el primer segmento como candidato, no
    // como prueba de que exista en el registro remoto.
    return first;
}

HaxelibProbe probeHaxelib(const std::string& package,
                          const std::vector<std::string>& sourceRoots) {
    HaxelibProbe result;
    result.package = package;
    if (package.empty()) return result;
    std::error_code ec;
    for (const std::string& rootText : sourceRoots) {
        const fs::path root = fs::u8path(rootText);
        const fs::path packageRoot = packageDirectoryFromRoot(root, package, ec);
        ec.clear();
        if (packageRoot.empty()) continue;
        std::string version;
        const fs::path selected = selectedVersionDirectory(packageRoot, version, ec);
        ec.clear();
        if (selected.empty()) continue;
        const fs::path manifest = selected / "haxelib.json";
        if (!fs::is_regular_file(manifest, ec)) continue;
        result.found = true;
        result.packageRoot = packageRoot;
        result.manifest = manifest;
        result.version = version;
        try {
            const json metadata = json::parse(readText(manifest));
            if (result.version.empty() && metadata.contains("version") &&
                metadata["version"].is_string())
                result.version = metadata["version"].get<std::string>();
            std::string classPath;
            if (metadata.contains("classPath") && metadata["classPath"].is_string())
                classPath = metadata["classPath"].get<std::string>();
            result.sourceRoot = classPath.empty() ? selected : selected / fs::u8path(classPath);
        } catch (...) {
            result.sourceRoot = selected;
        }
        return result;
    }
    return result;
}

NativeProviderProbe probeLibVlcProvider(const fs::path& declaredRoot) {
    NativeProviderProbe result;
    std::error_code ec;
    result.root = fs::absolute(declaredRoot, ec).lexically_normal();
    if (ec) { result.root = declaredRoot.lexically_normal(); ec.clear(); }
    result.primaryDll = result.root / "libvlc.dll";
    result.coreDll = result.root / "libvlccore.dll";
    result.pluginsRoot = result.root / "plugins";
    result.primaryPresent = fs::is_regular_file(result.primaryDll, ec); ec.clear();
    result.corePresent = fs::is_regular_file(result.coreDll, ec); ec.clear();
    result.pluginsPresent = fs::is_directory(result.pluginsRoot, ec); ec.clear();
    if (result.primaryPresent) {
        result.architecture = peArchitecture(result.primaryDll);
#if defined(_WIN64)
        result.architectureCompatible = result.architecture == "x64";
#elif defined(_WIN32)
        result.architectureCompatible = result.architecture == "x86";
#else
        result.architectureCompatible = true;
#endif
    }
    if (result.pluginsPresent) {
        for (const auto& entry : fs::recursive_directory_iterator(
                 result.pluginsRoot, fs::directory_options::skip_permission_denied, ec)) {
            if (ec) { ec.clear(); continue; }
            if (entry.is_regular_file(ec) &&
                lowerAscii(entry.path().extension().u8string()) == ".dll")
                ++result.pluginDlls;
        }
        ec.clear();
    }
    if (!result.primaryPresent) result.problems.push_back("libvlc.dll is missing");
    if (!result.corePresent) result.problems.push_back("libvlccore.dll is missing");
    if (!result.pluginsPresent) result.problems.push_back("plugins/ is missing");
    else if (result.pluginDlls == 0) result.problems.push_back("plugins/ contains no DLLs");
    if (result.primaryPresent && !result.architectureCompatible)
        result.problems.push_back("libvlc architecture is " + result.architecture +
                                  ", but this FML process needs x64");
    result.valid = result.primaryPresent && result.corePresent &&
                   result.pluginsPresent && result.pluginDlls > 0 &&
                   result.architectureCompatible;
    return result;
}

std::vector<NativeProviderProbe> discoverLibVlcProviders(
        const std::vector<fs::path>& roots) {
    std::vector<NativeProviderProbe> output;
    std::set<std::string> seen;
    std::error_code ec;
    auto offer = [&](const fs::path& candidate) {
        const std::string key = normalizedPathKey(candidate);
        if (!seen.insert(key).second) return;
        NativeProviderProbe probe = probeLibVlcProvider(candidate);
        if (probe.primaryPresent || probe.corePresent || probe.pluginsPresent)
            output.push_back(std::move(probe));
    };
    for (const fs::path& root : roots) {
        if (root.empty()) continue;
        offer(root);
        offer(root / "bin");
        offer(root.parent_path());
        if (!fs::is_directory(root, ec)) { ec.clear(); continue; }
        for (const auto& entry : fs::directory_iterator(
                 root, fs::directory_options::skip_permission_denied, ec)) {
            if (ec) { ec.clear(); break; }
            if (!entry.is_directory(ec)) continue;
            offer(entry.path());
            offer(entry.path() / "bin");
        }
        ec.clear();
    }
    std::stable_sort(output.begin(), output.end(), [](const auto& a, const auto& b) {
        if (a.valid != b.valid) return a.valid > b.valid;
        return a.pluginDlls > b.pluginDlls;
    });
    return output;
}

fs::path nativeProviderConfigFile(const fs::path& configDirectory) {
    return configDirectory / "native-providers.json";
}

fs::path loadNativeProviderSelection(const fs::path& configDirectory,
                                     const std::string& providerId) {
    const json config = loadConfig(nativeProviderConfigFile(configDirectory));
    try {
        const auto& providers = config.at("providers");
        const auto& provider = providers.at(providerId);
        if (provider.is_object() && provider.contains("root") &&
            provider["root"].is_string())
            return fs::u8path(provider["root"].get<std::string>());
    } catch (...) {}
    return {};
}

bool saveNativeProviderSelection(const fs::path& configDirectory,
                                 const std::string& providerId,
                                 const fs::path& root,
                                 std::string& error) {
    error.clear();
    if (providerId.empty()) { error = "provider id is empty"; return false; }
    const NativeProviderProbe validation = providerId == "libvlc"
        ? probeLibVlcProvider(root) : NativeProviderProbe{};
    if (providerId == "libvlc" && !validation.valid) {
        error = validation.problems.empty() ? "invalid libVLC provider"
                                            : validation.problems.front();
        return false;
    }
    std::error_code ec;
    fs::create_directories(configDirectory, ec);
    if (ec) { error = "cannot create config directory: " + ec.message(); return false; }
    const fs::path file = nativeProviderConfigFile(configDirectory);
    json config = loadConfig(file);
    if (!config.is_object()) config = json::object();
    config["schema"] = 1;
    config["providers"][providerId] = {
        {"root", fs::absolute(root, ec).lexically_normal().u8string()}
    };
    if (ec) { error = "cannot normalize provider path: " + ec.message(); return false; }
    const fs::path temporary = file.parent_path() /
        fs::u8path(file.filename().u8string() + ".tmp");
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) { error = "cannot create temporary provider config"; return false; }
        output << config.dump(2) << '\n';
        if (!output) { error = "cannot write temporary provider config"; return false; }
    }
#ifdef _WIN32
    if (!MoveFileExW(temporary.wstring().c_str(), file.wstring().c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "cannot replace provider config (Win32 " +
                std::to_string(GetLastError()) + ")";
        fs::remove(temporary, ec);
        return false;
    }
#else
    fs::rename(temporary, file, ec);
    if (ec) { error = "cannot replace provider config: " + ec.message(); return false; }
#endif
    return true;
}

}  // namespace fml
