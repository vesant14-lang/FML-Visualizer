// fml_app — Editor nativo de charts de Codename.
//
// La unidad estructural no es "rival/jugador/GF", sino ChartStrumLine. Cada
// linea conserva personajes, posicion de stage, receptores, velocidad y notas.
// Los eventos locales viven en el chart y los globales en events.json.
#pragma once

#include "../fml_core/Chart.hpp"
#include "../fml_core/ChartDocumentIdentity.hpp"
#include "../fml_core/Diagnostics.hpp"
#include "../fml_core/Fx.hpp"
#include "../fml_core/Model.hpp"
#include "../fml_formats/EventSchema.hpp"
#include "../fml_formats/ChartExchange.hpp"
#include "../fml_formats/SongMeta.hpp"
#include "../fml_io/Vfs.hpp"
#include "ChartReferences.hpp"

#include <filesystem>
#include <functional>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fml {

struct ChartEditorHost {
    ProjectIndex*   px      = nullptr;
    Vfs*            vfs     = nullptr;
    DiagnosticSink* sink    = nullptr;
    UniversalChart* chart   = nullptr;
    const TimeMap*  timeMap = nullptr;

    std::string rootPath, sessionStamp;
    // Siempre fuera del proyecto (por defecto LOCALAPPDATA/FunkinModLab).
    // El autosave escribe aqui snapshots de recuperacion, nunca el mod vivo.
    std::string recoveryRootPath;

    std::function<double()>                 positionMs;
    std::function<void(double)>             seek;
    std::function<bool()>                   playing;
    std::function<void()>                   togglePlay;
    std::function<double()>                 durationMs;
    // Picos ya decodificados para dibujar la onda. Un timeline que enseña la
    // musica debajo se lee como un editor de video: la cancion deja de ser un
    // eje abstracto y pasa a ser algo con forma sobre lo que colocar cosas.
    std::function<std::vector<float>(size_t)> waveformPeaks;
    std::function<float()>                  playbackRate;
    std::function<void(float)>              setPlaybackRate;
    std::function<double()>                 previewOffsetMs;
    std::function<void(double)>             setPreviewOffsetMs;
    // El FX Editor muestra la misma escena renderizada por la ventana principal.
    // La textura se captura antes de dibujar ImGui y los contextos de los
    // viewports la comparten.
    std::function<unsigned int()>           previewTexture;
    std::function<int()>                    previewTextureWidth;
    std::function<int()>                    previewTextureHeight;
    // Region UV del marco 1280x720 de camGame dentro de la textura anterior.
    // La captura contiene el lienzo completo del editor; recortarla evita que
    // los paneles/pan/zoom hagan que la escena aparezca diminuta en Song FX.
    // Orden: u superior-izquierda, v superior-izquierda, u inferior-derecha,
    // v inferior-derecha (ya con la orientacion OpenGL aplicada).
    std::function<std::array<float, 4>()>    previewCameraUv;
    // Ajusta solo la navegacion del editor para que el marco vuelva a quedar
    // completamente visible. Nunca escribe stage, chart ni estado runtime.
    std::function<void()>                   fitPreviewCameraFrame;
    // El runtime exacto es un backend distinto: estos callbacks entregan el
    // framebuffer compuesto por Codename, nunca una reconstruccion de FML.
    std::function<bool()>                   exactPreviewRunning;
    std::function<bool()>                   exactPreviewAvailable;
    std::function<unsigned int()>           exactPreviewTexture;
    std::function<int()>                    exactPreviewTextureWidth;
    std::function<int()>                    exactPreviewTextureHeight;
    std::function<std::string()>            exactPreviewStatus;
    // Solicita preparar y abrir el runtime desde la propia ventana FX. Es una
    // accion manual directa: cargar canciones nunca abre Exact por su cuenta.
    std::function<void()>                   requestExactPreview;
    std::function<bool()>                   effectsPreviewEnabled;
    std::function<void(bool)>               setEffectsPreviewEnabled;
    std::function<bool()>                   hudNoteEffectsPreviewEnabled;
    std::function<void(bool)>               setHudNoteEffectsPreviewEnabled;
    std::function<void(const std::string&)> setStatus;
    // Identidad del chart que App tiene cargado en este instante. El editor
    // nunca puede serializar el modelo vivo a la ruta de otro documento.
    std::function<ChartDocumentIdentity()>  activeChartDocument;
    // Abre el flujo para crear una capa editable cuando se intenta guardar el
    // juego base. El borrador se conserva en la app mientras se crea el mod.
    std::function<void()>                   requestWritableMod;
    // Los dialogos nativos pertenecen al shell. El editor solo declara la
    // intencion; los resultados vuelven por import*/export* debajo.
    // Lo que el proyecto tiene, para poder ofrecer un reemplazo cuando un chart
    // importado pide algo que no esta.
    std::function<std::vector<std::string>()> projectStageIds;
    std::function<std::vector<std::string>()> projectCharacterIds;
    // Trae un personaje de Psych desde su JSON. Devuelve false y el motivo.
std::function<bool(const std::string& jsonPath, std::string& report, std::string& importedId)>
                                            bringPsychCharacter;
    // Y el escenario: lo convierte y se trae sus imagenes.
std::function<bool(const std::string& jsonPath, std::string& report, std::string& importedId)>
                                            bringPsychStage;

