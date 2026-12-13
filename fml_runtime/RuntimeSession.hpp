#pragma once

#include "../fml_core/Chart.hpp"
#include "Scene.hpp"
#include "ScriptCoordinator.hpp"

#include <cstddef>
#include <filesystem>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace fml {

struct RuntimeObjectState {
    std::string id;
    std::string name;
    std::string kind;
    std::string parentId = "scene";
    std::string linkedObjectId; // actor primario -> marcador visual del stage
    int stageObjectIndex = -1;
    bool attached = false;
    bool alive = true;
    bool inScene = false;
    // Distingue un objeto de bootstrap (que existe aunque nunca haya recibido
    // add()) de uno que el script agrego o retiro expresamente. Es necesario
    // para respetar grupos removidos sin ocultar las referencias base de UI.
    bool membershipMutated = false;
    // Compensacion de transporte: SyncVisualState puede repetir x/y calculados
    // con dimensiones provisionales despues de screenCenter. Se conserva por
    // eje hasta que el script escriba una posicion o cambie el tamano.
    int screenCenterAxes = 0;
    std::string asset;
    std::map<std::string, nlohmann::json> properties;
    // Propiedades escritas por un lote HScript confirmado. Las propiedades de
    // bootstrap son contexto, no overrides del modelo declarativo.
    std::set<std::string> mutatedProperties;
    std::vector<nlohmann::json> animations;
    std::vector<std::string> removedAnimations;
    // Un override FlxBasic.onDraw reemplaza el dibujo normal. Cada entrada es
    // la instantanea visual capturada en una llamada explicita a sprite.draw().
    bool customDraw = false;
    std::vector<nlohmann::json> drawPasses;
};

struct RuntimeAssetRead {
    std::string path;
    std::string requestedPath;
    std::string scriptId;
    std::string callback;
    double timeMs = 0.0;
};

// Selecciona que parte del estado visual confirmado puede materializarse como
// StageObject. HudAndNotes se usa cuando el modchart del mundo esta apagado,
// pero el usuario quiere conservar las transformaciones de notas y HUD.
enum class RuntimeStageProjection {
    Full,
    HudAndNotes
};

// Estado estable que consume el renderer. Cada particion script+callback se
// confirma de forma atomica; una particion rechazada conserva su estado previo
// sin deshacer las particiones validas de otros scripts.
class RuntimeObjectRegistry {
public:
    nlohmann::json bootstrap(const UniversalStage& stage,
                             const UniversalChart* chart = nullptr,
                             const std::vector<UniversalCharacter>* characters = nullptr,
                             const nlohmann::json& actorMarkers = nlohmann::json::object());
    bool applyAtomic(const nlohmann::json& commands, DiagnosticSink& sink,
                     std::string* rejectedReason = nullptr);
    // La respuesta del host ya contiene los comandos como JSON. Las
    // particiones script+callback solo necesitan una vista de esos valores;
    // copiarlos a otro array por cada frame convertia modcharts densos en
    // trabajo de CPU y memoria antes de que se aplicara una sola mutacion.
    // Los punteros viven durante el pump que consume la respuesta.
    bool applyAtomic(const std::vector<const nlohmann::json*>& commands,
                     DiagnosticSink& sink,
                     std::string* rejectedReason = nullptr);
    UniversalStage applyToStage(
        const UniversalStage& source,
        RuntimeStageProjection projection = RuntimeStageProjection::Full) const;

    // Clasificacion semantica, no por nombre de mod/cancion: reconoce UI,
    // notas, strumlines, comboGroup, health bars y descendientes/camaras HUD.
    // La usa tambien la app para limitar shaders por sprite al mismo dominio.
    bool isHudOrNoteObject(const std::string& objectId) const;

    // Expone una instantanea visual que un script confirmo para UN objeto del
    // stage. Es observacion de runtime: quien llama decide explicitamente si
    // la copia al borrador de authoring; nunca se serializa por si sola.
    bool observeStageObject(std::size_t sourceIndex, const StageObject& source,
                            StageObject& observed,
                            std::set<std::string>* mutatedProperties = nullptr) const;

