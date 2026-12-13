#pragma once

#include "EngineFingerprint.hpp"
#include "../../third_party/json.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace fml {

// Solicitud declarativa para preparar una sesion que ejecutara el runtime
// exacto del mod. Crear el plan y materializarlo NO ejecuta ningun proceso.
struct RuntimeBridgeRequest {
    std::filesystem::path runtime;
    std::filesystem::path modRoot;       // carpeta del mod o archivo zip/cnemod
    std::string modName;
    bool baseGameOnly = false;           // no requiere mod escribible ni -mod
    // Procedencia del chart ganador en la VFS. No equivale a tener un mod
    // montado: una cancion heredada de assets debe conservar fromMods=false
    // aunque el proyecto activo escriba overrides en mods/<Mod>.
    bool chartFromMods = false;
    std::string song;
    std::string difficulty;
    std::string variant;
    // Estado inicial de la vista exacta. Stage y personajes se proyectan en
    // ChartData antes de construir PlayState, igual que la ruta nativa.
    std::string stageOverride;
    std::vector<std::string> playerCharacters;
    std::vector<std::string> opponentCharacters;
    std::vector<std::string> girlfriendCharacters;
    double startPositionMs = 0.0;
    bool startPaused = true;
    // Exact Preview es una sesion de inspeccion directa, no Story Mode. Los
    // dialogos/cutscenes introductorios no deben bloquear el frame solicitado.
    bool skipIntroCutscene = true;
    std::filesystem::path sessionRoot;   // siempre fuera del runtime y del mod
    std::filesystem::path addonsRoot;    // vacio => <runtime>/addons
};

struct RuntimeBridgePlan {
    int schemaVersion = 3;
    EngineFingerprint engine;
    std::filesystem::path modRoot;
    std::filesystem::path modsFolder;
    std::filesystem::path originalAddonsRoot;
    std::filesystem::path sessionRoot;
    std::filesystem::path sessionAddonsRoot;
    std::filesystem::path bridgeAddonRoot;
    std::filesystem::path telemetryPath;
    std::filesystem::path consoleLogPath;
    std::filesystem::path controlPath;
    std::filesystem::path manifestPath;
    std::string modName;
    bool baseGameOnly = false;
    bool chartFromMods = false;
    std::string song;
    std::string difficulty;
    std::string variant;
    std::string stageOverride;
    std::vector<std::string> playerCharacters;
    std::vector<std::string> opponentCharacters;
    std::vector<std::string> girlfriendCharacters;
    double startPositionMs = 0.0;
    bool startPaused = true;
    bool skipIntroCutscene = true;
    std::vector<std::string> arguments;
    std::vector<std::string> requiredPermissions;
    std::vector<std::string> blockers;
    std::vector<std::string> warnings;
    std::size_t mirroredAddonFiles = 0;
    std::uintmax_t mirroredAddonBytes = 0;
    bool requiresNativeExecutionConsent = true;

    bool readyToMaterialize() const { return blockers.empty(); }
};

// Solo inspecciona. No crea carpetas, no copia addons y no inicia el motor.
Result<RuntimeBridgePlan> createRuntimeBridgePlan(const RuntimeBridgeRequest& request,
                                                  DiagnosticSink& sink);

// Crea una sesion nueva. Rechaza carpetas no vacias para no sobreescribir una
// sesion anterior. Los addons se copian; nunca se enlazan con el original.
bool materializeRuntimeBridge(const RuntimeBridgePlan& plan, DiagnosticSink& sink);

// Publico para pruebas y para mostrar exactamente que codigo se inyectara antes
// de pedir permiso al usuario.
std::string renderRuntimeBridgeGlobal(const RuntimeBridgePlan& plan);

// El puente exacto es deliberadamente otro backend. El editor seguro nunca
// mezcla estos resultados con su escena declarativa: este controlador prepara
// una copia aislada en un worker y solo inicia el motor despues de una accion
// explicita de la UI.
enum class RuntimeBridgeSessionState {
    Idle,
    Preparing,
    Ready,
    Running,
    Stopped,
    Failed,
};

