#pragma once

#include "ScriptHostClient.hpp"
#include "ScriptQueueBudget.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fml {

struct ScriptCommandBatch {
    std::shared_ptr<ScriptQueueBudget::Lease> budget;
    std::uint64_t generation = 0;
    std::string operation;
    // El hook, cuando `operation` es "Dispatch". Sin el, el evento mutado que
    // devuelve el host llega sin saber de que hook viene.
    std::string hook;
    std::string sessionId;
    bool ok = false;
    std::string error;
    // Ultimo callback anunciado por el host antes de perder la respuesta.
    // `scriptIds` identifica el archivo; conservar tambien esta frontera
    // permite aislar solo postUpdate/onDraw/etc. sin retirar sus funciones
    // publicas del ScriptPack.
    std::string culpritCallback;
    nlohmann::json reply;
    std::vector<Diagnostic> clientDiagnostics;
    std::vector<std::string> scriptIds;
};

// Serializa todo el lifecycle HScript en un worker dedicado. El hilo de UI
// prepara una instantanea inmutable (codigo + nombres virtuales), encola hooks
// y recoge CommandBatch completos; nunca espera a un pipe ni ejecuta HScript.
class ScriptCoordinator {
public:
    ScriptCoordinator() = default;
    ~ScriptCoordinator();
    ScriptCoordinator(const ScriptCoordinator&) = delete;
    ScriptCoordinator& operator=(const ScriptCoordinator&) = delete;

    bool start(const std::filesystem::path& hostExecutable,
               ScriptHostLimits limits = {});
    void stop();

    // Cancela logicamente la sesion anterior y devuelve su generacion. Los
    // resultados tardios de una generacion vieja se descartan al drenar.
    std::uint64_t loadGraph(const Vfs& vfs, ProjectIndex& project,
                            const std::vector<std::string>& scriptIds,
                            std::string sessionId, DiagnosticSink& sink,
                            nlohmann::json context = nlohmann::json::object());
    void dispatch(std::uint64_t generation, std::string hook,
                  nlohmann::json args = nlohmann::json::array());
    // Un seek entrega de golpe todos los eventos anteriores a la posicion.
    // Mandarlos de uno en uno cuesta una ida y vuelta por tubería cada uno;
    // en un chart de 400 eventos eso es lo que se nota al mover el cursor.
    void dispatchBatch(std::uint64_t generation, nlohmann::json calls);
    void advance(std::uint64_t generation, double deltaSeconds, double timeMs,
                 double beat, double step, double bpm,
                 nlohmann::json cameraMove = nlohmann::json::object(),
                 nlohmann::json beforeCalls = nlohmann::json::array(),
                 nlohmann::json afterCalls = nlohmann::json::array());
    void replayTimeline(std::uint64_t generation, nlohmann::json samples);
    void setVisualCommandsEnabled(std::uint64_t generation, bool enabled);

    std::vector<ScriptCommandBatch> drain();
    void apply(std::vector<ScriptCommandBatch> batches, ProjectIndex& project,
               DiagnosticSink& sink);

    std::uint64_t generation() const { return m_generation.load(); }
    bool busy() const { return m_busy.load(); }
    ScriptQueueBudget::Stats queueStats() const {return m_budget.stats();}

private:
    enum class WorkKind { LoadGraph, Dispatch, DispatchBatch, Advance, ReplayTimeline, SetVisual, Stop };
    struct Work {
        std::shared_ptr<ScriptQueueBudget::Lease> budget;
        std::shared_ptr<const Vfs> snapshot;
        std::vector<ScriptDescriptor> sources;
        WorkKind kind = WorkKind::Dispatch;
        std::uint64_t generation = 0;
        std::string sessionId;
        std::string operation;
        std::string hook;
        nlohmann::json payload = nlohmann::json::object();
        std::vector<std::string> scriptIds;
    };

    void run();
    void pushResult(ScriptCommandBatch result);
    bool enqueueLocked(Work work);
    void overflowLocked(std::uint64_t generation);
    ScriptQueueBudget m_budget;
    static void markFailure(ProjectIndex& project, const ScriptCommandBatch& batch);

    std::filesystem::path m_executable;
    ScriptHostLimits m_limits;
    ScriptHostClient m_host;
    std::shared_ptr<std::atomic<bool>> m_cancellation = std::make_shared<std::atomic<bool>>(false);
    std::thread m_worker;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<Work> m_work;
    std::deque<ScriptCommandBatch> m_results;
    std::atomic<std::uint64_t> m_generation{0};
    std::atomic<std::uint64_t> m_failedGeneration{0};
    std::atomic<bool> m_busy{false};
    bool m_stopping = false;
    std::string m_activeSession;
    std::string m_requestedSession;
    std::vector<std::string> m_requestedScriptIds;
};

}  // namespace fml