    const std::map<std::string, RuntimeObjectState>& objects() const { return m_objects; }
    const std::vector<std::string>& sceneOrder() const { return m_sceneOrder; }
    const std::vector<std::string>& cameraOrder() const { return m_cameraOrder; }
    const std::set<std::string>& videoObjectIds() const { return m_videoObjectIds; }
    const std::vector<RuntimeAssetRead>& observedAssetReads() const {
        return m_observedAssetReads;
    }
    // Eventos que un script anadio a la lista viva, aun sin programar.
    std::vector<ChartEvent> takeInjectedEvents() {
        std::vector<ChartEvent> taken;
        taken.swap(m_injectedEvents);
        return taken;
    }
    std::size_t lastJournalSize() const { return m_lastJournalSize; }
    std::size_t notesDeleted() const { return m_notesDeleted; }
    std::size_t notesDeletedWithShader() const { return m_notesDeletedWithShader; }
    int lastDeleteListeners() const { return m_lastDeleteListeners; }
    const std::string& lastDeleteBucket() const { return m_lastDeleteBucket; }
    std::size_t deleteListenersRun() const { return m_deleteListenersRun; }
    std::size_t lastCommandCount() const { return m_lastCommandCount; }
    const std::set<std::string>& characterObjectIds() const {
        return m_characterObjectIds;
    }
    const std::set<std::string>& overlayObjectIds() const {
        return m_overlayObjectIds;
    }
    const std::set<std::string>& shaderOwnerObjectIds() const {
        return m_shaderOwnerObjectIds;
    }
    std::uint64_t revision() const { return m_revision; }

private:
    bool applyOne(const nlohmann::json& command, std::string& error,
                  std::vector<Diagnostic>& warnings);
    static void applyProperties(const RuntimeObjectState& state, StageObject& object,
                                bool onlyMutated);
    static StageObject makeStageObject(const RuntimeObjectState& state);

    std::map<std::string, RuntimeObjectState> m_objects;
    std::vector<std::string> m_sceneOrder;
    // Vista ordenada de sceneOrder limitada a lo que puede materializarse como
    // StageObject. Charts densos agregan miles de notas/grupos al arbol, pero
    // recorrerlos para descubrir en cada frame que no son parte del stage es
    // trabajo puramente redundante. El cache solo se invalida con cambios de
    // membresia, orden o clase visual; x/y/alpha no cambian sus candidatos.
    mutable std::vector<std::string> m_projectableSceneOrder;
    mutable bool m_projectableSceneOrderDirty = true;
    // FlxCameraManager.list tiene orden propio. Mezclarlo con sceneOrder hacia
    // que camaras temporales se compusieran por orden de primer uso y que una
    // camara retirada siguiera dibujando sus franjas/overlays.
    std::vector<std::string> m_cameraOrder;
    // Indices pequenos para consumidores que corren cada frame. Un chart puede
    // tener miles de notas, pero normalmente solo 0-2 videos y 2-5 actores.
    std::set<std::string> m_videoObjectIds;
    std::set<std::string> m_characterObjectIds;
    // Sprites/textos que puede resumir el diagnostico de overlays. Mantener
    // este indice evita que una instantanea de log recorra cada nota del chart.
    std::set<std::string> m_overlayObjectIds;
    std::set<std::string> m_shaderOwnerObjectIds;
    std::vector<RuntimeAssetRead> m_observedAssetReads;
    std::set<std::string> m_observedAssetReadKeys;
    std::vector<ChartEvent> m_injectedEvents;
    std::uint64_t m_revision = 0;

    // Diario de deshacer de un lote. `applyAtomic` copiaba el registro ENTERO
    // para poder revertir, y el registro tiene un objeto por nota: 11.432 en
    // `Rejected VIP`, copiados una a tres veces por frame. Medido: ~30 ms por
    // copia, 193 de 240 frames por encima de 8 ms.
    //
    // Ahora se aplica en el sitio y se anota el estado ANTERIOR de cada objeto
    // la primera vez que se toca. Un `optional` vacio significa «no existia»,
    // que es como se revierte un CreateObject.
    std::map<std::string, std::optional<RuntimeObjectState>> m_journal;
    // Cuanto costo el ultimo lote, en objetos anotados y comandos aplicados.
    // Un pump lento no dice por si solo si el problema es el numero de
    // comandos o el de objetos que hay que poder deshacer.
    std::size_t m_lastJournalSize = 0;
    std::size_t m_lastCommandCount = 0;
    // Notas retiradas de juego desde que arranco la sesion. Un modchart que
    // recicla recursos por nota -shaders, sprites- depende de que esto ocurra;
    // si el contador no sube, lo que el mod cree que devuelve no vuelve.
    std::size_t m_notesDeleted = 0;
    std::size_t m_notesDeletedWithShader = 0;
    int m_lastDeleteListeners = -1;
    std::string m_lastDeleteBucket;
    std::size_t m_deleteListenersRun = 0;
    void remember(const std::string& id);
    void refreshDiagnosticIndexes(const std::string& id);
};

