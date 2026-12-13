#pragma once

#include "../fml_core/Diagnostics.hpp"
#include "../fml_core/Model.hpp"
#include "../fml_io/Vfs.hpp"
#include "../../third_party/json.hpp"

#include <cstdint>
#include <atomic>
#include <memory>
#include <filesystem>
#include <string>
#include <vector>
#include <functional>

namespace fml {

// Inventario seguro que recibe el host: conserva los textos que HScript puede
// importar y los metadatos minimos de imagen que Flixel expone tras loadGraphic.
// Nunca transmite rutas fisicas ni pixeles al proceso aislado.
//
// El `sink` es opcional pero importa: cuando el presupuesto de texto no da para
// todo el proyecto, los assets que se quedan fuera siguen existiendo para
// `Assets.exists` y devuelven cadena vacia en `Assets.getText`. Sin un aviso en
// el momento del arranque, eso solo se ve mucho despues como un script muerto.
nlohmann::json buildRuntimeAssetManifest(const Vfs& vfs, DiagnosticSink* sink = nullptr,
    const std::function<bool()>& cancelled = {});

struct ScriptHostLimits {
    std::uint64_t processMemoryBytes = 1024ull * 1024ull * 1024ull;
    std::uint32_t maxFrameBytes = 64u * 1024u * 1024u;
    // Limite del mensaje logico despues de reensamblar frames fragmentados.
    // Es independiente del frame fisico para conservar una cota de memoria.
    std::uint32_t maxMessageBytes = 256u * 1024u * 1024u;
    std::uint32_t helloTimeoutMs = 2000;
    std::uint32_t parseTimeoutMs = 2000;
    std::uint32_t compileTimeoutMs = 15000;
    std::uint32_t lifecycleTimeoutMs = 5000;
    std::uint32_t callbackTimeoutMs = 250;
    // One wall-clock budget for sending a complete logical request, including
    // all chunks. Independent of the script's CPU/callback timeout.
    std::uint32_t writeTimeoutMs = 5000;
    // A complete operation is bounded even if a faulty host keeps reporting
    // progress or drips bytes continuously. Callback CPU budgets remain separate.
    std::uint32_t maxRequestWallTimeMs = 120000;
};

// Cliente del proceso Haxe aislado. El proceso principal conserva la VFS y las
// rutas fisicas; el host solo recibe codigo, rutas virtuales y datos de juego.
// Toda respuesta se valida antes de que un CommandBatch pueda tocar la escena.
class ScriptHostClient {
public:
    ScriptHostClient() = default;
    ~ScriptHostClient();
    ScriptHostClient(const ScriptHostClient&) = delete;
    ScriptHostClient& operator=(const ScriptHostClient&) = delete;

    bool start(const std::filesystem::path& executable, DiagnosticSink& sink,
               ScriptHostLimits limits = {});
    void shutdown(DiagnosticSink* sink = nullptr);
    // Configure only while the client is stopped, on its owning thread.
    // Other threads may set the shared flag, never close this client's handles.
    void setCancellationSignal(std::shared_ptr<const std::atomic<bool>> signal) {
        m_cancellation = std::move(signal);
    }

    bool running() const;
    const std::filesystem::path& executable() const { return m_executable; }
    const std::string& lastProgressScript() const { return m_lastProgressScript; }
    const std::string& lastProgressCallback() const { return m_lastProgressCallback; }

    Result<nlohmann::json> request(const std::string& operation,
                                   const std::string& sessionId,
                                   nlohmann::json payload,
                                   std::uint32_t timeoutMs,
                                   DiagnosticSink& sink);

    Result<nlohmann::json> compileGraph(const Vfs& vfs, ProjectIndex& project,
                                        const std::vector<std::string>& scriptIds,
                                        const std::string& sessionId,
                                        DiagnosticSink& sink);
    Result<nlohmann::json> startSession(ProjectIndex& project,
                                        const std::string& sessionId,
                                        DiagnosticSink& sink);
    Result<nlohmann::json> dispatch(ProjectIndex& project,
                                    const std::string& sessionId,
                                    const std::string& hook,
                                    const nlohmann::json& args,
                                    DiagnosticSink& sink);
    Result<nlohmann::json> advance(ProjectIndex& project,
                                   const std::string& sessionId,
                                   double deltaSeconds, double timeMs,
                                   double beat, double step, double bpm,
                                   DiagnosticSink& sink);
    Result<nlohmann::json> setVisualCommandsEnabled(ProjectIndex& project,
                                                    const std::string& sessionId,
                                                    bool enabled,
                                                    DiagnosticSink& sink);

    static void applyReplyToReports(ProjectIndex& project,
                                    const nlohmann::json& reply,
                                    DiagnosticSink& sink);

private:
    bool sendFrame(const nlohmann::json& value, std::string& error);
    bool writeFrameBytes(const std::string& text, std::string& error, std::uint64_t deadline);
    bool cancelled() const { return m_cancellation && m_cancellation->load(); }
    bool receiveFrame(nlohmann::json& value, std::uint32_t timeoutMs,
                      std::string& error, bool& timedOut);
    void closeProcess(bool terminate);

    void* m_process = nullptr;
    std::shared_ptr<const std::atomic<bool>> m_cancellation;
    void* m_thread = nullptr;
    void* m_job = nullptr;
    void* m_stdinWrite = nullptr;
    void* m_stdoutRead = nullptr;
    std::filesystem::path m_executable;
    ScriptHostLimits m_limits;
    std::uint64_t m_requestSequence = 0;
    std::uint64_t m_activeRequestDeadline = 0;
    std::int64_t m_lastHostSequence = -1;
    std::string m_lastProgressScript;
    std::string m_lastProgressCallback;
    std::uint64_t m_lastHostCurrentBytes = 0;
    std::uint64_t m_lastHostReservedBytes = 0;
    std::uint64_t m_lastHostCollections = 0;
};

}  // namespace fml