    std::function<void()>                   requestPsychImport;
    std::function<void()>                   requestPsychExport;
    std::function<void()>                   requestFunkinImport;
    std::function<void()>                   timelineChanged;
    // Recalcula stage y bindings cuando cambia stage/personajes/strumlines.
    std::function<void()>                   structureChanged;
    struct NoteSpritePreview {
        unsigned int texture = 0;
        float u0=0, v0=0, u1=1, v1=1;
        float aspect=1;
        bool rotated=false;
    };
    // Same native game/notes/<type> asset as Codename and gameplay preview.
    // Texture handles are resolved per frame, never cached across eviction.
    std::function<NoteSpritePreview(const std::string&,int)> noteSpritePreview;
};

class ChartEditorWorkspace;

class ChartEditor {
public:
    enum class PendingWritableAction { None, Save, Convert };

    ChartEditor();
    ~ChartEditor();
    ChartEditor(const ChartEditor&) = delete;
    ChartEditor& operator=(const ChartEditor&) = delete;

    void open(ChartEditorHost& host, const std::string& songVirtualPath,
              const std::string& songId, const std::string& difficulty);
    void openEffects(ChartEditorHost& host, const std::string& songVirtualPath,
                     const std::string& songId, const std::string& difficulty);
    // Todas las rutas de cierre pasan por la misma confirmacion. Esto tambien
    // protege a futuros botones/atajos que llamen close() directamente.
    void close() { if (m_dirty) m_confirmClose = true; else m_open = false; }
    bool isOpen() const { return m_open; }
    bool effectsOpen() const { return m_fxOpen; }
    void draw(ChartEditorHost& host);
    bool dirty() const { return m_dirty; }
    // App llama esto ANTES de sustituir chart/VFS/proyecto. Un borrador no se
    // descarta de forma implicita; el cambio queda bloqueado hasta resolverlo.
    bool prepareForDocumentReplacement(ChartEditorHost& host,
                                       const ChartDocumentIdentity& next,
                                       const std::string& action);
    bool prepareForContextReplacement(ChartEditorHost& host,
                                      const std::string& action);
    bool savePendingChanges(ChartEditorHost& host) {
        return !m_dirty || save(host);
    }
    void cancelPendingWritableAction() {
        m_pendingWritableAction = PendingWritableAction::None;
    }
    void discardPendingChanges(ChartEditorHost& host) {
        if (m_dirty) discard(host);
    }
    void setInspectorTab(int tab) {
        m_inspectorTab = tab < 0 ? 0 : (tab > 2 ? 2 : tab);
        m_requestedInspectorTab = m_inspectorTab;
    }
    void importPsychFiles(ChartEditorHost& host,
                          const std::vector<std::string>& paths);
    void importFunkinFiles(ChartEditorHost& host,
                           const std::vector<std::string>& paths);
    void exportPsychFile(ChartEditorHost& host, const std::string& path);
    // Runtime discovery can add read-only external cues without changing the
    // authoring draft. The event grid reads the chart directly; the derived FX
    // document only needs an invalidation flag.
    void observedEventsChanged() {
        m_fxNeedsRebuild = true;
        ++m_timelineRevision;
    }

public:
    static int selfCheckEventInspection();
    static int selfCheckSaving();
private:
    friend class ChartEditorWorkspace;

