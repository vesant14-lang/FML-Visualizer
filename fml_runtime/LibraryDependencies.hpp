#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace fml {

// Una dependencia de HScript no queda satisfecha por un solo archivo. Este
// modulo separa lo que se puede inspeccionar (fuente Haxe) de lo que el proceso
// puede ejecutar (adaptador enlazado y, cuando aplica, runtime nativo).
struct HaxelibProbe {
    std::string package;
    std::string version;
    std::filesystem::path packageRoot;
    std::filesystem::path sourceRoot;
    std::filesystem::path manifest;
    bool found = false;
};

struct NativeProviderProbe {
    std::filesystem::path root;
    std::filesystem::path primaryDll;
    std::filesystem::path coreDll;
    std::filesystem::path pluginsRoot;
    std::string architecture;
    std::size_t pluginDlls = 0;
    bool primaryPresent = false;
    bool corePresent = false;
    bool pluginsPresent = false;
    bool architectureCompatible = false;
    bool valid = false;
    std::vector<std::string> problems;
};

// Devuelve el paquete que normalmente posee un import. Los tipos core y la
// biblioteca estandar no son haxelib descargables y devuelven una cadena vacia.
std::string haxelibPackageForImport(const std::string& dottedImport);

HaxelibProbe probeHaxelib(const std::string& package,
                          const std::vector<std::string>& sourceRoots);

NativeProviderProbe probeLibVlcProvider(const std::filesystem::path& root);

// Solo recorre candidatos acotados: la raiz, bin/ y un nivel de hijos. Nunca
// hace una busqueda recursiva por todo un disco o por todo el mod.
std::vector<NativeProviderProbe> discoverLibVlcProviders(
    const std::vector<std::filesystem::path>& roots);

std::filesystem::path nativeProviderConfigFile(
    const std::filesystem::path& configDirectory);
std::filesystem::path loadNativeProviderSelection(
    const std::filesystem::path& configDirectory, const std::string& providerId);
bool saveNativeProviderSelection(const std::filesystem::path& configDirectory,
                                 const std::string& providerId,
                                 const std::filesystem::path& root,
                                 std::string& error);

}  // namespace fml
