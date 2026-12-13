#pragma once

#include "../fml_core/Diagnostics.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace fml {

// La ausencia de una cadena dentro de un ejecutable compilado no demuestra que
// la API no exista. Por eso el probe estatico distingue "no observada" de
// "ausente" y deja las afirmaciones fuertes para el addon de probe dinamico.
enum class RuntimeCapabilityState { Observed, NotObserved, DynamicProbeRequired };

inline const char* toString(RuntimeCapabilityState state) {
    switch (state) {
        case RuntimeCapabilityState::Observed:             return "observed";
        case RuntimeCapabilityState::NotObserved:          return "not-observed";
        case RuntimeCapabilityState::DynamicProbeRequired: return "dynamic-probe-required";
    }
    return "unknown";
}

struct RuntimeCapabilityEvidence {
    std::string id;
    RuntimeCapabilityState state = RuntimeCapabilityState::NotObserved;
    std::string evidence;
};

struct RuntimeComponentFingerprint {
    std::string path;       // relativa a la carpeta del runtime
    std::uintmax_t size = 0;
    std::string sha256;
};

struct EngineFingerprint {
    int schemaVersion = 1;
    std::string rootPath;
    std::string executablePath;
    std::string executableName;
    std::string executableSha256;
    // Hash del EXE y de todos los DLL/NDLL hermanos. Es la identidad que
    // invalida caches de capacidades cuando cambia cualquier pieza del ABI.
    std::string runtimeSha256;
    std::string family;          // codename-current-symbol-surface / legacy-or-custom / unknown
    std::string versionEvidence; // nunca se inventa una version que el binario no publica
    float confidence = 0.0f;
    bool validPortableExecutable = false;
    std::vector<RuntimeComponentFingerprint> components;
    std::vector<RuntimeCapabilityEvidence> capabilities;
    std::vector<std::string> evidence;
};

// Localiza una build ejecutable sin ejecutar ni hashear nada. Ademas de una
// distribucion oficial (EXE junto a assets/), reconoce las salidas estandar de
// un checkout de Codename: export/{release,debug}/windows/bin. Devuelve la
// carpeta que contiene el EXE, o nullopt si el checkout aun no fue compilado.
std::optional<std::filesystem::path> locateEngineRuntime(
    const std::filesystem::path& input);

// Inspeccion completamente de solo lectura. Acepta una carpeta de runtime o un
// .exe concreto y nunca ejecuta codigo del mod/motor.
Result<EngineFingerprint> inspectEngineRuntime(const std::filesystem::path& input,
                                               DiagnosticSink& sink);

}  // namespace fml