    struct Snapshot {
        UniversalChart chart;
        SongMeta       meta;
        std::string    label;
        bool           rewriteChartNative = false;
    };

    bool        m_open = false;
    bool        m_fxOpen = false;
    ChartDocumentIdentity m_document;
    std::string m_songPath, m_songId, m_difficulty;
    std::string m_chartPath, m_eventsPath, m_metaPath;
    std::filesystem::path m_chartReal, m_eventsReal, m_metaReal;
    std::string m_pristineText, m_eventsText, m_metaText;
    struct Baseline {std::filesystem::path target;std::optional<std::string> hash;bool valid=false;};
    std::vector<Baseline> m_diskBaselines;
    void drawFxBeat(ChartEditorHost& host,ChartEvent& event);
    void captureDiskBaselines(ChartEditorHost& host);
    void verifyDiskBaselines();
    void adoptWrittenBaseline(const std::filesystem::path& path,const std::string& text);
    UniversalChart m_pristineChart;
    SongMeta       m_metaDraft, m_metaPristine;
    bool        m_dirty = false;
    bool        m_legacy = false;
    // Un import externo ya es un modelo Codename, pero el texto pristine puede
    // seguir siendo legacy. La siguiente escritura debe reconstruir el JSON
    // nativo completo sin confundir ese estado con el baseline de disco.
    bool        m_rewriteChartNative = false;
    bool        m_confirmClose = false;
    bool        m_saveFailed = false;
    bool        m_documentMismatchReported = false;
    std::string m_status;
    std::filesystem::path m_recoveryPath;
    // Guardar/convertir desde base-only abre la creacion de un mod. La accion
    // queda aqui y se ejecuta una vez que la nueva capa ya esta montada.
    PendingWritableAction m_pendingWritableAction = PendingWritableAction::None;

    std::vector<EventSchema> m_catalog;
    int  m_newEventType = 1;
    int  m_eventFilter = 0;       // 0 todos, 1 personaje, 2 camara, 3 ritmo, 4 otros
    int  m_selectedEvent = -1;
    int  m_selectedStrumLine = 0;
    int  m_inspectorTab = 0;      // 0 evento, 1 strumlines, 2 cancion
    // SetSelected solo debe emitirse durante UN frame. Mantenerlo activo hace
    // que ImGui pelee contra el click del usuario y alternen dos pestanas.
    int  m_requestedInspectorTab = -1;
    int  m_confirmRemoveLine = -1;
    int  m_confirmRemoveType = -1;

    // ---- Seleccion y portapapeles de notas -------------------------------
    //
    // Sin esto no se puede chartear: un estribillo que se repite hay que
    // ponerlo nota a nota. Es el bloque que el charter del motor tiene entero
    // (`note.selectAll`, `note.selectMeasure`, `edit.copy/cut/paste/delete`) y
    // el que le faltaba a FML.
    //
    // Los indices apuntan a `chart.notes`, asi que CUALQUIER operacion que
    // reordene o borre notas tiene que limpiarlos: un indice viejo no apunta a
    // la nota equivocada, apunta a una nota real distinta, que es peor.
    std::vector<int> m_selectedNotes;

    // El portapapeles guarda notas COMPLETAS, no indices, y su tiempo relativo
    // al inicio de lo copiado. Pegar en otro punto de la cancion -o en otra
    // cancion- conserva la figura ritmica.
    struct ClipboardNote {
        double      offsetMs = 0.0;   // respecto a la primera nota copiada
        int         lane = 0;
        int         direction = 0;
        double      sustainMs = 0.0;
        int         strumLine = 0;
        std::string type;
        int singerStrumLine = -1;
        std::string sourceJson;
    };
    std::vector<ClipboardNote> m_clipboard;

    // Arrastre de seleccion por rectangulo sobre la rejilla.
    bool  m_marqueeActive = false;
    float m_marqueeFromX = 0.0f, m_marqueeFromY = 0.0f;