inline const char* toString(RuntimeBridgeSessionState state) {
    switch (state) {
        case RuntimeBridgeSessionState::Idle:      return "idle";
        case RuntimeBridgeSessionState::Preparing: return "preparing";
        case RuntimeBridgeSessionState::Ready:     return "ready";
        case RuntimeBridgeSessionState::Running:   return "running";
        case RuntimeBridgeSessionState::Stopped:   return "stopped";
        case RuntimeBridgeSessionState::Failed:    return "failed";
    }
    return "unknown";
}

struct RuntimeBridgeTelemetry {
    std::uint64_t sequence = 0;
    std::string kind;
    nlohmann::json payload = nlohmann::json::object();
};

// El canal de control es intencionalmente pequeno. Cada comando debe poder
// confirmarse desde el runtime exacto; si una build no puede aplicarlo, el
// bridge devuelve un rechazo en vez de fingir que la UI y el juego coinciden.
enum class RuntimeBridgeControl {
    Play,
    Pause,
    SetVolume,
    RequestSnapshot,
    Seek,
    LoadSelection,
    SetExecutionMode,
};

inline const char* toString(RuntimeBridgeControl control) {
    switch (control) {
        case RuntimeBridgeControl::Play:            return "play";
        case RuntimeBridgeControl::Pause:           return "pause";
        case RuntimeBridgeControl::SetVolume:       return "set-volume";
        case RuntimeBridgeControl::RequestSnapshot: return "request-snapshot";
        case RuntimeBridgeControl::Seek:             return "seek";
        case RuntimeBridgeControl::LoadSelection:    return "load-selection";
        case RuntimeBridgeControl::SetExecutionMode: return "set-execution-mode";
    }
    return "unknown";
}

class RuntimeBridgeController {
public:
    RuntimeBridgeController();
    ~RuntimeBridgeController();
    RuntimeBridgeController(const RuntimeBridgeController&) = delete;
    RuntimeBridgeController& operator=(const RuntimeBridgeController&) = delete;

    // Planear, fingerprintar y copiar addons puede costar cientos de ms. Esta
    // funcion solo encola el trabajo y nunca bloquea el hilo de render.
    bool prepare(RuntimeBridgeRequest request, DiagnosticSink& sink);
    // Recoge el resultado del worker, telemetria nueva y la salida del proceso.
    // Debe llamarse una vez por frame desde el hilo principal.
    void pump(DiagnosticSink& sink);

    // launch() requiere que la UI ya haya obtenido consentimiento. No se llama
    // desde prepare() ni desde pump() bajo ninguna circunstancia.
    bool launch(DiagnosticSink& sink);
    // Acepta un control transaccional. Si ya hay una revision en vuelo se
    // conserva en una cola corta y coalescente (seek/volumen/seleccion mas
    // recientes ganan), evitando que un scrub rapido pierda la sincronizacion.
    // La aplicacion real se observa con lastAcknowledgedControlRevision().
    bool sendControl(RuntimeBridgeControl control,
                     nlohmann::json payload,
                     DiagnosticSink& sink);
    void stop();
    void reset();

    RuntimeBridgeSessionState state() const;
    bool busy() const;
    const std::string& status() const;
    const RuntimeBridgePlan* plan() const;
    std::uint32_t processId() const;
    const std::vector<RuntimeBridgeTelemetry>& telemetry() const;
    const nlohmann::json& latestSnapshot() const;
    bool handshakeComplete() const;
    const nlohmann::json& capabilities() const;
    // Manifest observado dentro del ScriptPack real del PlayState activo. Se
    // publica solo al alcanzar selection-ready, nunca se infiere del scanner.
    const nlohmann::json& nativeScripts() const;
    std::uint64_t controlRevision() const;
    std::uint64_t lastAcknowledgedControlRevision() const;
    std::size_t queuedControlCount() const;
    const std::string& lastAcknowledgedControlCommand() const;
    std::uint64_t latestSnapshotSequence() const;
    const nlohmann::json& currentSelection() const;
    bool selectionChangePending() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace fml