enum class RuntimeSessionState { Inactive, Starting, Active, Partial, Failed };

struct RuntimeCallbackFailure {
    std::string scriptId;
    std::string callback;
};

// Desglose del ultimo pump del runtime. Se conserva aun cuando el pump no fue
// lento para que quien lo perfila pueda decidir su propio umbral. Ningun campo
// participa en la simulacion: es observabilidad del trabajo ya realizado.
struct RuntimePumpMetrics {
    std::size_t batches = 0;
    std::size_t commands = 0;
    std::size_t sourceCommands = 0;
    std::size_t partitions = 0;
    std::size_t journalObjects = 0;
    double drainMs = 0.0;
    double projectionMs = 0.0;
    double reportsMs = 0.0;
    double stateMs = 0.0;
};

struct RuntimeTimeoutRecoveryDecision {
    std::vector<RuntimeCallbackFailure> retry;
    std::vector<RuntimeCallbackFailure> isolate;
};

// Una sola pausa de scheduler (seek, ventana sin foco, carga del sistema) no es
// evidencia suficiente para retirar codigo del mod. El primer timeout cercano
// reconstruye la sesion intacta; solo una reincidencia inmediata en el mismo
// callback autoriza aislar esa frontera.
//
// Esa regla reconoce un SITIO malo, pero no un callback cronicamente lento.
// Medido en una cancion de 10 minutos con modchart pesado: el mismo
// `postUpdate` se paso del presupuesto a los 163 s y otra vez a los 286 s. Como
// distan 123 segundos, ninguna de las dos veces contaba como reincidencia: la
// marca volvia a 1 y la respuesta era reconstruir la sesion **otra vez**. Y
// cada reconstruccion cuesta un congelon de mas de un segundo y le borra al
// modchart todo lo que llevaba construido, que es justo el sintoma de «se
// sobrecarga y deja de verse bien».
//
// Asi que hay dos formas de agotar la paciencia, no una: reincidir en el mismo
// punto, o repetir a lo largo de la cancion. La segunda se cuenta con
// `lifetime`, que NO se reinicia por lejania — solo al cambiar de seleccion o
// al recargar scripts, que es cuando el codigo puede haber cambiado.
class RuntimeTimeoutRecoveryPolicy {
public:
    // Incidentes distintos del mismo callback que se toleran antes de aislarlo.
    // Cada uno ya costo una reconstruccion visible, asi que el margen es corto.
    // Por encima de dos, insistir solo repite el congelon.
    static constexpr int kChronicStrikes = 3;

    RuntimeTimeoutRecoveryDecision record(
        const std::vector<RuntimeCallbackFailure>& failures,
        double positionMs, double observedAtMs);
    void clear() { m_strikes.clear(); }
    // Cuantos incidentes acumula un callback en esta seleccion. Para el log:
    // sin este numero, un aislamiento cronico y uno inmediato son
    // indistinguibles desde fuera.
    int lifetimeStrikes(const std::string& scriptId,
                        const std::string& callback) const;

private:
    // El separador vive en UN sitio: repetirlo en cada llamada era una via
    // facil de que las dos claves dejaran de coincidir sin que nada avisara.
    // Separador imposible en un nombre de script o de callback.
    static constexpr char kStrikeSeparator = static_cast<char>(0x1f);
    static std::string strikeKey(const std::string& scriptId,
                                 const std::string& callback) {
        return scriptId + kStrikeSeparator + callback;
    }

    struct Strike {
        int count = 0;
        int lifetime = 0;
        double positionMs = 0.0;
        double observedAtMs = 0.0;
    };
    std::map<std::string, Strike> m_strikes;
};

class RuntimeSession {
public:
    bool initialize(const std::filesystem::path& hostExecutable,
                    ScriptHostLimits limits = {});
    void shutdown();