    // Lo que habia bajo el cursor cuando se abrio el menu contextual. Se congela
    // al abrirlo: el raton se mueve mientras el menu esta abierto, y operar
    // sobre «lo que hay ahora debajo» actuaria sobre otra cosa.
    // ---- Identidad de personaje dentro de la rejilla ----------------------
    //
    // Una strumline puede llevar varios personajes, y en el motor CANTAN TODOS
    // salvo que un script estreche `event.characters` (`PlayState.hx:1834`).
    // FML no puede adivinar ese enrutado -depende del script del mod- asi que
    // no se inventa: un personaje «tiene» las notas de las lineas en cuyo
    // roster aparece, que es lo unico cierto sin ejecutar el mod.
    //
    // El color y la visibilidad son estado del EDITOR, no del chart: escribirlos
    // en el .json corromperia el archivo del mod con datos que el motor no
    // conoce.
    struct CharacterStyle {
        std::string  name;
        unsigned int color = 0xFFFFFFFFu;   // ABGR, el orden que usa ImU32
        bool         visible = true;
    };
    std::vector<CharacterStyle> m_characterStyles;
    // Colorear por personaje en vez de por carril. El carril dice QUE tecla es;
    // el personaje dice QUIEN la canta, y con varios en una linea eso es lo que
    // no se podia ver.
    bool m_colorByCharacter = false;
    // Nombre del personaje aislado, o vacio. Aislar no BORRA nada: atenua lo
    // demas, porque esconder notas que luego «Seleccionar todo» alcanzaria seria
    // una forma silenciosa de borrar lo que no ves.
    std::string m_soloCharacter;

    void refreshCharacterStyles(const UniversalChart& chart);
    const CharacterStyle* characterStyleFor(const ChartStrumLine& line) const;
    bool  lineHasVisibleCharacter(const ChartStrumLine& line) const;
    void  drawCharacterPalette(ChartEditorHost& host);
    bool  noteLineVisible(const UniversalChart& chart, const ChartNote& note) const;

    int    m_contextNote = -1;
    int    m_contextEvent = -1;
    int    m_contextLine = -1;
    int    m_contextLane = -1;
    double m_contextBeat = 0.0;
    void   drawGridContextMenu(ChartEditorHost& host);

    double sustainStepMs(ChartEditorHost& host) const;
    bool  noteSelected(int index) const;
    void  toggleNoteSelection(int index, bool additive);
    void  clearNoteSelection();
    void  selectAllNotes(const UniversalChart& chart);
    void  selectMeasureNotes(const UniversalChart& chart, const TimeMap& map,
                             double positionMs);
    void  copySelection(const UniversalChart& chart);
    void  deleteSelection(ChartEditorHost& host);
    void  pasteClipboard(ChartEditorHost& host, double positionMs);
    void  nudgeSustain(ChartEditorHost& host, double deltaMs);

    // Documento FX derivado. ChartEvent sigue siendo la unica fuente de verdad:
    // esta proyeccion se reconstruye despues de cada cambio y nunca se guarda
    // por separado en esta primera fase.
    FxDocument m_fx;
    bool m_fxNeedsRebuild = true;
    // Estado de la ventana FX independiente. No se mezcla con la cuadricula de
    // notas; comparte solamente el documento y el historial de guardado.
    bool m_showFxLanes = false;
    int  m_selectedFxCue = -1;
    int  m_fxCategoryFilter = 0;
    int  m_newFxCatalogIndex = -1;
    bool m_newFxGlobal = false;
    bool m_confirmFxClose = false;
    bool m_fxFollow = true;
    float m_fxPixelsPerBeat = 72.0f;
    float m_fxLeftBeat = 0.0f;
    FxTargetKind m_fxObjectKind = FxTargetKind::Unknown;
    std::string m_fxObjectId;
    struct FxTimelineRow {
        std::string label;
        FxCategory category = FxCategory::Other;
        FxTargetRef target;
        std::vector<int> cues;
    };
    std::vector<FxTimelineRow> m_fxTimelineRows;
    // 0 = todos; 1..8 = mismo orden que fxCategoryOrder(). Evita construir
    // decenas de miles de widgets cada frame en modcharts grandes.
    std::array<std::vector<int>, 9> m_fxCueIndices;

    // Vista y transporte.
    // Codename uses 40 px per step, or 160 px per beat, as its neutral scale.
    float m_pxPerBeat = 160.0f;
    int   m_snap = 4;
    bool  m_follow = true;
    // CE-1: oculta visualmente las demas lineas sin borrarlas ni renumerarlas.
    // La seleccion estructural existente sigue siendo la identidad estable.
    bool  m_focusSelectedLine = false;
    float m_topBeat = 0.0f;
    int   m_noteType = 0;
    double m_maxSustainMs = 0.0;
    bool   m_noteRangeDirty = true;
    int    m_dragNote = -1;
    double m_dragStartBeat = 0.0;
    // R1/R2 workspace state is separate from document I/O. The monotonically
    // increasing revision invalidates its temporal index after any mutation.
    std::unique_ptr<ChartEditorWorkspace> m_workspace;
    std::uint64_t m_timelineRevision = 1;

    // Herramientas de seguridad/offset.
    bool   m_autoSave = true;
    double m_lastChangeAt = 0.0;
    double m_lastAutoSaveAt = 0.0;
    float  m_shiftMs = 0.0f;
    bool   m_shiftGlobalEvents = false;
    std::vector<Snapshot> m_undo, m_redo;
    std::string m_activeEditLabel;

    ChartImportBundle m_pendingImport;
    int  m_pendingImportDifficulty = 0;
    // Lo que el chart importado NOMBRA y este proyecto no tiene. La regla vive
    // en `ChartReferences`, que la comparten los tres sitios por donde entra un
    // chart.
    std::vector<ChartReference> m_importRefs;
    // De quien es el reparto: del chart que entra o del que la cancion tiene.
    ChartCompositionChoice m_importComposition = ChartCompositionChoice::FromChart;
    void refreshImportReferences(ChartEditorHost& host);
    ChartReferenceHost referenceHost(ChartEditorHost& host) const;
    bool m_hasPendingImport = false;
    bool m_openImportPreview = false;

    void drawMenuBar(ChartEditorHost& host);
    void drawImportPreview(ChartEditorHost& host);
    void drawToolbar(ChartEditorHost& host);
    void drawInspector(ChartEditorHost& host);
    void drawEffectsTimeline(ChartEditorHost& host);
    void drawEventInspector(ChartEditorHost& host);
    void drawEventParameters(ChartEditorHost& host, ChartEvent& event,
                             const EventSchema* schema);
    void drawStrumLineInspector(ChartEditorHost& host);
    void drawSongInspector(ChartEditorHost& host);
    void drawFxEditor(ChartEditorHost& host);
    void drawFxTransport(ChartEditorHost& host);
    void drawFxObjects(ChartEditorHost& host);
    void drawFxPreview(ChartEditorHost& host);
    void drawFxProperties(ChartEditorHost& host);
    void drawFxTimeline(ChartEditorHost& host);
    void rebuildFxDocument(ChartEditorHost& host);
    void addFxEventAtPlayhead(ChartEditorHost& host, int catalogIndex, bool global);
    void loadDocument(ChartEditorHost& host, const std::string& songVirtualPath,
                      const std::string& songId, const std::string& difficulty);
    void refreshWriteTargets(ChartEditorHost& host);
    bool documentMatchesActive(ChartEditorHost& host, const std::string& operation);
    bool requestedDocumentMatchesActive(ChartEditorHost& host,
                                        const ChartDocumentIdentity& requested,
                                        const std::string& operation);
    void detachDocument();

    bool save(ChartEditorHost& host);
    bool saveRecovery(ChartEditorHost& host);
    void discard(ChartEditorHost& host);
    void convertToNative(ChartEditorHost& host);
    void applyPendingImport(ChartEditorHost& host);
    void checkpoint(ChartEditorHost& host, const std::string& label);
    void undo(ChartEditorHost& host);
    void redo(ChartEditorHost& host);
    void changed(ChartEditorHost& host, bool timeline, bool structure = false);
    void refreshDerivedCharacters(UniversalChart& chart) const;
    void moveStrumLine(ChartEditorHost& host, int from, int to);
    void removeStrumLine(ChartEditorHost& host, int index);
    void remapEventStrumLines(UniversalChart& chart, int from, int to,
                              bool removing);

    int noteAt(const UniversalChart& chart, int strumLine, int lane, double beat,
               const TimeMap& map) const;
};

}  // namespace fml