    std::uint64_t startPreview(const Vfs& vfs, ProjectIndex& project,
                               const UniversalStage& stage,
                               const UniversalChart* chart,
                               const std::vector<std::string>& scriptIds,
                               const std::string& sessionKey,
                               DiagnosticSink& sink,
                               nlohmann::json previewOptions =
                                   nlohmann::json::object(),
                               nlohmann::json runtimePolicy =
                                   nlohmann::json::object());
    void dispatch(const std::string& hook,
                  nlohmann::json args = nlohmann::json::array());
    // Varios hooks en una sola peticion. Un seek reentrega todos los eventos
    // anteriores a la posicion, y de uno en uno cada uno cuesta una ida y
    // vuelta al proceso del host: es lo que hace pesado mover el cursor.
    void dispatchBatch(nlohmann::json calls);

    // El evento MUTADO que devolvio el host, por hook. Codename deja que un
    // script cambie el evento y luego usa el valor cambiado: `event.sprite` en
    // onStrumCreation (StrumLine.hx:392-408) decide el noteskin, y un modchart
    // toca la nota igual. El host ya lo devuelve en `dispatchResult` —
    // fml_hostcheck lo comprueba— pero hasta ahora se tiraba en el pump, asi
    // que nada de lo que un script decidia podia llegar al dibujo.
    //
    // Es asincrono, como todo el runtime: el resultado aparece en un pump
    // posterior. Para lo que decide una vez por cancion (el noteskin) eso es un
    // frame de retraso; para lo que cambia cada frame, el consumidor compara
    // contra lo ultimo que vio.
    struct DispatchOutcome {
        std::string    hook;
        // `$eventId` es metadato de transporte y vuelve en el snapshot aunque
        // no sea un campo editable del evento. Permite correlacionar respuestas
        // fuera de orden; la posicion queda solo como repliegue legacy.
        std::string    eventId;
        nlohmann::json event;     // el facade completo, ya mutado
    };
    const std::vector<DispatchOutcome>& dispatchOutcomes() const {
        return m_dispatchOutcomes;
    }
    void clearDispatchOutcomes() { m_dispatchOutcomes.clear(); }
    void advance(double deltaSeconds, double timeMs, double beat,
                 double step, double bpm,
                 nlohmann::json cameraMove = nlohmann::json::object(),
                 nlohmann::json beforeCalls = nlohmann::json::array(),
                 nlohmann::json afterCalls = nlohmann::json::array());
    void replayTimeline(nlohmann::json samples);
    void setVisualCommandsEnabled(bool enabled);
    // Devuelve cuantos lotes se aplicaron en esta llamada. Sin ese numero no
    // se puede distinguir «un lote enorme» de «el worker se quedo atras y hay
    // cola», que piden arreglos distintos.
    int pump(ProjectIndex& project, DiagnosticSink& sink);

    UniversalStage applyToStage(
            const UniversalStage& source,
            RuntimeStageProjection projection = RuntimeStageProjection::Full) const {
        // Partial no invalida el estado confirmado. Los bloqueos, excepciones
        // de un script y particiones rechazadas conservan los resultados de los
        // demas; solo un fallo del host/protocolo revoca la propiedad global.
        return ownsVisualState()
            ? m_objects.applyToStage(source, projection) : source;
    }
    // `roster` permite resolver un personaje que un script metio en el hueco
    // y que no es el que declara el chart. Sin el, un cambio de personaje solo
    // podia mover y escalar al original, nunca sustituirlo.
    CharacterBinding applyToBinding(
        const CharacterBinding& source,
        const std::vector<UniversalCharacter>* roster = nullptr) const;
    // Quien opta a cada hueco del reparto, tal cual lo ve applyToBinding.
    // Sin esto, un cambio de personaje que no llega a verse solo se puede
    // investigar adivinando: no hay forma de saber si el candidato no
    // existe, no tiene rol, o existe pero pierde frente a otro.
    std::string characterCastReport() const;
    // Que objetos llevan shader asignado, tal cual llega del host. Sin esto,
    // un shader por sprite que no se dibuja no dice si falto la asignacion,
    // la compilacion o el enlace.
    std::string spriteShaderReport() const;
    // Sprites grandes creados en tiempo de ejecucion: velos, barras
    // cinematicas y rellenos de pantalla. Son los que tapan la escena cuando
    // se dibujan a un tamano o una posicion que no les toca.
    std::string overlayReport() const;
    // Eventos que un script anadio a la lista viva y que la linea de tiempo
    // aun no ha programado. El motor los despacha igual que a los del chart.
    std::vector<ChartEvent> takeInjectedEvents() {
        return m_objects.takeInjectedEvents();
    }
    bool observeStageObject(std::size_t sourceIndex, const StageObject& source,
                            StageObject& observed,
                            std::set<std::string>* mutatedProperties = nullptr) const {
        return ownsVisualState() && m_objects.observeStageObject(
            sourceIndex, source, observed, mutatedProperties);
    }
    bool ownsVisualState() const { return m_visualStateUsable; }
    RuntimeSessionState state() const { return m_state; }
    // Active puede alcanzarse al confirmar CompileGraph mientras StartSession
    // (create/postCreate) sigue en el worker. Un replay solo es seguro despues
    // de esta segunda frontera, cuando PlayState.events y las lecturas de assets
    // iniciales ya fueron publicadas.
    bool lifecycleReady() const { return m_lifecycleReady; }
    const std::string& sessionKey() const { return m_sessionKey; }
    const std::string& lastError() const { return m_lastError; }
    // Solo se llena cuando el host atribuyo un timeout de callback a scripts
    // concretos. El proceso principal puede reintentar y, si reincide, aislar
    // la frontera exacta; un fallo de transporte sin culpable no entra en bucle.
    const std::vector<std::string>& recoverableFailureScriptIds() const {
        return m_recoverableFailureScriptIds;
    }
    const std::vector<RuntimeCallbackFailure>& recoverableFailureCallbacks() const {
        return m_recoverableFailureCallbacks;
    }
    // Las listas se vaciaban solo al reconstruir la sesion. Mientras un
    // timeout costaba siempre una reconstruccion eso bastaba; ahora un
    // callback lento puede absorberse sin reconstruir, y si el incidente no se
    // drena la recuperacion lo vuelve a contar en el frame siguiente, llega a
    // dos golpes en la misma posicion y aisla por una demora unica.
    void clearRecoverableFailures() {
        m_recoverableFailureScriptIds.clear();
        m_recoverableFailureCallbacks.clear();
    }
    bool busy() const { return m_scripts.busy(); }
    std::uint64_t generation() const { return m_generation; }
    // Numero de respuestas ReplayTimeline confirmadas en la generacion viva.
    // Permite a la presentacion esperar la frontera FINAL de un seek sin
    // interpretar estados intermedios como si ya fueran el resultado estable.
    std::uint64_t replayTimelineResponses() const {
        return m_replayTimelineResponses;
    }
    std::uint64_t sceneRevision() const { return m_objects.revision(); }
    const std::vector<std::string>& scriptIds() const { return m_scriptIds; }
    const RuntimeObjectRegistry& objectRegistry() const { return m_objects; }
    const RuntimePumpMetrics& lastPumpMetrics() const { return m_lastPumpMetrics; }
    // Bounded telemetry from the last confirmed worker response.
    const nlohmann::json& executionTelemetry() const { return m_executionTelemetry; }
    const std::deque<nlohmann::json>& recentLogs() const {return m_recentLogs;}
    std::vector<nlohmann::json> drainPlaybackActions();

private:
    ScriptCoordinator m_scripts;
    RuntimeObjectRegistry m_objects;
    RuntimePumpMetrics m_lastPumpMetrics;
    nlohmann::json m_executionTelemetry = nlohmann::json::object();
    RuntimeSessionState m_state = RuntimeSessionState::Inactive;
    std::string m_sessionKey;
    std::string m_lastError;
    std::uint64_t m_generation = 0;
    std::uint64_t m_replayTimelineResponses = 0;
    std::vector<std::string> m_scriptIds;
    std::vector<std::string> m_recoverableFailureScriptIds;
    std::vector<RuntimeCallbackFailure> m_recoverableFailureCallbacks;
    bool m_visualCommandsEnabled = true;
    bool m_lifecycleReady = false;
    std::vector<nlohmann::json> m_playbackActions;
    std::deque<nlohmann::json> m_recentLogs;
    std::vector<DispatchOutcome> m_dispatchOutcomes;
    mutable std::vector<UniversalCharacter> m_runtimeCharacters;
    // Persistente durante la generacion: si una particion C++ se rechazo, la
    // sesion sigue siendo Partial aunque el siguiente pump no traiga comandos.
    bool m_commandProjectionPartial = false;
    // Independiente del resumen Active/Partial: una sesion parcial sigue
    // publicando todas sus particiones confirmadas. Solo un fallo de
    // host/protocolo hace inseguro el registro completo.
    bool m_visualStateUsable = false;
};

}  // namespace fml
