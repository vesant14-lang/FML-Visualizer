// fml_app - Editor visual no lineal con fuentes propias del mod.
//
// La V1 es deliberadamente declarativa: imagenes, texto y el framebuffer del
// gameplay se colocan en un lienzo 16:9 y viven como clips sobre la waveform.
// No escribe HScript ni altera el mod. El proyecto se guarda fuera del mod y
// puede evolucionar hacia el render offline sin cambiar el formato del chart.
#pragma once
#include "VisualizerPersistence.hpp"

#include "FfmpegPipe.hpp"
#include "Mp4Writer.hpp"
#include "../fml_render/VlcVideo.hpp"
#include "../fml_core/VisualPatterns.hpp"
#include "../fml_core/VisualComposition.hpp"
#include "../fml_core/VisualMediaLibrary.hpp"
#include "../fml_core/CreativeFx.hpp"
#include "../fml_core/VisualExportCompletion.hpp"
#include "../fml_core/VisualTimelineLayout.hpp"
#include "../fml_core/VisualAffine2D.hpp"
#include "../fml_core/VisualParticles.hpp"
#include "../fml_core/VisualHoverClock.hpp"
#include "../fml_core/VisualMask.hpp"
#include "../fml_core/VisualParameterAudio.hpp"
#include "../fml_core/VisualSpectrumCache.hpp"
#include "../fml_core/VisualClipMotion.hpp"
#include "../fml_core/VisualVideoTime.hpp"
#include "../fml_core/VisualContentTiming.hpp"
#include "../fml_core/VisualSourceRange.hpp"
#include "../fml_core/VisualAdaptivePreview.hpp"
#include <map>
#include <unordered_map>

#include "../../third_party/imgui/imgui.h"

#include <array>
#include <tuple>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace fml {
struct CompoundCacheDraw;

class GlRenderer;
class FileDialog;
struct RenderList;

enum class VisualizerAssetKind { Stage, Character, Image, Font, Effect };

struct VisualizerAnimation {
    std::string name;
    int fps = 24;
    bool loop = false;
    int frameCount = 1;
};

// Recurso que el proyecto ya conoce. El visualizador no vuelve a recorrer el
// disco ni adivina formatos: Main traduce el indice universal a esta vista
// pequena y, cuando procede, entrega el recorte exacto de un atlas.
struct VisualizerAsset {
    VisualizerAssetKind kind = VisualizerAssetKind::Image;
    std::string id;
    std::string label;
    std::string source;
    float uv0x = 0.0f;
    float uv0y = 0.0f;
    float uv1x = 1.0f;
    float uv1y = 1.0f;
    float width = 0.0f;
    float height = 0.0f;
    std::vector<VisualizerAnimation> animations;
    // Procedencia para que la biblioteca pueda filtrar sin mutilar el indice.
    // `group` suele ser el stage/carpeta que contiene el recurso; la marca de
    // contexto se calcula con la cancion elegida DENTRO del visualizador.
    std::string group;
    bool inSourceSong = false;
};

struct VisualizerFrame {
    std::string source;
    float uv0x = 0.0f, uv0y = 0.0f, uv1x = 1.0f, uv1y = 1.0f;
    float width = 0.0f, height = 0.0f;
    // Desplazamiento del recorte respecto al origen estable del personaje.
    // Evita que un atlas trimado se recentre y "salte" en cada cuadro.
    float offsetX = 0.0f, offsetY = 0.0f;
    bool rotated = false;
    bool flipX = false, flipY = false;
    bool valid = false;
};

// Una animacion de Adobe Animate, convertida en HOJA DE SPRITES.
//
// POR QUE HACE FALTA. Un frame de Animate NO es un rectangulo del atlas: es
// una composicion de piezas, cada una con su transformacion. `VisualizerFrame`
// es un rectangulo de UV y no puede expresar eso, asi que el visualizador se
// rendia y acababa dibujando la lamina entera -de ahi los brazos y las piernas
// sueltos por el lienzo-.
//
// LA SOLUCION ES LA DEL VISOR DE PERSONAJES, no una segunda: se componen los
// frames con el mismo codigo. Aqui ademas se empaquetan en una rejilla y se
// suben como UNA textura, asi que a partir de ese punto el camino vuelve a ser
// el de siempre -un rectangulo de UV por frame- y no hay dos maneras de
// dibujar un personaje.
struct VisualizerAnimateSheet {
    bool ok = false;
    std::vector<unsigned char> rgba;      // width * height * 4
    int width = 0, height = 0;
    int frameWidth = 0, frameHeight = 0;
    int columns = 0, frames = 0;
    // Del lienzo COMPARTIDO que usa el compositor: todos los frames tienen el
    // mismo origen, que es lo que evita que el personaje se recentre solo.
    int originX = 0, originY = 0;
    int fps = 24;
    std::string error;
};

struct VisualizerStrumLine {
    int index = -1;
    int type = 0;
    int keyCount = 4;
    std::string position;
    std::vector<std::string> characters;
    // La velocidad EFECTIVA de esta linea, ya resuelta por quien sabe de
    // motores: la de la linea si la declara, si no la del chart
    // (Strum.hx:123-127). El visualizador no vuelve a derivar esa regla.
    float scrollSpeed = 1.0f;
};

struct VisualizerNoteMarker {
    double timeMs = 0.0;
    double sustainMs = 0.0;
    int strumLine = -1;
    int lane = 0;
    int direction = 0;
};

struct VisualizerEventMarker {
    double timeMs = 0.0;
    std::string name;
    std::string source;
    bool global = false;
    bool detectedOnly = false;
};

struct VisualizerTempoChange {
    double timeMs = 0.0;
    float bpm = 100.0f;
};

// Snapshot inmutable de la fuente FNF elegida por el documento. No es una vista
// del chart abierto en Song Lab: el host la resuelve sin cambiar la seleccion,
// el audio ni el runtime del resto de FML.
struct VisualizerSongContext {
    std::string songId;
    std::string difficulty;
    std::string displayName;
    std::string stageId;
    int stepsPerBeat = 4;
    std::vector<std::string> characterIds;
    std::vector<VisualizerTempoChange> tempo;
    std::vector<VisualizerEventMarker> events;
    std::vector<VisualizerStrumLine> strumLines;
    std::vector<VisualizerNoteMarker> notes;
};

// Una cancion que el visualizador puede insertar POR SU CUENTA. El indice del
// proyecto ya las conoce; el visualizador no vuelve a recorrer el disco ni
// decide que es una cancion.
struct VisualizerSongChoice {
    std::string songId;
    std::string label;
    std::vector<std::string> difficulties;
};

// Una pista resuelta de esa cancion. `instrumental` separa el Inst de las
// voces, que es exactamente la eleccion que se hace al insertarla: hay
// visualizadores que quieren la mezcla y otros que solo quieren la base.
struct VisualizerAudioStem {
    std::string label;
    std::string realPath;
    bool instrumental = false;
};

class DiagnosticSink;

// ---------------------------------------------------------------------------
// Sincronizacion de un video con el reloj del documento
// ---------------------------------------------------------------------------
//
// libVLC es asincrono y tiene su propio reloj. `play` tarda en hacer efecto,
// una busqueda mandada demasiado pronto se pierde, `set_pause` durante la
// apertura no es fiable, y al terminar el medio nada responde. El camino del
// runtime (`VideoPreview.cpp`) ya se llevo todos esos golpes; esto es la
// version del visualizador con las mismas lecciones, escrita como una
// funcion PURA: recibe lo que se observa del reproductor y lo que se quiere,
// y devuelve las ordenes. Sin VLC delante se puede comprobar regla a regla.

// Lo que la capa recuerda entre cuadros. Nada de esto se cree sin mirar: todo
// se contrasta con `VideoPlayerView`, y si el reproductor cambio de
// generacion se tira entero.
struct VideoSyncMemory {
    std::uint64_t generation = 0;
    bool playSent = false;
    double pendingSeekMs = -1.0;
    double lastLocalMs = -1.0;
    double lastDriftCheckWallMs = -1.0e9;
    double lastRestartWallMs = -1.0e9;
    int pauseRequests = 0;
    int resumeRequests = 0;
    bool firstFrameSeen = false;
    bool formatSeen = false;
};

struct VideoSyncInput {
    VideoPlayerView player;
    double localMs = 0.0;          // instante pedido DENTRO del video
    double wallMs = 0.0;           // reloj de pared, para acotar y no insistir
    bool transportPlaying = false;
    bool active = true;            // el clip esta en pantalla; si no, precarga
    bool exporting = false;        // cada cuadro se pide expresamente
};

struct VideoSyncCommands {
    bool play = false;
    bool pause = false;
    bool resume = false;
    double seekMs = -1.0;
    // Por que, para el registro. Vacio cuando no hay nada que contar.
    std::string why;
};

VideoSyncCommands decideVideoSync(VideoSyncMemory& memory, const VideoSyncInput& in);

// El audio de un video, tal y como lo entrega el host. Se extrae con
// ffmpeg a un WAV en cache -en segundo plano- y entra en la mezcla del
// documento como una pista mas: es la unica forma de que suene sincronizado
// y de que llegue a la exportacion.
struct VisualizerVideoAudio {
    enum class State { Unavailable, Pending, Ready, Silent, Failed };
    State state = State::Unavailable;
    std::string wavPath;
    std::string error;
};

struct VisualizerHost {
    GlRenderer* renderer = nullptr;

    // Donde se apuntan los diagnosticos. El camino de video no escribia
    // nada: tres sesiones largas sin una sola linea. Cuando algo «funciona
    // fatal», el registro tiene que poder decir que paso.
    DiagnosticSink* sink = nullptr;
    std::function<double()> positionMs;
    std::function<double()> durationMs;
    std::function<std::vector<float>(size_t)> waveformPeaks;
    // Inst y Voices no son «el audio»: son dos fuentes que se mezclan. Un
    // visualizador que solo ve la mezcla no puede reaccionar a la voz sin
    // reaccionar tambien a la bateria, y colocar un corte contra la voz
    // mirando la onda de la mezcla es adivinar.
    std::function<std::vector<std::string>()> audioTracks;
    std::function<std::vector<float>(size_t, int)> trackWaveformPeaks;
    std::function<void(int, float)> setTrackGain;
    std::function<void(int, float)> setTrackPan;
    std::function<std::vector<float>(double, size_t)> spectrumBands;
    // Ventana con amplitud firmada. El espectro no puede reconstruir una onda
    // de osciloscopio: pierde fase y signo, asi que esta vista sale del PCM.
    std::function<std::vector<float>(double, double, size_t)> waveformWindow;
    std::function<bool()> playing;
    std::function<void()> togglePlay;
    std::function<void(double)> seek;
    // El audio del visualizador es SUYO. No es «la cancion que tenga abierta el
    // Preview»: es la que este documento eligio, y elegir aqui no cambia lo que
    // hay cargado en el resto de FML. Estas funciones son todo lo que hace
    // falta para escogerla, y ninguna de ellas mira el estado del Preview.
    std::function<std::vector<VisualizerSongChoice>()> songChoices;
    std::function<std::vector<VisualizerAudioStem>(const std::string& songId,
                                                   const std::string& difficulty)>
        songStems;
    std::function<bool(const std::string& songId,
                       const std::string& difficulty,
                       VisualizerSongContext& context,
                       std::string& error)> resolveSongContext;
    std::function<bool(const std::vector<std::string>& realPaths,
                       std::string& error)> loadOwnAudio;
    std::function<void()> clearOwnAudio;
    std::function<bool()> ownAudioReady;
    // El clip de gameplay es una vista EN VIVO del Preview, no un video
    // grabado: si el reloj del Preview no corre, esa capa se queda congelada
    // aunque el visualizador este reproduciendo. Separar los transportes dejo
    // esa capa sin reloj, asi que el visualizador arrastra el del Preview
    // cuando -y solo cuando- lo esta usando.
    std::function<void(bool playing, double positionMs)> driveGameplaySource;
    // Optional offline contract: return true only when the source texture is
    // ready for this exact DOCUMENT time, in the document's mod/song context.
    // Must not seek or mutate the user's independent live gameplay session.
    // A live texture alone is not proof that export frames are synchronized.
    std::function<bool(double atMs, std::string& error)> prepareGameplayExportFrame;
    // Audio de FUERA del mod. El selector solo ofrecia canciones indexadas, y
    // eso ataba el documento al corpus: una mezcla propia, un instrumental
    // descargado o un boceto en .ogg no tenian forma de entrar.
    // La mezcla en muestras, para meterla DENTRO del video. Las ganancias las
    // pone el documento -salen de sus clips de audio- y el PCM lo pone el
    // motor: ni el visualizador guarda copia del sonido ni el motor sabe donde
    // se corto un clip.
    // El montaje de audio del documento. Sin esto, un clip de audio no es mas
    // que una ventana de ganancia sobre la cancion: cortar solo calla y mover
    // un trozo suena al audio que ya vivia en el sitio nuevo.
    struct AudioClip {
        int    track = -1;
        double startMs = 0.0;
        double endMs = 0.0;
        double sourceStartMs = 0.0;
    };
    std::function<void(const std::vector<AudioClip>&)> setAudioClips;
    std::function<int()> audioSampleRate;
    std::function<int()> audioChannels;
    // Optional contract: changes whenever PCM, clip mapping or mixer-wide
    // analysis settings change. Without it, caching is limited to one scope.
    std::function<uint64_t()> audioAnalysisRevision;
    // Cuanto dura una pista del banco. Un clip que se estire al audio mas
    // largo no puede pasarse del final del SUYO.
    std::function<double(int track)> trackDurationMs;
    // El audio de un video, extraido en segundo plano y en cache. Se pregunta
    // cada cuadro y es barato: el trabajo solo se lanza la primera vez.
    std::function<VisualizerVideoAudio(const std::string& videoPath)> videoAudio;
    std::function<std::size_t(double fromMs, std::size_t frames,
                              const std::vector<float>& gains,
                              const std::vector<float>& pans,
                              std::vector<short>& out)> renderAudioMix;
    // Llegar al resultado de una exportacion. El visualizador no sabe de
    // sistemas operativos; el host si.
    std::function<void(const std::string& path)> revealPath;
    // UNA HOJA DE SPRITES SUELTA -Sparrow o Animate, de fuera del mod-
    // descrita como personaje: el host la monta y devuelve el recurso con
    // sus animaciones; a partir de ahi es un personaje mas.
    std::function<bool(const std::string& path, VisualizerAsset& asset, std::string& error)> mountSheet;
    // GUARDAR UN FOTOGRAMA EN EL STAGE. Recibe el PNG ya escrito en disco y
    // lo mete en el mod como sprite del stage abierto en el editor -o del
    // que se nombra-, cubriendo la camara (scroll 0, sin zoom) o en el mundo
    // alrededor de donde arranca la camara. `saveXml` escribe el stage en el
    // acto; si no, queda como borrador en el editor de stages.
    std::function<bool(const std::string& pngPath, int width, int height,
                       const std::string& stem, const std::string& stageId,
                       bool coverCamera, bool saveXml, std::string& error)> saveFrameToStage;
    std::function<void(const std::string& path)> openPath;
    // Etiquetas de un editor de audio. Los puntos que ya marcaste al montar la
    // cancion valen aqui tal cual.
    std::function<void()> requestLabelImport;
    std::function<void()> requestAudioImport;
    // Un solo dialogo para todo lo que el visualizador sabe colocar. Los de
    // por tipo se quedan: siguen valiendo cuando SI sabes lo que buscas, y
    // ademas son los que usan los menus.
    std::function<void()> requestMediaImport;
    // Una carpeta con fuentes -otro mod, una descarga-: el programa la
    // rastrea y sus .ttf/.otf entran en el selector.
    std::function<void()> requestFontFolder;
    std::function<void()> requestImageImport;
    std::function<void()> requestVideoImport;

    // Biblioteca montada del mod completo. No se filtra con el chart abierto;
    // el editor aplica filtros de busqueda y de fuente sin mutilar el indice.
    std::function<std::vector<VisualizerAsset>()> modAssets;
    std::function<VisualizerFrame(const std::string&, const std::string&, int)>
        characterFrame;
    // Un frame de la SKIN DE NOTAS del proyecto. Sin esto el Note Field dibuja
    // un esquema de rombos que no se parece a lo que sale jugando, y entonces
    // no sirve para lo unico para lo que existe: ensenar las notas.
    //
    // `role`: 0 receptor, 1 cuerpo de nota, 2 trozo de sostenido, 3 cola.
    // `direction` es 0..3 y ya viene reducida: el motor repite las flechas a
    // partir de la quinta tecla (StrumLine.hx:84), no es un limite de aqui.
    std::function<VisualizerFrame(int direction, int role)> noteFrame;
    // Vacia si ese personaje no es de Animate -entonces vale el camino normal-
    // o si no se pudo componer, y ahi `error` dice por que.
    std::function<VisualizerAnimateSheet(const std::string& characterId,
                                         const std::string& animationName)>
        animateSheet;
    std::function<std::vector<unsigned char>(const std::string&)> readAssetBytes;

    // Un Stage de la biblioteca es una composicion declarativa independiente,
    // no una captura del Song Lab. El host resuelve el id contra el indice del
    // mod y entrega las mismas ordenes de dibujo que usa Stage Lab, animadas
    // con el reloj propio de este documento.
    std::function<bool(const std::string& stageId, double clockMs, double beat,
                       bool playing, RenderList& out, std::string& error)>
        stageRenderList;

    // El gameplay es una fuente visual igual que una imagen, pero cambia cada
    // frame. FML conserva la autoridad sobre la textura y su orientacion.
    std::function<unsigned int()> gameplayTexture;
    std::function<int()> gameplayTextureWidth;
    std::function<int()> gameplayTextureHeight;
    std::function<bool()> gameplayTextureFlipY;
    // u0,v0,u1,v1 del marco 1280x720 dentro de la captura del Preview.
    std::function<std::array<float, 4>()> gameplayTextureUv;

    // El mismo proveedor seleccionado en Libraries. Si no existe, el clip de
    // video permanece en el timeline y muestra un placeholder explicativo.
    std::filesystem::path videoProviderRoot;

    std::string contextKey;
    std::filesystem::path storageRoot;
};

class VisualizerEditor {
public:
    VisualizerEditor();
    ~VisualizerEditor();
    VisualizerEditor(const VisualizerEditor&) = delete;
    VisualizerEditor& operator=(const VisualizerEditor&) = delete;

    bool isOpen() const { return m_open; }
    void setOpen(bool open) {
        if (open && !m_open) { m_focusRequested = true; m_welcomeVisible = true; }
        m_open = open;
    }

    void draw(VisualizerHost& host);
    void addImage(const std::string& absolutePath);
    void addVideo(const std::string& absolutePath);
    // Trae las fuentes de una carpeta al almacen de FML. Publica porque la
    // llama el host al cerrar el dialogo de carpeta.
    void importFontFolder(const std::string& path) { addFontFolder(path); }
    // Capa que espera un archivo nuevo en vez de una capa nueva. Cuando el
    // video de un documento ya no esta donde estaba, el mismo dialogo de
    // importar sirve para decir donde esta ahora.
    int m_relinkLayerId = -1;
    // La ruta de un archivo relativa a la carpeta del documento, o vacia si
    // no se puede -otra unidad, una fuente del mod-.
    std::string relativeToDocument(const std::string& absolutePath) const;
    // Las rutas llegan del dialogo nativo, ya en el hilo principal. Varias a la
    // vez a proposito: un inst y unas voces se eligen juntos, y separarlos en
    // dos pasos obligaria a repetir el dialogo para algo que es una sola
    // decision.
    void addImportedAudio(const std::vector<std::string>& absolutePaths);
    // Marcadores desde una pista de etiquetas de un editor de audio. Se anaden
    // a los que haya: quien importa dos veces suele querer sumar, no reemplazar
    // lo que ya habia colocado a mano.
    void addImportedMarkers(
        const std::vector<std::pair<double, std::string>>& labels);
    void addText();
    void addGameplay();
    void addSpectrum(int preset = 0);
    void addOscilloscope();
    void addGradient();
    void addNoteField();
    // Donde empieza un clip nuevo. Todo nacia en 0 y habia que arrastrarlo
    // hasta el sitio; en un editor lo que insertas aparece donde estas
    // mirando, que es donde esta el cabezal.
    float insertAtMs() const;
    void addAudioTrack(int track, const std::string& name);

    // ------------------------------------------------------------------
    // Superficie de comprobacion. Dos funciones y nada mas: abrir un
    // documento y decir que sale de sus efectos. Se compara el RESULTADO y no
    // los internos, que es lo que permite que la reforma del modelo lo cambie
    // todo por dentro y siga demostrando que no cambio nada por fuera.
    // ------------------------------------------------------------------
    bool openDocumentFile(const std::filesystem::path& path);
    // La huella en instantes fijos, en TEXTO. Texto y no numeros: dos maquinas
    // lo imprimen igual y el diff dice el numero en vez de un epsilon.
    std::string fxReferenceDigest(VisualizerHost& host);
    // Lo que el importador de todo no supo colocar, por su nombre.
    void reportImportRejected(const std::string& names);
    // Las reglas del gesto de tiempo (1.2), comprobadas sin ventana ni
    // documento. No es una huella de numeros sino de REGLAS, que es lo que
    // hace falta aqui: lo que se rompio no fue un valor, fue que teclear y
    // arrastrar dejaron de significar lo mismo.
    //
    // Prepara un documento sintetico en este editor, asi que se llama sobre
    // uno recien construido y para nada mas.
    int timeEditSelfCheck(std::string* report);
    // Las reglas de 1.3 -el paso de deshacer-, por lo mismo y sin ventana.
    int undoSelfCheck(std::string* report);
    // Las de 1.5 -los carriles de disparo-, con la misma garantia delante: un
    // efecto sin carril tiene que sonar exactamente como antes.
    int triggerSelfCheck(std::string* report);
    // Las reglas del tempo a mano: sin nada, 100 BPM como siempre; puesto,
    // manda sobre la cancion, desplaza la rejilla y sobrevive al guardado.
    int tempoSelfCheck(std::string* report);
    // Las de los vinculos a patterns: suman en el golpe, se van con la caida,
    // el inspector no los ve, y sobreviven al guardado.
    int linkSelfCheck(std::string* report);
    // Las de las hojas sueltas: se describen del disco, entran como personaje
    // con sus animaciones, sobreviven al guardado y se quitan.
    int sheetSelfCheck(std::string* report);
    // Las del 2.5D: sin nada es la identidad exacta, la profundidad encoge,
    // la camara da paralaje, y todo sobrevive al guardado.
    int camera3dSelfCheck(std::string* report);
    // Las de 1.4, y la que sostiene el modo avanzado entero: un carril no
    // puede cambiar lo que se evalua.
    int automationSelfCheck(std::string* report);
    // Las reglas del sincronizador de video, sin VLC: se alimenta la funcion
    // pura con lo que un reproductor real haria y se mira que ordena.
    int videoSelfCheck(std::string* report);
    // Las reglas de mover en grupo: el mismo delta para todos, nadie dos
    // veces, nadie por debajo de cero, y borrar borra a todos.
    int groupSelfCheck(std::string* report);
    int workspaceCaptureSelfCheck(const std::filesystem::path& outputDirectory);
    int editingPhaseSelfCheck(std::string* report);
    int groupEditingSelfCheck(std::string* report);
    int particleEditingSelfCheck(std::string* report);
    int motionEditingSelfCheck(std::string* report);
    int hoverPreviewSelfCheck(std::string* report);
    int effectAnimationSelfCheck(std::string* report);
    int compoundSelfCheck(std::string* report);
    int modernizationSelfCheck(std::string*);
    int preciseEditingSelfCheck(std::string*);
    int preciseEditingRenderCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    int modernizationRenderCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    int compoundEditingSelfCheck(std::string* report);
    int spectrumRoutingSelfCheck(std::string* report);
    int maskSelfCheck(std::string* report);
    int controlSelfCheck(std::string* report);
    int clipMotionSelfCheck(std::string* report);
    int clipMotionRenderCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    int creative50RenderCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    int rejectedAdvancedCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    int controlRenderCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    int maskRenderCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    int compoundRenderCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    int compoundCacheCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    int effectAnimationRenderCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    int effectPhaseGalleryCheck(VisualizerHost&,GlRenderer&,const std::filesystem::path&);
    // Las reglas de las claves: un rombo son todas las propiedades del
    // instante, Ctrl suma y quita, borrar borra solo lo elegido, quitar la
    // animacion congela el valor, y la curva llega a todas las seleccionadas.
    int keySelfCheck(std::string* report);

private:
    friend class VisualizerStandaloneBridge;
    std::string serializeExportOptions() const;
    void restoreExportOptions(const std::string& text);
    std::vector<std::string> relativeImportedAudioPaths() const;
    void restoreDocumentAudio(const std::string& text);
    bool publishDocumentFile(const std::filesystem::path& temporary);
    // `Audio` va AL FINAL a proposito: el tipo se serializa como entero y
    // anadirlo en medio reinterpretaria las capas de los proyectos guardados.
    enum class LayerType {
        Image, Video, Text, Gameplay, Spectrum, Character, NoteField, Stage,
        Audio, Oscilloscope,
        // Se agregan al final: el entero se serializa.
        Gradient, Group,
        // No es un tipo, es el TOPE. Existe para que el recorte al cargar deje
        // de escribirse a mano: estaba puesto a `9` y anadir este tipo lo
        // habria cargado como osciloscopio, sin error y sin aviso. Es el mismo
        // fallo que dejo mudos dos efectos hasta que `fxLastType()` existio.
        Count
    };

    // Filmora -y cualquier editor serio- pone un rombo AL LADO DE CADA VALOR:
    // una clave pertenece a UNA propiedad, no al conjunto. Un keyframe que
    // fotografia todo a la vez tiene tres consecuencias que se notan enseguida:
    // no puedes animar la opacidad sin congelar tambien la posicion, una clave
    // nueva captura lo que valiera todo lo demas en ese instante, y el boton de
    // «poner keyframe» no puede dejar de ser ambiguo porque no sabe de que
    // hablas. Por eso cada propiedad lleva su propia pista.
    enum class LayerProperty {
        X, Y, ScaleX, ScaleY, Rotation, Opacity, FontSize,
        ColorR, ColorG, ColorB, ColorA, Volume,
        TextBend,TextWave,TextWaveCycles,TextSkewX,TextSkewY,TextPerspectiveX,TextPerspectiveY,TextDepth,
        // La tarjeta en el espacio: inclinacion propia y profundidad. Se
        // anaden al final porque las pistas se guardan por indice.
        TiltX, TiltY, Depth,
        MaskCenterX, MaskCenterY, MaskWidth, MaskHeight, MaskRotation, MaskAmount, MaskFeather,
        Count
    };
    static const char* propertyLabel(LayerProperty property);

    struct PropertyKey {
        float atMs  = 0.0f;
        float value = 0.0f;
        int   easing = 0;   // presets + curva Bezier personalizada
        // x1,y1,x2,y2 del tramo que SALE de esta clave hacia la siguiente.
        // Las X se mantienen en 0..1; Y puede rebasar para anticipacion/overshoot.
        std::array<float, 4> curve{{0.25f, 0.10f, 0.25f, 1.00f}};
    };

    struct PropertyTrack {
        std::vector<PropertyKey> keys;
    };

    struct Keyframe {
        float atMs = 0.0f;
        float x = 640.0f;
        float y = 360.0f;
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float rotation = 0.0f;
        float opacity = 1.0f;
        float fontSize = 64.0f;
        std::array<float, 4> color{{1.0f, 1.0f, 1.0f, 1.0f}};
        // La tarjeta en el espacio. Cero = plana en el lienzo, como siempre.
        float tiltX = 0.0f, tiltY = 0.0f, depth = 0.0f;
        int easing = 0;  // linear, smooth, ease-in, ease-out
    };

    // Para un visualizador de musica el aditivo ES la estetica: destellos,
    // halos, capas de luz. Sin modos de mezcla todo se dibuja plano y se nota
    // aunque no sepas por que. Es de los pocos sitios donde esto se quedaba por
    // debajo de lo que se espera del genero, no del editor.
    enum class BlendMode { Normal, Add, Screen, Multiply };

    // Formas del espectro. Barras planas de un solo color es lo que hace que
    // un visualizador parezca una barra de progreso: la forma es la mitad de
    // la identidad de estas cosas.
    // Los seis primeros valores pertenecen al formato publicado. Las variantes
    // nuevas se agregan al final para no reinterpretar proyectos existentes.
    enum class SpectrumStyle {
        Bars, Segments, Line, Area, Dots, Radial,
        OrbitPulseRing, NeonArc, MirrorRibbon, DoubleWave
    };

    // Herramientas. Un editor de video tiene MODOS: el raton hace una cosa u
    // otra segun la herramienta activa, y eso es lo que permite que un solo
    // clic sobre un clip signifique «seleccionar» o «cortar aqui» sin inventar
    // combinaciones de teclas que nadie recuerda.
    enum class Tool { Select, Cut, Hand, Zoom, Slip, Roll };

    // La rejilla del timeline es una decision editorial, no una consecuencia
    // obligatoria del chart. Puede seguir frames/segundos aunque no haya una
    // cancion, o subdividir el tempo de la fuente FNF elegida por el documento.
    enum class TimelineGrid { Frames, Seconds, Beat, HalfBeat, QuarterBeat, Step };

    // Los tipos nuevos siempre se agregan al final: el entero se serializa y
    // cambiar el orden reinterpretaria proyectos existentes.
    enum class EffectType {
        Shake, Pulse, Blur, Spin, Flicker, Glow,
        // Se agregan al final para no reinterpretar proyectos publicados.
        CameraZoom, BeatFlash, Ripple, BeatParticles,
        Grain, ColorFilter, Vignette, ChromaticAberration, CrtScanlines,
        // Se agregan al final: el entero se serializa.
        Glitch, Pixelate,
        Mirror, Feedback,
        Bloom, RadialBlur, DirectionalBlur, Shockwave, Liquid,
        Kaleidoscope, Posterize, Duotone, Halftone, Exposure, Emboss, Swirl,
        Perspective,
        // La camara del 2.5D: orbita, dolly y paneo sobre las tarjetas. No
        // es un filtro de imagen: se evalua al componer, antes de todo.
        Camera3D, Vibrance, ChromaKey, LensDistortion,
        ColorBalance, Negative, Solarize, EdgeOutline, Crosshatch, TiltShift, HexMosaic, ColourWash, BlackBars, TubeTV,
        DropShadow, HSV, Smudge, Starburst
    };
    enum class EffectAudioBand { Off, Full, Bass, Mid, Treble };
    enum class EffectWaveform { Sine, BeatKick, Triangle, Square };
    // Cuantos parametros PROPIOS puede declarar un efecto. Seis y no dos: un
    // carril de automatizacion del modo avanzado nombra un parametro, y con
    // dos huecos fijos no hay carriles que dar a un efecto que necesite mas.
    // Hay tope para que las pistas de claves sigan siendo arrays fijos.
    static constexpr int kMaxEffectParams = 12;

    // El VALOR de cada entrada se guarda en el documento, asi que no se puede
    // reordenar ni reinterpretar. Por eso 2 y 3 siguen llamandose ParameterA y
    // ParameterB: son los mismos numeros de siempre, y ahora ademas son los
    // dos primeros de una serie.
    enum class EffectProperty {
        Amount = 0,
        Speed = 1,
        ParameterA = 2,
        ParameterB = 3,
        Param0 = 2,   // el mismo 2: nombre nuevo para el primero de la serie
        // Append-only IDs; original properties 0..13 retain their meaning.
        ColorR = 14, ColorG, ColorB, ColorA,
        Attack, Decay, AudioWeight, AudioGain, AudioThreshold,
        ParticleLife, ParticleRadius, ParticleDamping,
        ParticleSpeedVariation, ParticleLifeVariation, ParticleSizeVariation,
        ParticleEndSize, ParticleStretch, ParticleSpin, ParticleWind,
        ParticleEndR, ParticleEndG, ParticleEndB, ParticleEndA,
        ParticleDelay, ParticleDuration,
        ParticleTurbulence, ParticleTurbulenceHz,
        Count,
    };

    // El parametro numero `index` como propiedad animable.
    static EffectProperty paramProperty(int index) {
        return static_cast<EffectProperty>(
            2 + std::clamp(index, 0, kMaxEffectParams - 1));
    }
    // Y al reves: -1 si la propiedad no es un parametro propio.
    static int paramIndexOf(EffectProperty property) {
        const int raw = static_cast<int>(property) - 2;
        return (raw >= 0 && raw < kMaxEffectParams) ? raw : -1;
    }
    // UNA PROPIEDAD QUE ESCUCHA UN PATTERN. Cada golpe del pattern suma
    // `amount` -por la velocity del golpe- con su ataque y su caida, encima
    // de lo que la propiedad ya valga por sus claves. Vale para cualquier
    // propiedad de una capa y cualquier parametro de un efecto: es la capa
    // generica pattern -> disparo -> parametro, no algo de cada efecto.
    struct PatternLink {
        int   property = 0;      // LayerProperty o EffectProperty, como entero
        int   patternId = -1;
        int   lane = -1;         // -1 = todas las filas
        float amount = 0.0f;
        float attackMs = 16.0f;
        float decayMs = 240.0f;
    };

    struct EffectKeyframe {
        EffectProperty property = EffectProperty::Amount;
        float atMs = 0.0f;
        // Conserva el nombre `amount` para abrir documentos anteriores; en
        // claves nuevas es el valor de la propiedad indicada arriba.
        float amount = 0.0f;
        int easing = 0;
        std::array<float, 4> curve{{0.25f, 0.10f, 0.25f, 1.00f}};
    };
    struct Effect {
        viz::LayerMask regionMask;
        viz::ContentClock contentClock;
        std::vector<viz::ParameterAudio> parameterAudio;
        bool bloomMultipass=true;
        bool blurNormalized=true;
        bool animateColor=false;
        bool particleEngine=false,particleContinuous=true;
        float particleLife=1.5f,particleDamping=.6f,particleRadius=12.f;
        int particleSeed=1;
        viz::ParticleDesign particleDesign;
        bool refined=false;
        int id = 0;
        EffectType type = EffectType::Shake;
        std::string name;
        bool enabled = true;
        float startMs = 0.0f;
        float endMs = 10000.0f;
        float amount = 12.0f;
        float speed = 8.0f;
        // Dos parametros auxiliares tipados por el descriptor del efecto. En
        // pantalla nunca se llaman A/B: Grain los presenta como tamano;
        // Color Filter como brillo/contraste; CRT como separacion de lineas.
        // Los parametros propios, por indice. Antes eran dos campos con
        // nombre y por eso ningun efecto podia declarar un tercero. Los dos
        // primeros se siguen guardando ademas con su nombre viejo, asi que un
        // documento escrito hoy lo abre una version anterior.
        std::array<float, kMaxEffectParams> params{};
        std::array<float, 4> color{{1.0f, 1.0f, 1.0f, 1.0f}};
        bool beatSync = false;
        float beatsPerCycle = 1.0f;
        float phaseBeats = 0.0f;
        EffectWaveform waveform = EffectWaveform::Sine;
        EffectAudioBand audioBand = EffectAudioBand::Off;
        float audioThreshold = 0.12f;
        float audioGain = 1.0f;
        // Envolvente del impulso, EN MILISEGUNDOS. La forma salia antes de la
        // fase del compas, asi que la misma configuracion daba un golpe blando
        // a 90 BPM y seco a 180: la caida se estiraba con el tempo. Un golpe
        // dura lo que dura, y eso es del efecto, no de la cancion.
        float attackMs = 16.0f;
        float decayMs = 240.0f;
        // A que carril de disparos esta atado, o -1. Cuando lo esta, manda el
        // carril: `beatSync` y la velocidad dejan de decidir CUANDO, aunque
        // todo lo demas -ataque, caida, puerta de audio- siga igual.
        int triggerLaneId = -1;
        // Separate identity space from legacy lanes; absent references stay silent.
        int patternId = -1;
        int patternLane = -1; // -1 listens to all rows of the selected pattern.
        // Parametros que escuchan un pattern, ademas de la intensidad.
        std::vector<PatternLink> patternLinks;
        // Cuanto manda el audio sobre la ALTURA del golpe. 0 = todos los golpes
        // miden igual; 1 = lo decide la banda entera. Lo que no hace es
        // decidir SI hay golpe: eso lo hace el compas. Multiplicar las dos
        // cosas -que es lo que se hacia- borraba el impulso en cuanto un compas
        // venia flojo.
        float audioWeight = 0.55f;
        std::vector<EffectKeyframe> keys;
    };

    // ------------------------------------------------------------------
    // Un efecto DESCRITO, en vez de repartido en diez `switch`.
    //
    // POR QUE. `EffectType` se usaba 153 veces en este archivo, 105 de ellas
    // como `case`, en 10 `switch` distintos. Anadir un efecto era tocar diez
    // sitios y acordarse de los diez; el que se olvidaba no daba error de
    // compilacion, daba un efecto sin nombre, sin color o sin rango. Aqui cada
    // efecto es UNA entrada y esos switches pasan a leer un campo.
    //
    // LO QUE NO ENTRA AQUI es el comportamiento. Mover el encuadre, alimentar
    // el shader de pantalla completa y dibujar geometria encima son tres cosas
    // distintas, y `kind` dice cual de las tres es cada efecto: eso es
    // exactamente lo que hay que saber para anadir uno nuevo.
    // ------------------------------------------------------------------
    enum class FxKind {
        Transform,  // mueve, escala o rota el encuadre
        Post,       // alimenta el shader de pantalla completa
        Draw,       // dibuja algo sobre el fotograma
    };

    struct FxParamSpec {
        EffectProperty property = EffectProperty::ParameterA;
        // En ingles: la traduccion ocurre al dibujar, no al declarar, porque el
        // idioma se cambia sin reiniciar.
        const char* label = nullptr;
        float       step = 0.01f;
        float       min = 0.0f;
        float       max = 1.0f;
        const char* format = "%.2f";
    };

    struct FxDescriptor {
        EffectType   type = EffectType::Shake;
        // Identidad estable y legible. Hoy el documento guarda el entero del
        // enum; este id es lo que se guardara cuando los efectos sean datos, y
        // esta desde ya para no tener que inventarlo entonces.
        const char*  id = "shake";
        const char*  name = "Shake";
        FxKind       kind = FxKind::Transform;
        // Donde lo busca el USUARIO, que no es lo mismo que `kind` -eso dice
        // donde se enchufa-. Vivia en una segunda tabla dentro de la pestana
        // de la biblioteca, asi que la lista de efectos y sus categorias
        // podian discrepar sin que nada fallara.
        const char*  category = "Motion";
        const char*  detail = nullptr;   // una linea de que hace
        // Necesita el fotograma ya compuesto, asi que solo puede vivir en
        // MASTER. Se deduce de que sea Post o Draw, pero se declara para que
        // un efecto futuro pueda ser Post y aun asi vivir en una capa.
        bool         masterOnly = false;
        unsigned int laneColor = 0u;   // IM_COL32 con alfa 255
        FxParamSpec  amount;           // todos tienen intensidad
        // Los propios que declara: `label` nulo = ese hueco no existe.
        FxParamSpec  extra[kMaxEffectParams];
        const char*  colorLabel = nullptr;   // nulo = no usa color
        // Cuanto vale su intensidad en la sugerencia musical, antes de
        // multiplicar por el caracter. 0 = la sugerencia no lo toca.
        float        suggestBase = 0.0f;
        // Su velocidad es libre cuando no esta atado al compas.
        bool         freeSpeed = false;
        // La sugerencia musical lo ata a la banda entera en vez de a graves.
        // Sin esto, un efecto nuevo se quedaba en graves sin que nadie lo
        // hubiera decidido: era una condicion suelta, no un dato del efecto.
        bool         suggestFullBand = false;
        Effect       defaults;         // el prototipo con el que nace
    };

    // El catalogo entero, en orden de `EffectType`. Es la unica lista: si algo
    // necesita recorrer los efectos, los recorre de aqui.
    static const std::vector<FxDescriptor>& fxCatalog();
    // El descriptor de un tipo. Nunca falla: un valor fuera de rango devuelve
    // el primero, que es lo mismo que hacian los `default:` que sustituye.
    static const FxDescriptor& fxOf(EffectType type);
    // Las categorias EN ORDEN. El orden es editorial -de lo que mueve la
    // camara a lo que acaba la imagen- y por eso se declara, en vez de salir
    // del orden en que se escribieron los efectos.
    static const std::vector<const char*>& fxCategories();
    // El ultimo tipo valido, para recortar lo que llegue de un documento.
    static int fxLastType();
    // El nombre de un tipo por su entero serializado. Miembro y no funcion
    // suelta porque `EffectType` es privado: el modelo de efectos no sale de
    // esta clase.
    static const char* effectTypeName(int type);

    struct AnimationCue {
        float atMs = 0.0f;
        std::string animation;
    };

    struct TimelineMarker {
        int id = 0;
        float atMs = 0.0f;
        std::string name;
        std::array<float, 4> color{{1.0f, 0.72f, 0.22f, 1.0f}};
    };

    struct Layer {
        int id = 0;
        int parentGroupId = -1;
        bool audioGroup = false;
        // Editable nested composition; uses group rendering, not a baked movie.
        bool compound = false;
        viz::LayerMask mask;
        viz::VideoTime videoTime;
        viz::ClipMotion clipMotion;
        viz::ClipTransition transition;
        std::vector<viz::ParameterAudio> parameterAudio;
        bool maskOnly=false;
        // Cutting a compound gates its window, not the original fade envelope.
        bool compoundFixedEnvelope = false;
        viz::ContentClock videoFadeClock,audioFadeClock;
        float compoundEnvelopeStartMs=0, compoundEnvelopeEndMs=0;
        LayerType type = LayerType::Image;
        std::string name;
        std::string source;
        std::string text;
        std::string fontSource;
        // Tipografia, al estilo de un editor de imagen. Casi todo esto lo
        // sabia hacer `TextRaster` desde siempre; estaba cableado a fuego en
        // `syncTextLayers`, asi que todo rotulo salia igual: contorno oscuro
        // de grosor fijo, alineado a la izquierda y sin espaciado.
        //
        // Los valores por defecto son EXACTAMENTE los que estaban cableados,
        // asi que un documento de antes se ve igual.
        float textLetterSpacing = 0.0f;
        int   textAlign = 0;            // 0 izquierda, 1 centro, 2 derecha
        // 0 = el rotulo mide lo que mide. Con ancho, el texto se parte por
        // palabras, que es lo que hace falta para un parrafo.
        float textFieldWidth = 0.0f;
        bool  textWordWrap = true;
        int   textBorderStyle = 2;      // 0 nada, 1 sombra, 2 contorno
        // 0 = automatico (cuerpo / 28), que es lo que habia.
        float textBorderSize = 0.0f;
        float textBorderQuality = 1.0f;
        std::array<float, 4> textBorderColor{{0.031f, 0.039f, 0.059f, 1.0f}};
        // Estilo, al modo de un editor de imagen. Lo que cambia el bitmap va
        // a la firma y se rasteriza; lo que es de dibujo -degradado, caja-
        // se aplica al pintar y por eso puede llevar el color animado.
        float textLineHeight = 1.0f;      // multiplica la altura de linea
        float textBold = 0.0f;            // negrita falsa, px
        float textItalic = 0.0f;          // cursiva falsa, 0..0.5
        int   textCase = 0;               // 0 tal cual, 1 MAYUSCULAS, 2 minusculas, 3 Titulo
        bool  textShadow = false;
        float textShadowX = 4.0f;
        float textShadowY = 4.0f;
        float textShadowBlur = 3.0f;
        std::array<float, 4> textShadowColor{{0.0f, 0.0f, 0.0f, 0.6f}};
        // Degradado vertical: el color de la capa arriba y este abajo.
        bool  textGradientSet = false;
        std::array<float, 4> textGradientColor{{1.0f, 0.55f, 0.2f, 1.0f}};
        // Caja de fondo detras del rotulo, con margen.
        bool  textBoxSet = false;
        bool textShapeEnabled=false;
        std::array<float,8> textShape{{0,0,1,0,0,0,0,0}};
        float textDepthAngle=45;
        std::array<float,4> textDepthColor{{.12f,.14f,.2f,1}};
        std::array<float, 4> textBoxColor{{0.0f, 0.0f, 0.0f, 0.55f}};
        float textBoxPadding = 10.0f;
        int channel = 0;
        bool visible = true;
        bool locked = false;
        bool autoFit = false;
        float startMs = 0.0f;
        float endMs = 10000.0f;
        // Entrada y salida del clip, EN MILISEGUNDOS Y DESDE SUS BORDES. No
        // desde el documento: mover el clip se lleva su transicion con el,
        // igual que se lleva sus claves. Cero = entra y sale a saco, que es
        // como entraba todo hasta ahora.
        float fadeInMs = 0.0f;
        int fadeInCurve=0,fadeOutCurve=0;
        float fadeOutMs = 0.0f;
        // Lo que suena, aparte de lo que se ve. El fundido del sonido es SUYO
        // y no el de la imagen: un video puede cortar la imagen a saco y
        // dejar que el sonido se vaya, o al reves.
        bool  audioMuted = false;
        float audioPan = 0.0f;           // -1 izquierda .. +1 derecha
        float audioFadeInMs = 0.0f;
        int audioFadeInCurve=0,audioFadeOutCurve=0;
        float audioFadeOutMs = 0.0f;
        // Propiedades que escuchan un pattern (modo avanzado).
        std::vector<PatternLink> patternLinks;
        // Color del clip en el timeline, a mano. Sin poner, el del canal.
        bool  clipColorSet = false;
        std::array<float, 4> clipColor{{0.42f, 0.62f, 0.86f, 1.0f}};
        // Volteo de la capa. Va aqui y NO como escala negativa: con escala
        // negativa los tiradores de la seleccion cambian de lado, estirar por
        // una esquina invierte el gesto y la caja de seleccion sale del reves.
        // Volteando las UV al dibujar, la geometria sigue siendo la misma y
        // solo cambia lo que se lee de la textura.
        bool flipX = false;
        bool flipY = false;
        // La hoja compuesta de un personaje de Animate. `animateSignature` es
        // personaje + animacion: mientras no cambie, la hoja vale y no se
        // vuelve a componer -que es lo caro-.
        std::string animateSignature;
        std::string animateTexture;
        int animateColumns = 0, animateFrameCount = 0;
        int animateFrameW = 0, animateFrameH = 0;
        int animateSheetW = 0, animateSheetH = 0;
        // Fondo generado. `color` es el primer tinte; estos, el resto.
        std::array<float, 4> gradientColor{{0.05f, 0.06f, 0.11f, 1.0f}};
        float gradientAngle = 90.0f;    // grados; 90 = de arriba abajo
        float gradientDriftHz = 0.0f;   // 0 = quieto
        float gradientFog = 0.0f;       // 0 = sin niebla
        float x = 640.0f;
        float y = 360.0f;
        int canvasAnchor = 0;
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        // Un editor de video conserva la proporcion hasta que el usuario la
        // desbloquea. Tambien enlaza las pistas de keyframes de ambas escalas.
        bool scaleLinked = true;
        float rotation = 0.0f;
        // La tarjeta en el espacio: inclinacion alrededor de su centro (grados)
        // y profundidad (px; positivo aleja). Cero es el plano del lienzo.
        float tiltX = 0.0f, tiltY = 0.0f, depth = 0.0f;
        float opacity = 1.0f;
        float fontSize = 64.0f;
        std::array<float, 4> color{{1.0f, 1.0f, 1.0f, 1.0f}};
        float uv0x = 0.0f;
        float uv0y = 0.0f;
        float uv1x = 1.0f;
        float uv1y = 1.0f;
        float naturalWidth = 0.0f;
        float naturalHeight = 0.0f;
        int spectrumBandCount = 48;
        float spectrumSensitivity = 1.65f;
        float spectrumSmoothing = 0.82f;
        bool spectrumTimelineResponse=true;
        // Persistent layer identities, never transient audio-bank indices.
        int spectrumSourceMode=0; // 0 master, 1 one file, 2 two files
        std::array<int,2> spectrumSourceIds{{-1,-1}};
        std::array<float,2> spectrumSourceGains{{1,1}};
        float spectrumNoiseFloor=0,spectrumLowBand=0,spectrumHighBand=1;
        bool spectrumMirror = false;
    SpectrumStyle spectrumStyle = SpectrumStyle::Bars;
    // Inclinacion en dB por octava. El ruido rosa -la referencia de cualquier
    // analizador musical- deberia verse PLANO y salia en rampa: medido sobre
    // ruido rosa sintetico, sin inclinacion 25 de 48 bandas se quedan por
    // debajo del 5% y con +3 dB/octava quedan 2. La cola muerta de la derecha
    // no era la musica, era la falta de esto.
    float spectrumTilt = 3.0f;
    // Cresta que cae despacio. Es lo que deja ver el golpe DESPUES del golpe;
    // sin ella una barra que sube y baja en dos cuadros no se llega a leer.
    bool  spectrumPeakHold = true;
    float spectrumPeakFall = 0.55f;   // fraccion de altura por segundo
    // Segundo color para las puntas. Una sola tinta plana no distingue una
    // banda al 20% de otra al 90%.
    std::array<float, 4> spectrumPeakColor{{1.0f, 0.42f, 0.62f, 1.0f}};
    bool  spectrumGradient = true;
    float spectrumRadius = 0.34f;     // radial: radio interior, 0..1
    float spectrumBarWidth = 0.68f;   // proporcion de cada slot que se llena
    float spectrumLineWidth = 3.0f;
    float spectrumMinimum = 0.03f;    // longitud aun con silencio
    float spectrumAngleDeg = -90.0f;
    bool  spectrumAutoRotate = false;
    float spectrumRotateSpeed = 12.0f; // grados por segundo, puede ser negativo
    float spectrumArcDegrees = 280.0f;
    float spectrumGlow = 0.0f;
    bool  spectrumReverse = false;
    // El usuario ya ajusto esta capa a mano. Mientras sea falso, un preset
    // puede escribir sus numeros: la capa esta como nacio y no hay nada que
    // perder. En cuanto es cierto, un preset solo cambia el dibujo.
    bool  spectrumTuned = false;
        // Osciloscopio: una ventana corta del PCM y varias huellas anteriores.
        // Las huellas se vuelven a muestrear por tiempo, no dependen del FPS;
        // preview y exportacion producen por tanto el mismo trazo.
        float oscilloscopeSpanMs = 42.0f;
        float oscilloscopeGain = 0.82f;
        float oscilloscopePersistence = 0.64f;
        float oscilloscopeLineWidth = 2.0f;
        bool  oscilloscopeGrid = true;
        std::string modAssetId;
        std::string animation = "idle";
        bool noteLinked = false;
        int boundStrumLine = -1;
        int boundCharacter = -1;
        float noteHoldMs = 180.0f;
        float noteLookAheadMs = 1600.0f;
        // 0 = la del chart, que es lo que hace el juego. Un valor propio sirve
        // para ralentizar la lluvia en un plano sin tocar la cancion: el
        // visualizador no es el juego y a veces quieres verlas caer.
        float noteScrollSpeed = 0.0f;
        bool noteDownscroll = false;
        std::vector<AnimationCue> animationCues;
    // Idle al ritmo. Por defecto SI, porque es lo que hace el motor: un
    // personaje parado baila cada `danceEvery` beats, no a los fps del atlas.
    bool  danceOnBeat = true;
    int   danceEvery = 2;
    bool characterTimingV2=true,characterFitIdle=false;
    float characterBpm=0,characterAnimationRate=1;
    // Balanceo propio del visualizador, no del motor: una escala minima al
    // ritmo. Un personaje quieto en un video parece congelado aunque su idle
    // este corriendo, porque el idle de FNF apenas mueve unos pixeles y en un
    // plano fijo eso no se lee. Va aparte y se apaga.
    float danceBounce = 0.0f;
    // Cuanto se sostiene una animacion que no cicla antes de volver al idle.
    // En FNF un `sing` no dura lo que dura su atlas: se mantiene mientras el
    // personaje esta cantando y luego suelta.
    float holdMs = 260.0f;
        float volume = 1.0f;   // capas con audio; automatizable como el resto
    int   audioTrack = -1; // capas de audio: indice de pista en la cancion
    // PISTA del timeline. Cortar un clip produce dos capas -son dos clips con
    // vida propia- pero las dos siguen siendo la MISMA pista: comparten fila,
    // como en cualquier editor de video. Antes la mitad de abajo aparecia en
    // una fila nueva encima, que es justo lo que no se pide al cortar.
    // -1 = fila propia. Solo comparten fila las capas seguidas con la misma.
    int   track = -1;
    // QUE instante de la pista suena en `startMs`. Un clip nace sonando lo que
    // hay debajo -fuente = posicion- y solo se separa al partirlo y mover un
    // trozo: entonces el trozo se lleva SU audio, en vez de sonar el que vivia
    // en el sitio nuevo, que es lo que pasaba cuando un clip de audio no era
    // mas que una ventana de ganancia sobre la cancion.
    float audioSourceMs = 0.0f;
    BlendMode blend = BlendMode::Normal;
    // Los efectos de una capa se pliegan bajo ella. Colapsados se ven como una
    // banda fina -para saber que estan-, y desplegados cada uno tiene su propia
    // linea donde se mueve y se recorta con el raton.
    bool timelineExpanded = false;
    bool groupCollapsed = false;
        // Una pista por propiedad. Vacia = la propiedad usa su valor estatico,
        // que es lo que permite animar solo lo que se quiere animar.
        std::array<PropertyTrack, static_cast<std::size_t>(LayerProperty::Count)>
            tracks;
        // Claves antiguas en formato foto. Se conservan solo para migrar un
        // proyecto guardado con el modelo anterior; al cargarlas se reparten
        // entre las pistas y esta lista queda vacia.
        std::vector<Keyframe> keys;
        std::vector<Effect> effects;

        // Estado efimero del decoder; nunca se serializa.
        std::string videoTexture;
        unsigned long long videoFrameSerial = 0;
        bool videoFrameReady = false;
        // Lo que la capa recuerda de SU reproductor. Se contrasta cada cuadro
        // con lo observado; antes eran banderas sueltas que sobrevivian al
        // reproductor que describian, y un clip al que volvias despues de
        // dejarlo atras nunca recibia `play`.
        VideoSyncMemory videoSync;
        // Duracion real del medio, en cuanto VLC la dice. Con ella el clip se
        // recorta a lo que dura el video en vez de al final del documento.
        double videoDurationMs = 0.0;
        // El sonido del video, extraido a un WAV y metido en el banco como una
        // pista mas; `audioTrack` dice cual. Estado y ruta son de la sesion:
        // el WAV vive en cache y se vuelve a pedir al abrir el documento.
        VisualizerVideoAudio::State videoAudioState = VisualizerVideoAudio::State::Unavailable;
        std::string videoAudioWav;
        std::string videoAudioError;
        std::vector<float> spectrumSmoothed;
        std::vector<float> spectrumPeakLevel;
        double spectrumLastMs = -1.0;
        std::string textTexture;
        std::string textSignature;
        int textTextureWidth = 0;
        int textTextureHeight = 0;
    };

    // Cuanto deja pasar la transicion del clip en ese instante, de 0 a 1.
    // Multiplica a la opacidad; no la sustituye, porque animar la opacidad y
    // tener transicion son dos cosas distintas que se suman.
    static float clipFade(const Layer& layer, float atMs);
    // El fundido del sonido, con sus propios milisegundos.
    static float audioFade(const Layer& layer, float atMs);
    float audioTrackPanAt(int track, float atMs) const;

    struct Channel {
        std::string name;
        bool enabled = true;
        float opacity = 1.0f;
    };

    void syncContext(VisualizerHost& host);
    // Reconecta lo que el visualizador toma prestado de la cancion: audio,
    // rejilla, indice de assets y marcadores. Ninguna de esas cosas ES el
    // documento; son fuentes que se enchufan a el.
    void releaseLayerResources(GlRenderer* renderer);
    void bindSongSources(VisualizerHost& host);
    bool applyDocumentSongContext(VisualizerHost& host);
    double snapToSourceGrid(double ms) const;
    double timelineGridTime(double ms) const;
    // Que capturo el iman. Sin esto solo se ve que el clip salta; con esto se
    // puede decir a que se pego y por que, que es la diferencia entre una
    // ayuda y un clip que parece atascarse.
    enum class SnapTarget {
        None, Grid, ClipEdge, Marker, Event, Playhead, Keyframe,
        RangeIn, RangeOut, DocumentStart, DocumentEnd,
    };
    struct SnapHit {
        SnapTarget target = SnapTarget::None;
        double atMs = 0.0;
        // Cuantos objetivos MAS caian dentro del iman. Cuando hay varios cerca
        // el resultado es ambiguo, y ocultarlo convierte una ayuda en un
        // misterio.
        int others = 0;
    };
    double snapTimelineTime(double ms, int ignoreLayer,
                            double thresholdMs, int ignoreMarker = -1,
                            SnapHit* hit = nullptr) const;
    const char* snapTargetName(SnapTarget target) const;

    // UN SOLO CAMINO PARA EDITAR TIEMPO.
    //
    // Mover un clip, recortarlo por la izquierda y recortarlo por la derecha
    // son el mismo gesto sobre un rango: el mismo iman, los mismos limites y
    // el mismo minimo. Estaba escrito dos veces -capa y efecto- y una tercera
    // distinta en el rango que se teclea, y ahi las tres discrepaban: al
    // teclear una entrada mas alla del final, el final se iba detras; al
    // arrastrarla, la entrada se paraba. Mismo gesto, dos resultados.
    //
    // Un gesto nuevo -el clip de automatizacion del modo avanzado- se enchufa
    // aqui en vez de escribir un cuarto.
    enum class TimeEdit { None, Start, End, Body };
    struct TimeRange { float startMs = 0.0f; float endMs = 0.0f; };

    // Los limites y el minimo. `moved` dice QUE extremo acaba de tocar quien
    // edita, porque el otro no debe moverse: esa es justamente la regla que se
    // perdia al teclear.
    TimeRange clampTimeRange(TimeRange range, TimeEdit moved) const;
    // El gesto entero, con iman. NO toca el documento: devuelve el rango que
    // resulta, asi que quien llama puede compararlo con el de antes -que es lo
    // que necesita para mover el contenido- y un gesto no puede dejar un clip
    // a medias. `hit` recoge a que se pego, para poder dibujarlo.
    // `snap` lo decide QUIEN LLAMA. Leer `ImGui::GetIO().KeyAlt` aqui dentro
     // ataba el gesto al estado del raton, y con eso no se podia comprobar una
     // sola regla sin abrir una ventana.
    TimeRange resolveTimeEdit(TimeRange current, TimeEdit edit, double pointerMs,
                              float grabMs, int ignoreLayer,
                              double magnetThresholdMs, bool snap,
                              SnapHit* hit) const;
    double sourceBeatLengthMs(double ms) const;
    double sourceBeatAtMs(double ms) const;
    double sourceMsAtBeat(double beat) const;
    void tagSourceAssets();
    void resetHistory();
    // El documento se abre, se crea y se guarda por su cuenta. Antes nacia y
    // moria con la cancion cargada, y eso lo convertia en un accesorio del
    // Preview en vez de en un proyecto de video.
    void newDocument(VisualizerHost& host);
    bool openDocument(const std::filesystem::path& path);
    std::vector<std::filesystem::path> listDocuments() const;
    void resetProject(double durationMs, bool withGameplay);
    bool loadProject();
    bool saveProject();
    bool saveProjectAs(const std::filesystem::path& path);
    // El documento ya sabe serializarse -es como se guarda-, asi que una
    // instantanea de texto es exacta por construccion. Deshacer no mantiene
    // una segunda descripcion del estado que se pueda desincronizar con la
    // primera, que es como se rompen los historiales escritos a mano.
    std::string serializeDocumentText() const;
    bool applyDocumentText(const std::string& text);
    bool readDocumentUnchecked(const std::string&);
    void adoptDocument(VisualizerEditor&);
    static void freezeLayerTiming(Layer&);
    static void freezeEffectTiming(Effect&);
    static float effectContentStart(const Effect&);
    static float effectContentEnd(const Effect&);
    static int effectContentSeed(const Effect&);
    static float effectPhaseTime(const Effect&,float);
    static float visibleFadeDuration(const Layer&,bool audio,bool out);
    // La instantanea se toma cuando la accion TERMINA, no en cada cambio:
    // mientras el raton siga pulsado el gesto sigue vivo, y por eso arrastrar
    // una capa de un extremo a otro es un solo paso de deshacer.
    // --- guardado -----------------------------------------------------------
    //
    // Antes el documento se guardaba solo cada segundo y medio. Comodo, pero
    // con eso «descartar cambios» no significaba nada: ya estaban dentro, y no
    // habia ningun momento del que volver. Ahora el documento cambia CUANDO TU
    // lo guardas; lo que corre solo es una copia de recuperacion aparte.
    std::filesystem::path autosavePath() const;
    std::filesystem::path backupPath(int slot) const;
    bool writeAutosave();
    void discardAutosave();
    // Cada guardado empuja el contenido anterior una posicion en la pila de
    // copias. Guardar mal y darte cuenta al dia siguiente no puede costarte el
    // trabajo entero.
    bool rotateBackups(std::string& error);
    bool autosaveIsNewer() const;
    bool restoreFrom(const std::filesystem::path& path);
    // UN PASO DE DESHACER, EN DOS FORMAS.
    //
    // Antes todos eran una foto: el documento entero serializado. No era «una
    // foto por fotograma» -el disparo esta atado a soltar el raton, asi que un
    // arrastre entero da UNA-, pero si una foto del documento COMPLETO por
    // gesto, con 64 de ellas vivas.
    //
    // Con 1.2 un gesto de tiempo ya es un objeto -que barra, que extremo, de
    // donde a donde-, y eso cabe en unas decenas de bytes y se deshace exacto.
    //
    // Los comandos de tiempo tipados corresponden a efectos. Un recorte de
    // capa puede trasladar el sufijo de su pista mediante ripple; ese gesto
    // completo usa un diff reversible o una instantanea como respaldo.
    struct UndoStep {
        enum class Kind { Snapshot, TimeEdit, DocumentPatch };
        Kind kind = Kind::Snapshot;
        // Lo que enseña el menu. Un paso sin nombre obliga a deshacerlo para
        // saber que era, que es justo lo que no quieres cuando dudas.
        std::string label;
        std::string document;            // Kind::Snapshot
        std::string inversePatch,forwardPatch;
        size_t beforeHash=0,afterHash=0;
        TimeEdit edit = TimeEdit::None;  // Kind::TimeEdit
        int layerId = -1;                // -1 = la pila de MASTER
        int effectId = -1;
        TimeRange before, after;
        viz::ContentClock beforeClock,afterClock;
    };

    // EL CARRIL DE AUTOMATIZACION (1.4).
    //
    // Un carril NO es una entidad con datos propios: es un RANGO sobre las
    // claves de siempre. Dibuja la curva de UN parametro dentro de la barra
    // de su efecto, a escala del timeline.
    //
    // De ahi sale la garantia que sostiene el modo avanzado: la evaluacion
    // (`evaluateEffectProperty`) lee CLAVES y no sabe que existen los
    // carriles, asi que dibujar uno no puede cambiar lo que se ve al
    // reproducir. La huella de efectos lo demuestra: no se mueve.
    // UN CARRIL DE DISPAROS (1.5).
    //
    // Hoy un impulso es IMPLICITO: `beatSync` + compases por ciclo + forma +
    // puerta de audio dicen «late en cada compas, mas si suenan los graves».
    // Nunca dices DONDE. Un carril es justo eso: una lista de instantes.
    //
    // Y la diferencia con un editor musical al uso es que aqui NO HAY QUE
    // PROGRAMAR EL PATRON: la cancion ya lo trae. Las notas de una strumline y
    // los eventos del chart estan en `m_noteMarkers` y `m_eventMarkers` desde
    // que se resuelve la fuente.
    struct TriggerLane {
        int id = 0;
        std::string name;
        // Ordenados. Lo garantiza quien los mete, y de eso depende que buscar
        // el ultimo disparo sea una busqueda binaria y no un barrido.
        std::vector<float> atMs;
    };

    struct AutomationClip {
        int layerId = -1;      // -1 = un efecto de MASTER
        int effectId = -1;
        EffectProperty property = EffectProperty::Amount;
        // Silenciar apaga el DIBUJO, no las claves. Un carril silenciado que
        // cambiara el sonido seria un carril que edita a escondidas.
        bool muted = false;
    };

    // La ficha del parametro -etiqueta, minimo y maximo- para poder dibujar su
    // curva a escala. Nulo si ese efecto no declara ese parametro.
    static const FxParamSpec* fxSpecFor(EffectType type, EffectProperty property);
    // El carril de ese efecto y ese parametro, o nulo.
    AutomationClip* automationClipFor(int layerId, int effectId,
                                      EffectProperty property);
    // Lo crea si no estaba; devuelve si hubo que crearlo.
    bool toggleAutomationClip(int layerId, int effectId, EffectProperty property);
    // Los carriles de un efecto, en el orden en que se declararon.
    std::vector<const AutomationClip*> automationClipsOf(int layerId,
                                                         int effectId) const;

    int layerIndexById(int id) const;
    // Como se llama el gesto, para que el menu lo diga. Ver `UndoStep::label`.
    static const char* timeEditLabel(TimeEdit edit, bool effect);
    void pushUndoSnapshot(const std::string& label);
    // Aplica un paso de tiempo. `false` = el efecto ya no esta, y entonces el
    // paso no significa nada: se descarta en vez de tocar otro por su sitio.
    bool applyTimeEditStep(const UndoStep& step, bool forward);
    // El paso que dejaria el gesto de efecto en curso, si es que hay uno.
    bool pushPendingTimeEdit();
    void undo();
    void redo();
    void markDirty();
    void selectLayer(int index);
    void removeSelected();
    void moveSelected(int direction);
    void duplicateSelected();
    void copySelected();
    void cutSelected();
    void pasteCopiedAt(float atMs);
    std::vector<Effect>* selectedEffectStack();
    const std::vector<Effect>* selectedEffectStack() const;
    // Identidad, no posicion. Un indice deja de significar lo mismo en cuanto
    // se reordena, se borra o se pega algo delante, y entonces «el efecto que
    // estabas configurando» pasa a ser otro sin que nada falle. El id lo pone
    // `m_nextId`, que es unico en TODO el documento -capas, efectos y
    // marcadores comparten contador-, asi que un id no se confunde con otro
    // aunque el efecto se mueva de pila.
    static int effectIndexById(const std::vector<Effect>& stack, int id);
    const TriggerLane* triggerLaneById(int id) const;
    // El ultimo disparo en o antes de `atMs`, o -1 si aun no ha habido ninguno.
    static float lastTriggerAt(const TriggerLane& lane, float atMs);
    // Carriles sacados de la cancion. Devuelven el id, o -1 si no habia nada
    // que sacar -y entonces NO se crea un carril vacio, que seria un efecto
    // mudo sin explicacion-.
    int addTriggerLaneFromStrum(int strumLine);
    int addTriggerLaneFromEvents();
    void removeTriggerLane(int id);
    // El efecto seleccionado dentro de la pila que toca, o nulo si ya no esta:
    // borrarlo desde otro sitio deja de ser un acceso fuera de rango y pasa a
    // ser «no hay nada seleccionado», que es lo que de verdad ocurrio.
    Effect* selectedEffect();
    const Effect* selectedEffect() const;
    // Su posicion, para lo poco que necesita una posicion de verdad.
    int selectedEffectIndex() const;
    // El id del efecto `fx` de esa capa (-1 = Master), o -1 si no esta.
    int effectIdAt(int layer, int fx) const;
    void copySelectedEffect();
    void pasteEffectAt(float atMs);
    void duplicateSelectedEffect();
    void deleteSelectedEffect();
    std::vector<int> editorialLane(int id)const;
    bool applyClipWindow(int id,float start,float end,bool history=true);
    bool deleteEditorialClip(int id);
    bool deleteEditorialSelection();
    bool slipMediaClip(int id,float advanceMs,bool history=true);
    bool rollMediaCut(int left,int right,float cutMs,bool history=true);
    int rollNeighbor(int id,bool previous)const;
    bool validateMediaWindow(const Layer& next,const Layer* previous=nullptr)const;
    bool commitEditorial(std::vector<Layer>& changes,const std::vector<int>& removed,const char* label,bool history);
    void updateEditorSourceBounds(VisualizerHost&);
    void requestSlipDialog(int);
    void requestRollDialog(int,bool previous=false);
    void drawPreciseEditDialog();
    struct EditorialGesture {
        int owner=-1,neighbor=-1;Tool tool=Tool::Select;TimeEdit edit=TimeEdit::None;
        float mouseX=0,applied=0,cutMs=0;bool dirty=false;
        std::string before;int selected=-1,scope=-1;std::vector<int> selection;
    } m_editorialGesture;
    bool m_editorialEscConsumed=false;
    void beginEditorialGesture(int,Tool,TimeEdit,float,int neighbor=-1);
    void finishEditorialGesture();
    std::unordered_map<int,double> m_editorSourceBounds;
    int m_preciseDialogOwner=-1,m_preciseDialogNeighbor=-1;
    bool m_preciseDialogOpen=false,m_preciseDialogRoll=false;
    float m_preciseDialogValue=0;
    std::string m_preciseDialogError;
    void addMarker(float atMs);
    // Parte un clip en dos por un instante. Reparte las claves y los efectos,
    // que es lo que separa un corte de verdad de duplicar y recortar a mano.
    bool splitLayerAt(int index, float atMs);
    // Hasta donde llega una capa NUEVA de ese tipo, empezando en `startMs`.
    //
    // Todas nacian tapando desde el cabezal hasta el final de la cancion.
    // Sueltas un texto y te come cuatro minutos, y lo primero que haces es
    // recortarlo. En un editor de video cada cosa nace con la duracion que
    // tiene sentido para ella: un rotulo dura unos segundos, y solo lo que de
    // verdad acompana a toda la cancion -el espectro, el gameplay, el
    // escenario- llega al final.
    float defaultLayerEndMs(LayerType type, float startMs) const;
    void setLayerStart(Layer& layer, float newStart);
    // Marca la capa como ajustada a mano y avisa del cambio. A partir de aqui
    // los numeros de un preset borrarian trabajo en vez de sugerir un punto de
    // partida, asi que dejan de escribirse solos.
    void spectrumTouched(Layer& layer);
    void measureSpectrum(VisualizerHost&,Layer&,float);
    void drawSpectrumSources(Layer&,VisualizerHost&);
    void drawMaskInspector(Layer&,float atMs);
    viz::LayerMask evaluatedMask(const Layer&,float atMs) const;
    bool usesMaskAnimation() const;
    double videoSourceTime(const Layer&,double) const;
    void drawVideoTimeInspector(Layer&,VisualizerHost&);
    void drawParameterAudio(std::vector<viz::ParameterAudio>&,Layer*,Effect*);
    float modulateParameter(const std::vector<viz::ParameterAudio>&,int,float,float) const;
    bool usesExtendedControls() const;
    VisualizerHost* m_parameterAudioHost=nullptr;
    mutable viz::SpectrumAnalysisCache m_parameterBandCache;
    int m_parameterAudioProperty=0;
    struct ParameterAudioScope {
        VisualizerEditor& editor;VisualizerHost* previous;
        ParameterAudioScope(VisualizerEditor&,VisualizerHost&);
        ~ParameterAudioScope();
    };
    struct CanvasHit;
    struct CanvasSelection;
    void drawClipMotionInspector(Layer&,VisualizerHost&);
    void drawClipMotionPreview(VisualizerHost&,const Layer&,int,const viz::MotionPhase*,int,bool);
    void appendClipMotion(VisualizerHost&,ImDrawList*,const Layer&,const ImVec2&,float,float,int,int,
        std::vector<CanvasHit>*,CanvasSelection*);
    const char* transitionError(const Layer&) const;
    float transitionEnd(const Layer&) const;
    bool createTransitionOverlap(int);
    bool canSplitTransition(int,float);
    void drawClipMotionTimeline(const Layer&,ImDrawList*,float,float,float,float,float);
    bool usesClipMotion() const;
    int m_phasePreviewOwner=-1,m_phasePreviewPart=-1;
    float m_phasePreviewProgress=0;
    viz::MotionPhase m_phasePreviewSample;
    int m_phasePreviewTransition=0;
    bool m_phasePreviewRendering=false;
    bool m_monitorRendering=false;
    int m_previewEffectMode=0;
    int m_previewQuality=0; // Session-only: fit, full, half, quarter. Never affects export.
    bool composeQualityPreview(VisualizerHost&,ImDrawList*,const ImVec2&,float,float,
        std::vector<CanvasHit>*,CanvasSelection*);
    float m_previewPrepareMs=0;
    viz::AdaptivePreview m_adaptivePreview;
    viz::PreviewTelemetry m_previewTelemetry;
    int m_previewWidth=0,m_previewHeight=0;
    bool m_previewWasPlaying=false;
    uint64_t m_previewGpuSample=0;
    int m_requestedTextureBudgetMiB=0;
    size_t m_previewPassCount=0;
    bool previewAllowsEffect(const Effect&) const;
    void drawPreviewTools(GlRenderer* renderer=nullptr);
    void drawVideoProxyInspector(Layer&);
    viz::HoverClock m_phaseHoverClock;
    int m_motionInspectorPart=0;
    const char* maskLinkError(int targetId,int sourceId) const;
    bool assignMaskSource(int targetId,int sourceId);
    void composeMaskedLayer(VisualizerHost&,ImDrawList*,int,const ImVec2&,float,float,
        std::vector<CanvasHit>*,CanvasSelection*,int,int);
    int m_renderOnlyLayer=-1,m_maskBypassId=-1,m_maskSourceId=-1;
    std::vector<float> spectrumSourcePcm(VisualizerHost&,const Layer&,double,double) const;
    std::vector<float> spectrumSourceBands(VisualizerHost&,const Layer&,double,size_t) const;
    std::vector<float> spectrumSourceWave(VisualizerHost&,const Layer&,double,double,size_t) const;
    void publishAudioClips(VisualizerHost& host);
    // Partir un EFECTO. Un efecto es un tramo con su propia duracion y sus
    // propias claves, asi que las tijeras tienen que poder partirlo igual que
    // parten un clip: sin esto, para que un shake dejara de sonar a la mitad
    // habia que mover su extremo y crear otro shake a mano con los mismos
    // ajustes. `layerIndex` negativo es la fila MASTER FX.
    bool splitEffectAt(int layerIndex, int effectIndex, float atMs);
    // Las tijeras del cabezal: parte TODO lo que cruza esa linea. Si hay algo
    // seleccionado -uno o varios, con el cuadro- parte solo eso. Devuelve
    // cuantas cosas partio para poder decirlo en la barra de estado.
    int  cutAtPlayhead();
    bool isMultiSelected(int layerIndex) const;
    bool isLayerIdMultiSelected(int layerId) const;
    bool isEffectMultiSelected(int layerId, int effectId) const;
    void toggleMultiLayer(int layerId);
    void toggleMultiEffect(int layerId, int effectId);
    // Lo que hay en la seleccion aparte del lider del gesto. Un gesto sobre
    // una sola cosa no es un gesto de grupo aunque este dentro del cuadro.
    bool multiSelectionHasOthers(int leaderLayerId, int leaderEffectId) const;
    // Cuanto puede moverse el grupo hacia atras sin que nadie pase de cero.
    // Se acota al LIDER antes de mover, y asi el grupo no se descuadra en el
    // borde: si un seguidor se parara solo, dejaria de ir con los demas.
    float multiSelectionLeftRoomMs(int leaderLayerId, int leaderEffectId) const;
    // Mueve en el tiempo todo lo de la seleccion menos el lider, que ya se
    // movio por su propio gesto. Un efecto cuya capa tambien va en el grupo
    // no se toca: la capa se lo lleva al moverse.
    void moveMultiSelectionBy(float deltaMs, int leaderLayerId, int leaderEffectId);
    // Lo mismo en el lienzo: X e Y, en pixeles del lienzo.
    void nudgeMultiSelectionBy(float deltaX, float deltaY, int leaderLayerId, float atMs);
    void deleteMultiSelection();
    void clearMultiSelection();
    void trimSelectedTo(float atMs, bool fromStart);
    void drawToolbar(VisualizerHost& host);
    void drawHierarchy(VisualizerHost& host);
    void drawLayerContextMenu(int index);
    void drawCompositionActions();
    void alignComposition(viz::VisualAlign action);
    // Encuadrar: lo seleccionado -o todo lo visible- se escala y se centra
    // para caber en el lienzo con `m_frameMargin` de margen.
    void frameComposition(bool everything);
    float m_frameMargin=0.05f;
    void setCanvasAnchor(Layer& layer,int anchor);
    void placeLayerPosition(Layer& layer,float x,float y,float atMs);
    void nudgeCanvasSelection(float x,float y,float atMs);
    void captureKeyboardArea(viz::VisualKeyArea area);
    // Lo que hay bajo el raton en el lienzo, y el cuadro de la capa
    // seleccionada. Vivian dentro de `drawCanvas`; suben a la clase porque
    // ahora los comparte tambien la composicion fuera de pantalla.
    // `pivot`: donde cae en pantalla la posicion de la capa. Encuadrar
    // escala alrededor de ella; ver VisualBounds::pivotX.
    struct CanvasHit { int index; ImVec2 minimum; ImVec2 maximum; ImVec2 pivot{}; viz::Affine2D parentTransform{}; };
    struct CanvasSelection {
        viz::Affine2D parentTransform{};
        bool   valid = false;
        ImVec2 center{};
        ImVec2 corners[4]{};
        // Tiradores de LADO: arriba, derecha, abajo, izquierda. Sin ellos no
        // habia forma de estirar un solo eje en el lienzo -una esquina mueve
        // los dos a la vez- y por eso apagar la escala proporcional no parecia
        // cambiar nada.
        ImVec2 sides[4]{};
        ImVec2 rotateHandle{};
        // Donde cae en pantalla la posicion de la capa, que en un personaje NO
        // es el centro de su caja: el frame lleva su propio desplazamiento.
        ImVec2 position{};
        float  radians = 0.0f;
        float  unitW = 1.0f;
        float  unitH = 1.0f;
        float  scaleX = 1.0f;   // la escala con la que se dibujo esta caja
        float  scaleY = 1.0f;
        // Cuanto agranda o encoge la perspectiva el centro de la capa: el
        // arrastre divide por esto para que la capa siga al raton.
        float  scale3D = 1.0f;
    };
    void drawCanvas(VisualizerHost& host);
    void drawLayerPanel(VisualizerHost& host);
    void transformGroupGeometry(const viz::Affine2D&,std::vector<CanvasHit>*,CanvasSelection*) const;
    CanvasSelection localCanvasSelection(const CanvasSelection&) const;
    int pickCanvasLayer(const std::vector<CanvasHit>&,ImVec2,bool deep) const;
    std::array<float,2> canvasLayerDelta(int id,float x,float y,float atMs,bool inverse) const;
    std::unordered_map<int,viz::Affine2D> m_canvasParentTransforms;
    // El dibujo de la composicion, separado de la interaccion. Con `hits` y
    // `selection` nulos produce exactamente el fotograma final, sin adornos de
    // edicion: es lo que consume el exportador.
    void composeLayers(VisualizerHost& host, ImDrawList* draw,
                       const ImVec2& origin, float fit, float atMs,
                       std::vector<CanvasHit>* hits,
                       CanvasSelection* selection, int outputWidth=0, int outputHeight=0);
    void composeMonitorPreview(VisualizerHost&,ImDrawList*,const ImVec2&,float,float,
                               std::vector<CanvasHit>*,CanvasSelection*);
    void composeGroup(VisualizerHost&,ImDrawList*,int,const ImVec2&,float,float,std::vector<CanvasHit>*,CanvasSelection*,int,int);
    void drawSceneTree(VisualizerHost&,int parent=-1,int depth=0);
    void groupCanvasGeometry(int,const ImVec2&,float,float,std::vector<CanvasHit>*,CanvasSelection*) const;
    void groupSelection();
    void requestGroupDialog(bool create);
    void drawGroupDialog();
    void drawMultiLayerContextMenu();
    bool applyGroupMove(const std::vector<int>& ids,int destination,bool create,const std::string& name,bool compound=false);
    const char* compoundSelectionError(const std::vector<int>& ids,int destination) const;
    void requestCompoundDialog();
    int compoundScope() const;
    bool compoundScopeContains(int id) const;
    int compoundViewParent(const Layer&) const;
    void openCompound(int id);
    void leaveCompound(bool root=false);
    void drawCompoundNavigation();
    bool drawCompoundActions(int id);
    void convertCompound(int id,bool compound);
    bool splitCompoundAt(int index,float atMs);
    bool slipCompound(int id,float advanceMs);
    void copyCompound(int id);
    bool pasteCompoundAt(float atMs);
    void drawCompoundTiming(Layer&);
    std::vector<Layer> cloneCompoundTree(const std::vector<Layer>&,float delta);
    std::vector<Layer> m_compoundClipboard;
    int m_compoundClipboardRoot=-1;
    float m_compoundSlipSeconds=0;
    bool fitCompoundContents(int id);
    bool adoptCompoundLayer(Layer&);
    int m_compoundScope=-1;
    bool m_groupAsCompound=false;
    float ancestorAudioGain(const Layer& layer,float atMs) const;
    bool m_groupDialogOpen=false,m_groupCreate=true,m_groupNameFocus=false;
    int m_groupDestination=-1;
    std::vector<int> m_groupPending;
    std::array<char,512> m_groupName{};
    std::string m_groupError;
    void ungroupSelected();
    bool descendantOf(int layerId,int ancestorId) const;
    void removeGroup(int id);
    void duplicateGroup(int id);
    void shiftGroupChildren(int id,float delta);
    int m_renderParent=-1;
    char m_layerSearch[128]{};
    std::vector<int> m_layerTreeVisible;
    int m_layerSelectionAnchor=-1;
    int m_renameLayerId=-1;
    bool m_renameFocus=false;
    std::array<char,512> m_renameBuffer{};
    std::string m_renameError;
    bool layerEditingLocked(int id) const;
    void requestLayerRename(int id);
    void drawLayerRenameDialog();
    bool renameLayer(int id,const std::string& name);
    bool reorderLayerRow(int sourceId,int targetId);
    void selectLayerRow(int id,bool extend,bool toggle);
    void prepareLayerTree();
    bool createLayerKeys(int id,int channels=0);
    bool createMasterKeys();
    void drawLayerKeyActions(int id);
    void drawMasterContextMenu();

    // --- exportacion --------------------------------------------------------
    //
    // El documento se llamaba visualizador y no producia un video: era una
    // vista previa en vivo, y «hacer un visualizador» acababa en grabar la
    // pantalla. Esto renderiza la composicion a la resolucion del LIENZO, no a
    // la del hueco que ocupe el panel, y escribe una secuencia PNG.
    //
    // Secuencia y no MP4 porque en el arbol no hay codificador de video y no
    // voy a fingir que si: una secuencia es un resultado real, se monta con
    // ffmpeg o con cualquier editor, y no depende de que tengas nada instalado.
    // MP4 con el codificador que trae Windows, o secuencia PNG. El MP4 es el
    // resultado que la gente quiere; la secuencia se queda porque no depende de
    // que el sistema tenga codificador y porque es lo que se mete en otro
    // editor sin recomprimir.
    // Los dos ultimos van al final a proposito: los numeros guardados en los
    // .fmlviz anteriores siguen queriendo decir lo mismo.
    //
    // WebM y ProRes salen los dos por ffmpeg, pero NO hacen lo mismo, y la
    // diferencia esta medida, no supuesta: un pixel (255,40,90,128) vuelve de
    // un WebM VP9 como (254,38,88,255) -la alfa se pierde- y de un ProRes 4444
    // como (255,40,90,129), que es el mismo con el redondeo a 12 bits. En
    // ffmpeg 9.0.1 el encoder acepta `yuva420p` y hasta se escribe la etiqueta
    // `ALPHA_MODE`, pero el plano alfa no llega al fichero.
    enum class ExportFormat { Mp4, PngSequence, WebM, ProRes };

    struct ExportJob {
        ExportFormat format = ExportFormat::Mp4;
        bool running = false;
        int  fps = 30;
        int  width = 0;            // 0 = el del lienzo
        int  height = 0;
        float fromMs = 0.0f;
        float toMs = 0.0f;
        int  frame = 0;
        int  total = 0;
        int  bitrateMbps = 12;
        std::filesystem::path folder;
        std::string baseName;
        std::string error;
        // Se escribe en `tempPath` y se publica en `finalPath` al terminar. Un
        // fallo, una cancelacion o un cierre a media exportacion no pueden
        // tocar lo que ya hubiera con ese nombre.
        std::filesystem::path tempPath;
        std::filesystem::path finalPath;
        // Muestras de audio ya escritas. Encadenar por este contador -y no por
        // un bloque fijo por fotograma- deja el desfase con el video en cero
        // aunque los fps no dividan la frecuencia de muestreo.
        std::int64_t audioFrames = 0;
        bool wantsAudio = false;
        // Fichero que el usuario acepto expresamente perder. Vacio es lo
        // normal: sin un si con el nombre delante no se borra nada.
        std::filesystem::path replaceTarget;
        // Cuantos fotogramas por frame de interfaz. Exportar en bloque
        // congelaria la ventana y no habria forma de cancelar; a trozos se ve
        // el progreso y se puede parar.
        int perTick = 3;
    };
    ExportJob m_export;
    // Fotogramas en los que un video no entrego su imagen a tiempo y se
    // escribio la anterior. Se cuenta y se dice al terminar: una exportacion
    // con huecos no puede parecer perfecta solo porque acabo.
    int m_exportVideoStalls = 0;
    void noteExportVideoStalls();
    // Lo que se entrego, para poder abrirlo de un clic. Solo se llena cuando la
    // exportacion termino Y el fichero se pudo abrir y mirar: ofrecer «abrir
    // video» sobre algo que fallo es peor que no ofrecer nada.
    struct ExportResult {
        bool ok = false;
        bool folder = false;          // secuencia PNG
        std::filesystem::path path;
        double durationMs = 0.0;
        std::uintmax_t bytes = 0;
        bool hasAudio = false;
        bool mutedByEncoder = false;  // habia audio y el codificador no pudo
        bool renamed = false;         // el nombre pedido ya estaba ocupado
        bool replaced = false;        // se sustituyo un fichero anterior
    };
    ExportResult m_exportResult;
    bool m_exportResultOpen = false;
    viz::ExportCompletion m_exportCompletion;
    void drawExportCompletionOptions();
    void onExportCompleted();
    void drawExportCompletionCountdown();
    bool m_presetWizardOpen=false;
    int m_presetWizardStep=0,m_presetWizardStyle=0;
    float m_presetWizardSeconds=30;
    bool m_presetWizardBackground=true,m_presetWizardAnimateColor=true;
    char m_presetWizardTitle[192]="FML";
    std::array<float,4> m_presetWizardColorA{{1,.16f,.56f,1}};
    std::array<float,4> m_presetWizardColorB{{.12f,.6f,1,1}};
    void drawPresetWizard();
    bool applyVideoPreset();
    void drawBloomMode(Effect& effect);
    void drawFrameEffectControls(Effect& effect,float atMs);
    static const float* extraEffectValue(const Effect&,EffectProperty);
    static const std::vector<FxParamSpec>& extraEffectSpecs(EffectType);
    static bool continuousEffectProperty(EffectType,EffectProperty);
    std::array<float,4> effectColorAt(const Effect&,float atMs) const;
    viz::ParticleDesign particleDesignAt(const Effect&,float atMs) const;
    bool usesExtendedEffectCurves() const;
    void drawEffectColorControls(Effect&,float);
    void drawEffectCurveDialog(VisualizerHost&);
    void openEffectCurveDialog(EffectProperty);
    bool createEffectTransition(Effect&,EffectProperty,int owner);
    void prepareEffectPropertyAnimation(Effect&,EffectProperty);
    bool m_effectCurveDialogOpen=false;
    int m_effectCurveDialogId=-1;
    bool hasGameplayInRange(float fromMs,float toMs) const;
    bool prepareGameplayExport(VisualizerHost& host,float atMs,std::string& error);
    std::string exportSourceWarning(const VisualizerHost& host) const;
    // Reemplazar en vez de numerar. Es el unico camino que destruye trabajo,
    // asi que se pide dos veces: una casilla y, despues, un si con la ruta
    // exacta delante.
    bool m_exportReplace = false;
    bool m_confirmReplaceOpen = false;
    // Nunca pisa una exportacion anterior: si el nombre esta ocupado devuelve
    // el siguiente libre.
    std::filesystem::path uniqueExportPath(const std::filesystem::path& folder,
                                           const std::string& base,
                                           const std::string& extension) const;
    void beginExport(VisualizerHost& host);
    bool feedExportAudio(VisualizerHost& host);
    // Mezcla el rango de exportacion a un WAV temporal. ffmpeg toma el audio
    // como fichero, no por una segunda tuberia.
    bool writeExportAudioFile(VisualizerHost& host);
    bool beginExportAudioFile(VisualizerHost& host);
    bool stepExportAudioFile(VisualizerHost& host);
    bool startFfmpegExport();
    void cancelExport(GlRenderer* renderer=nullptr);
    int prepareExportPixels(VisualizerHost& host,float atMs); // -1 failed, 0 pending, 1 ready
    void finishExport(VisualizerHost& host);
    void drawExportResultDialog(VisualizerHost& host);
    bool m_exportDialogOpen = false;
    // El escritor vive entre frames de interfaz, porque la exportacion va a
    // trozos: se abre al empezar y se cierra al terminar o al cancelar.
    std::unique_ptr<Mp4Writer> m_mp4;
    // ffmpeg es opcional. Se pregunta UNA vez -lanzar un proceso por frame para
    // saber si esta instalado seria absurdo- y se guarda lo que dijo.
    std::unique_ptr<FfmpegPipe> m_ffmpeg;
    FfmpegInfo m_ffmpegInfo;
    bool m_ffmpegProbed = false;
    std::filesystem::path m_exportAudioTemp;
    struct ExportAudioJob;
    std::unique_ptr<ExportAudioJob> m_exportAudioJob;
    bool m_exportGpuPending=false;
    std::vector<unsigned char> m_exportPixels;

    bool renderFrameRgba(VisualizerHost& host, float atMs, int width, int height,
                         std::vector<unsigned char>& rgba,bool deferredReadback=false);
    void drawExportDialog(VisualizerHost& host);
    void stepExport(VisualizerHost& host);
    void drawInspector(VisualizerHost& host);
    void drawTimeline(VisualizerHost& host);
    viz::TimelineLayout timelineLayout(float rowHeight,float effectHeight) const;
    void drawTimelineNavigation();
    void drawTimelineOverview();
    bool closeTrackGaps(int layerId,float atMs,bool all);
    void drawEditorClipActions(int layerId);
    void copyLayerAttributes();
    void requestPasteAttributes();
    void drawPasteAttributesDialog();
    void drawEffectMaskControls(Effect&);
    struct MediaBrowserRuntime;
    std::shared_ptr<MediaBrowserRuntime> m_mediaBrowser;
    int m_mediaKindFilter=0;
    bool m_mediaThumbnailView=true;
    std::string m_mediaPreviewSource;
    bool m_mediaPreviewVideo=false;
    int m_mediaPreviewAudio=-1;
    bool placeSourceRange(VisualizerHost&,const std::string&,bool video,int audioTrack,const viz::SourceRange&);
    void drawMediaThumbnail(VisualizerHost&,const std::string&,bool,float width=64,float height=42);
    void drawMediaSourcePreview(VisualizerHost&);
    void releaseMediaBrowser(GlRenderer*);
    void configureBasicLayoutColumns();
    void captureBasicLayoutColumns();
    void drawWorkspaceLayouts();
    void drawBasicWorkspace(VisualizerHost&,float);
    void drawDetachedMonitor(VisualizerHost&);
    bool saveNamedWorkspace(const std::string&);
    bool loadNamedWorkspace(const std::string&);
    float m_libraryWidth=270,m_inspectorWidth=310;
    bool m_libraryVisible=true,m_inspectorVisible=true,m_applyLayoutWidths=false;
    std::array<char,96> m_layoutName{};
    std::vector<std::string> m_layoutNames;
    bool m_layoutsLoaded=false;
    ImVec2 m_monitorLayoutPos{80,80},m_monitorLayoutSize{720,480};
    bool m_applyMonitorLayout=false;
    bool pasteLayerAttributes(const std::vector<int>& targets);
    std::shared_ptr<Layer> m_attributeClipboard;
    unsigned long long m_documentSerial=0,m_attributeDocumentSerial=0;
    bool m_pasteAttributesOpen=false;
    bool m_pasteTransform=true,m_pasteColor=false,m_pasteEffects=false,m_pasteAnimation=false,m_pasteAudio=false;
    std::string m_attributeError;
    std::vector<int> m_attributeTargets;
    float m_overviewScrollX=0,m_overviewSpan=10000,m_overviewCenter=-1;
    int m_overviewGrab=0;
    int m_gapContextLayer=-1;
    float m_overviewStart=0,m_overviewEnd=0;
    struct CutAudition {int layer=-1,frame=-100;float at=0;ImVec2 minimum{},maximum{};} m_cutAudition;
    void requestCutPreview(int layerId,float atMs,const ImVec2& minimum,const ImVec2& maximum);
    bool cutPreviewActive(const VisualizerHost&) const;
    bool composeCutPreview(VisualizerHost&,ImDrawList*,const ImVec2&,float);
    int m_fadeDragLayer=-1,m_fadeDragSide=0;
    bool m_fadeDragAudio=false;
    std::string m_fadeBefore;
    bool m_fadeBeforeDirty=false;
    void finishTimelineFade();
    bool drawTimelineFades(int index,ImDrawList*,float left,float right,float top,float bottom,float pixelsPerMs,bool hovered);
    bool setClipFade(int layerId,bool audio,bool out,float duration,int curve);
    void drawAnimationState(ImDrawList*,const ImVec2&,bool animated,bool onKey) const;
    void drawAnimationStateLegend();
    void drawTextInspector(Layer& layer,float atMs,VisualizerHost& host);
    void drawTextStyles(Layer& layer);
    bool applyTextStyle(int layerId,int style);
    bool validateMediaImport(const std::string& source);
    void drawSaveDialogs();
    // El dialogo de «guardar fotograma en el stage» y su accion.
    bool  m_stageSaveOpen = false;
    std::array<char, 96> m_stageSaveName{};
    bool  m_stageSaveCover = true;
    bool  m_stageSaveXml = true;
    void  drawStageSaveDialog(VisualizerHost& host);
    bool  saveFrameToStage(VisualizerHost& host);
    void drawAudioPicker(VisualizerHost& host);
    // Carga en el motor propio lo que el documento dice que quiere. Se llama al
    // abrir, no en cada frame: resolver una cancion toca disco.
    bool applyDocumentAudio(VisualizerHost& host);
    // Releer las ondas del audio cargado. Va aparte de `bindSongSources`
    // porque importar un fichero no cambia el contexto de cancion y aun asi
    // hay que volver a mirar.
    void refreshAudioPeaks(VisualizerHost& host);
    // La fila MASTER AUDIO no es una copia estatica del archivo: se recompone
    // con los clips de todas las pistas que siguen activos en cada instante.
    void rebuildMasterWaveform();
    float audioTrackGainAt(int track, float atMs) const;
    // Ultimo instante con contenido activo de una capa. Para el audio, lo que
    // no suena no dura: silenciarlo o bajarlo a cero no deja cola.
    float layerActiveEndMs(const Layer& layer) const;
    // Final efectivo de la linea de tiempo. Misma regla para la regla, el
    // Audio Master, la preview y la exportacion: si difirieran, el video no
    // duraria lo que se oye.
    double contentEndMs() const;
    void   refreshEffectiveDuration();
    // Rango que se exportara. Sin `In/Out` explicito es 0..final efectivo.
    double exportRangeStartMs() const;
    double exportRangeEndMs() const;
    void applyAudioMix(VisualizerHost& host, float atMs) const;
    // Crea una capa por pista que no tenga ya la suya.
    void ensureAudioLayers();
    void syncVideoLayers(VisualizerHost& host);
    // Pide al host el sonido de cada video y, cuando llega, recarga el banco
    // para que entre como pista.
    void syncVideoAudio(VisualizerHost& host);
    // Una capa que aporta sonido a la mezcla: un clip de audio, o un video
    // con su pista ya en el banco. Las dos se tratan igual en todo lo que
    // suena; solo difieren en que el video ademas se dibuja.
    static bool feedsAudio(const Layer& layer) {
        return (layer.type == LayerType::Audio || (layer.type == LayerType::Video && !layer.videoTime.enabled)) &&
               layer.audioTrack >= 0;
    }
    // La misma puerta, diciendo a que instante hay que ponerse. La exportacion
    // no puede usar el reloj del cabezal -no se mueve mientras exporta- y
    // tampoco debe tener su propia copia de esto.
    //
    // `waitForFrame` es la diferencia real entre las dos: la vista previa se
    // conforma con el fotograma que haya -si aun no ha llegado, llega al
    // siguiente cuadro-, mientras que un fotograma exportado no tiene un
    // «siguiente»: o esta, o se escribe mal para siempre.
    bool syncVideoLayersAt(VisualizerHost& host, double timelineMs,
                           bool playing, bool waitForFrame);
    void syncTextLayers(VisualizerHost& host);
    void addModAsset(const VisualizerAsset& asset);
    // Soltar un activo lo crea DONDE lo sueltas. Anadirlo al centro y luego
    // buscarlo para moverlo es un paso de mas que se nota en cuanto compones
    // con varios personajes. `canvasX` negativo = donde caiga por defecto.
    void dropModAsset(VisualizerHost& host, const VisualizerAsset& asset,
                      float canvasX, float canvasY, int channel);
    Keyframe evaluateLayer(const Layer& layer, float atMs) const;
    Keyframe evaluateCanvasLayer(const Layer& layer, float atMs) const;
    // Acceso por propiedad. `staticProperty` es el valor sin animar; si la
    // pista tiene claves, `sampleProperty` manda. Separarlos es lo que permite
    // que una propiedad este animada y su vecina no.
    float  staticProperty(const Layer& layer, LayerProperty property) const;
    void   setStaticProperty(Layer& layer, LayerProperty property, float value);
    float  sampleProperty(const Layer& layer, LayerProperty property,
                          float atMs) const;
    bool   propertyAnimated(const Layer& layer, LayerProperty property) const;
    bool   propertyHasKeyAt(const Layer& layer, LayerProperty property,
                            float atMs) const;
    // El rombo: pone una clave en ESTA propiedad si no la hay, y la quita si
    // ya estaba. Devuelve true si al final hay clave.
    bool   toggleProperty(Layer& layer, LayerProperty property, float atMs);
    // Reparte las claves-foto de un proyecto viejo entre las pistas nuevas.
    void   migrateLegacyKeys(Layer& layer);
    // Mueve TODAS las claves de un instante, que es lo que el rombo del
    // timeline representa. Separar ahi lo que el dibujo une seria mentir sobre
    // lo que estas cogiendo.
    void   moveLayerKeysAt(Layer& layer, float fromMs, float toMs);
    // Mover un clip tiene que llevarse SU contenido. Las claves, los efectos y
    // las pistas de animacion viven en tiempo absoluto, asi que sin esto se
    // quedaban clavadas donde estaban mientras el clip se iba, y acababan
    // dibujadas fuera de el. Recortar, en cambio, NO desplaza nada: recortar
    // ensena u oculta contenido, no lo retemporiza.
    void   shiftLayerContent(Layer& layer, float deltaMs,bool includeChildren=true);
    // LA regla que hace que esto se comporte como Filmora: editar un valor NO
    // crea claves. Si la propiedad no esta animada, cambia el valor del clip
    // entero; solo si ya tiene rombo encendido la edicion se convierte en una
    // clave en el instante actual. Sin esto, mover un personaje una vez lo deja
    // animado sin querer y solo en esa franja.
    void   applyPropertyEdit(Layer& layer, LayerProperty property, float value,
                             float atMs);
    void   syncLinkedScale(Layer& layer, LayerProperty source);
    bool   propertyDiamond(Layer& layer, LayerProperty property, float atMs);
    bool   propertyDrag(Layer& layer, LayerProperty property, const char* label,
                        float atMs, float speed, float minimum, float maximum,
                        const char* format);
    bool   propertySlider(Layer& layer, LayerProperty property, const char* label,
                          float atMs, float minimum, float maximum,
                          const char* format);
    bool   hasLayerAnimation(const Layer& layer) const;
    void   drawKeyframeEditor(VisualizerHost& host, Layer& layer, float atMs);
    bool   drawCurveEditor(PropertyKey& key,const PropertyKey* next=nullptr);
    // Cuanto puede alejarse el cabezal de una clave y seguir contando como que
    // esta «encima». Medio fotograma: es lo que el cabezal puede resolver.
    // Estaba en medio milisegundo, o sea treinta veces menos que un fotograma,
    // y por eso el editor de curvas era practicamente inalcanzable.
    float  keyPickMs() const;
    // Lleva el cabezal a la clave anterior o siguiente, EXACTAMENTE encima.
    // Con esto la tolerancia deja de decidir nada.
    template <typename Keys>
    bool   seekToNeighbourKey(VisualizerHost& host, const Keys& keys,
                              float atMs, int direction);
    void upsertLayerKey(Layer& layer, const Keyframe& value);
    float evaluateEffectAmount(const Effect& effect, float atMs) const;
    // Lo que vale la propiedad: claves o valor fijo, MAS lo que le sumen sus
    // vinculos a patterns. Es lo que dibuja el render.
    float evaluateEffectProperty(const Effect& effect, EffectProperty property,
                                 float atMs) const;
    // Solo claves o valor fijo, sin vinculos: lo que ensena y edita el
    // inspector. Si el panel leyera el valor con el golpe sumado, arrastrar
    // un control mientras suena el pattern cocinaria el golpe en el valor.
    float evaluateEffectPropertyBase(const Effect& effect, EffectProperty property,
                                     float atMs) const;
    // Cuanto suman en este instante los vinculos de una propiedad.
    float patternModulation(const std::vector<PatternLink>& links, int property,
                            float atMs) const;
    // El editor de vinculos, el mismo para capas y efectos.
    void drawPatternLinks(std::vector<PatternLink>& links, const Layer* layer,
                          const Effect* effect);
    // Un par por eje, de 0 a 1, leido de dos propiedades seguidas.
    void effectPair(const Effect& effect, EffectProperty first, EffectProperty second,
                    float atMs, float& x, float& y) const;
    // Los documentos de antes de X/Y separados guardaban UN eje 0/1/2 por
    // efecto. Se convierte a su par, y exactamente al mismo dibujo.
    void migrateAxisToPair(Effect& effect) const;
    float staticEffectProperty(const Effect& effect,
                               EffectProperty property) const;
    void setStaticEffectProperty(Effect& effect, EffectProperty property,
                                 float value);
    void setEffectPropertyAt(Effect& effect,EffectProperty property,float atMs,float value);
    bool effectPropertyDiamond(Effect& effect, EffectProperty property,
                               float atMs);
    bool effectPropertyDrag(Effect& effect, EffectProperty property,
                            const char* label, float atMs, float dragSpeed,
                            float minimum, float maximum, const char* format);
    Effect makeEffect(EffectType type, float startMs, float endMs);
    void addEffectTo(std::vector<Effect>& effects, EffectType type,
                     float startMs, float endMs);
    void addEffectRecipe(int recipe, VisualizerHost& host, float atMs);
    bool effectMasterOnly(EffectType type) const;
    float effectAudioLevel(VisualizerHost& host, EffectAudioBand band,
                           float atMs);
    float effectAudioDrive(VisualizerHost& host, const Effect& effect,
                           float atMs);
    float effectRhythmDrive(const Effect& effect, float atMs) const;
    // Impulso con envolvente en tiempo, disparado por el compas y modulado en
    // altura por el audio. Es lo que separa un golpe de una onda.
    float effectImpulse(VisualizerHost& host, const Effect& effect, float atMs);
    float drivenEffectAmount(VisualizerHost& host, const Effect& effect,
                             float atMs);
    // Lo mismo sin la cantidad: el impulso, el compas o el audio del efecto
    // como factor de 0 a 1 (y algo mas si el audio empuja). Es lo que hace
    // que la rotacion del zoom o del pulso lata con ellos.
    float drivenEffectUnit(VisualizerHost& host, const Effect& effect, float atMs);
    // Los grados que el zoom (parametro 2) o el pulso (detalle 10) giran a
    // plena intensidad; cero en los demas efectos.
    float motionRotationDeg(const Effect& effect, float atMs) const;
    void drawEffectLibrary(VisualizerHost& host);
    void drawCharacterTimingControls(Layer&);
    double characterBeatMs(const Layer&,float) const;
    void drawParticleControls(Effect&,float);
    void drawParticlesV2(VisualizerHost&,ImDrawList*,const ImVec2&,float,float,const Effect&);
    std::vector<viz::ParticlePoint> evaluateParticles(const Effect&,float) const;
    void seekTimeline(VisualizerHost&,double);
    void drawEffectHoverPreview(VisualizerHost& host,EffectType type);
    void requestEffectBrowser(bool master=true);
    void queueEffectPreviewCapture(VisualizerHost& host,ImDrawList* draw,const ImVec2& origin,float fit);
    static void captureEffectPreviewCallback(const ImDrawList*,const ImDrawCmd*);
    bool m_effectTabRequested=false;
    bool m_effectBrowserVisible=false;
    bool m_effectPreviewSourceValid=false;
    bool m_effectPreviewEnabled=true;
    viz::HoverClock m_effectHoverClock;
    struct CurveHoverState {
        int owner=-1,effect=-1,property=-1,frame=-2;
        PropertyKey from,to;
        ImVec2 minimum{},maximum{};
        std::uint64_t revision=0;
    } m_curveHover;
    bool m_curvePreviewRendering=false;
    void requestCurveHover(int owner,int effect,int property,const PropertyKey& from,
                           const PropertyKey& to,int easing);
    bool curveHoverActive() const;
    bool curveHoverValue(int owner,int effect,int property,float& value) const;
    Effect hoverEffectSample(EffectType type) const;
    bool m_effectCardsCompact=false;
    char m_effectSearch[128]{};
    static int creativeIndexFor(EffectType type);
    void  drawEffectStack(VisualizerHost& host, std::vector<Effect>& effects,
                          float rangeStartMs, float rangeEndMs, bool master);
    // Los parametros de un efecto de la pila, al detalle. La pila y el
    // mezclador lo comparten.
    void  drawEffectEditor(VisualizerHost& host, std::vector<Effect>& effects,
                           int index, bool master);
    // El orden de `layer.effects` ES la prioridad: cada efecto opera sobre lo
    // que dejo el anterior, asi que moverlo cambia la imagen y no solo la
    // lista. Por eso hay un boton para reordenar y no solo para borrar.
    void  moveEffect(Layer& layer, int index, int direction);

    std::filesystem::path projectPathFor(const VisualizerHost& host) const;

    bool m_open = false;
    bool m_welcomeVisible = true, m_hasActiveDocument = false;
    bool m_resourceReviewOpen = false;
    viz::MediaLibrary m_mediaLibrary;
    std::string m_mediaSearch, m_mediaDialogSource;
    bool m_mediaOnlyUnused=false, m_mediaOnlyMissing=false, m_mediaDialogVideo=false;
    int m_resourceTab=1;
    void drawMediaLibrary(VisualizerHost& host);
    bool acceptMediaDrop(float atMs);
    int mediaUseCount(const std::string& source,bool video) const;
    void replaceMediaSource(const std::string& source,bool video,const std::string& replacement);
    std::unique_ptr<FileDialog> m_documentDialog;
    int m_documentDialogTarget = -1;
    std::filesystem::path m_documentDialogOwner;
    int m_inspectorTab = 0, m_inspectorOwner = -2, m_inspectorEffect = -1;
    void drawWelcome(VisualizerHost& host);
    void requestDocumentOpen();
    void requestDocumentSaveAs();
    struct AudioGenerationState;
    std::shared_ptr<AudioGenerationState> m_audioGeneration;
    void requestAudioGeneration();
    float refinedClipGain(const Effect& effect,float atMs) const;
    void refinedMotion(const Effect& effect,float atMs,float phase,float amount,float unit,float& x,float& y,float& scale,float& rotation,float& opacity) const;
    void drawAudioGeneration(VisualizerHost& host);
    struct MidiImportState;
    std::shared_ptr<MidiImportState> m_midiImport;
    void requestMidiImport(VisualizerHost& host);
    void drawMidiImport(VisualizerHost& host);
    int midiImportSelfCheck(std::string& log);
    void pollDocumentDialog();
    void drawResourceReview(VisualizerHost& host);
    std::string resourceProblem(const Layer& layer, const VisualizerHost& host) const;
    void drawResourceManager(VisualizerHost& host);
    int workspaceSelfCheck(std::string& log);
    bool m_focusRequested = false;
    bool m_leftTabInitialized = false;
    bool m_dirty = false;
    std::vector<UndoStep> m_undoStack;
    std::vector<UndoStep> m_redoStack;
    size_t m_historyBudgetBytes=32ull*1024*1024;
    size_t historyBytes() const;
    void trimHistory();
    void drawHistoryControls();
    bool applyHistoryStep(bool forward);
    // Como se llama el gesto que se esta haciendo ahora mismo. Se pone donde
    // el gesto empieza, que es el unico sitio que sabe su nombre: `markDirty`
    // se llama 176 veces y ninguna sabe por que.
    std::string m_pendingLabel;
    // El gesto de tiempo sobre un efecto que esta en curso, capturado al
    // empezar el arrastre. `edit == None` = no hay ninguno.
    UndoStep m_pendingFx;
    // El instante del ultimo postproceso, para saber si el cabezal salto.
    // -1 = todavia no se ha compuesto nada.
    float m_lastPostAtMs = -1.0f;
    std::vector<AutomationClip> m_automationClips;
    std::vector<TriggerLane> m_triggerLanes;
    viz::PatternProject m_patterns;
    int m_selectedPattern = -1, m_selectedPatternClip = -1, m_selectedPatternEvent = -1;
    int m_selectedPatternTrack = -1;
    int m_selectedPatternLane = 0;
    struct PatternEventDrag { int id = -1; float x = 0; double atMs = 0, durationMs = 0; bool resize = false; };
    PatternEventDrag m_patternEventDrag;
    std::vector<viz::PatternEvent> m_patternDragEvents, m_patternEventClipboard;
    std::vector<int> m_patternEventSelection;
    int m_patternSelectionOwner=-1, m_patternDragLane=0;
    double m_patternCursorMs=0, m_patternRollStartMs=0;
    float m_patternRollZoom=1;
    bool m_patternMarquee=false;
    double m_patternMarqueeMs=0;
    int m_patternMarqueeLane=0;
    int m_patternGrid = 16;
    float m_patternZoom = 1.0f;
    bool m_patternSnap = true;
    struct PatternDrag { int id = -1; double mouseX = 0, startMs = 0, lengthMs = 0; bool resize = false; };
    PatternDrag m_patternDrag;
    std::vector<int> m_playlistSelection,m_playlistBoxBefore;
    std::vector<viz::PatternClip> m_playlistBefore,m_playlistClipboard;
    bool m_playlistBox=false;
    ImVec2 m_playlistBoxStart{};
    int m_playlistDragRow=0;
    enum class PatternEdit { Copy,Paste,Delete,All,Duplicate,Quantize,Half,Double,Mute };
    void editPlaylist(PatternEdit action,double atMs);
    void drawPlaylistActions(double atMs);
    void editTimelineBlock(PatternEdit action,float atMs);
    void drawTimelineBlockActions();
    std::vector<Layer> m_timelineClipboardLayers;
    std::vector<std::pair<int,Effect>> m_timelineClipboardEffects;
    bool m_advancedIntroOpen = false, m_advancedIntroSeen = false;
    bool m_detachedMonitor = false;
    int m_advancedPane = 0;
    float m_basicWorkspaceSplit = .61f;
    float m_advancedWorkspaceSplit = .35f;
    void drawWorkspaceDivider(const char* id,float available,float paneHeight,float& ratio);
    void requestAdvancedView(bool enabled);
    void drawAdvancedIntro();
    void drawAdvancedWorkspace(VisualizerHost& host);
    // El mezclador del espacio avanzado: un canal por capa mas MASTER, con
    // fader, M, S y los huecos de insercion; a la derecha, el efecto elegido
    // con todos sus parametros.
    void drawMixer(VisualizerHost& host);
    void drawMixerStrip(VisualizerHost& host, int layerIndex, float atMs, float height);
    // Reordena dentro de una pila o lleva un efecto a otra (capa o MASTER).
    // -1 es MASTER; los demas son ids de capa.
    void moveEffectBetweenStacks(int fromOwner, int effectId, int toOwner, int toIndex);
    void drawPatternPlaylist(VisualizerHost& host);
    // La lista de patterns: el «pincel» de la playlist. Clic elige, doble
    // clic abre el piano roll, arrastrar lo lleva a un track.
    void drawPatternList(VisualizerHost& host);
    // Coloca el pattern elegido en un track y un instante; crea el track si
    // no hay ninguno. Devuelve el id de la instancia o -1.
    int placePatternOnTrack(int patternId, int trackId, double atMs);
    // Cuantos efectos y vinculos escuchan un pattern.
    int patternListeners(int patternId) const;
    // Que pestana de la izquierda pedir al entrar en avanzado.
    bool m_patternsTabRequested = false;
    // El catalogo de efectos, plegado: se abre solo cuando la pila esta vacia
    // o cuando se pide.
    bool m_fxCatalogOpen = false;
    void drawPatternEditor(VisualizerHost& host);
    void drawPatternActions(VisualizerHost& host);
    void editPatternEvents(PatternEdit action);
    void drawPatternEventActions();
    int patternEditingSelfCheck(std::string& log);
    void createPatternPreset(int preset, VisualizerHost& host);
    void placeSelectedPattern(double atMs);
    void patternChanged(const char* label);
    // El punto del carril que se esta arrastrando. Se identifica por su
    // parametro y por su instante, NO por un indice: mover un punto reordena
    // la lista de claves, y un indice dejaria de significar lo mismo a mitad
    // del gesto. Es la misma leccion de 1.1.
    struct AutomationDrag {
        bool active = false;
        int layerId = -1;
        int effectId = -1;
        EffectProperty property = EffectProperty::Amount;
        float atMs = 0.0f;
    };
    AutomationDrag m_autoDrag;
    // El modo avanzado no es un interruptor que se pone a mano: un documento
    // con carriles ESTA en modo avanzado, y uno sin ellos se abre exactamente
    // como siempre. Asi nadie se encuentra una interfaz que no pidio.
    bool advancedMode() const { return !m_automationClips.empty(); }
    // LA VISTA avanzada, que si es un interruptor: con ella se dibujan los
    // carriles y aparece el menu para crearlos; sin ella el timeline es el de
    // siempre. No toca el documento -encenderla no crea nada, apagarla no
    // borra nada-, y por eso puede apagarse con carriles dentro: es lo mismo
    // que silenciarlos todos a la vez. Un documento con carriles se abre con
    // la vista encendida, para que se vean.
    bool m_advancedView = false;
    std::string m_undoBaseline;
    bool m_changedSinceSnapshot = false;
    double m_lastAutosaveAt = 0.0;
    bool   m_closeRequested = false;
    // Distancia de la camara 3D al lienzo, en px del documento. 0 = automatica
    // (1.4 alturas). Solo importa cuando alguna capa o la camara salen del
    // plano.
    float  m_cameraDistance = 0.0f;
    // La camara del 2.5D en este instante: la suma de los efectos Camera3D
    // de MASTER activos, cada uno por su intensidad.
    viz::Camera3D camera3D(VisualizerHost& host, float atMs);
    bool   m_recoveryOffered = false;
    bool   m_recoveryPending = false;
    // Cuantas copias se conservan. Tres cubre «lo he roto y no me di cuenta
    // hasta dos guardados despues» sin llenar la carpeta de basura.
    static constexpr int kBackupSlots = 3;
    bool m_loaded = false;
    int m_nextId = 1;
    int m_selected = -1;
    // El ID del efecto seleccionado, no su indice. Ver `effectIndexById`.
    int m_selectedEffectId = -1;
    int m_selectedChannel = -1;
    int m_canvasWidth = 1280;
    int m_canvasHeight = 720;
    float m_masterOpacity = 1.0f;
    std::array<float, 4> m_background{{0.035f, 0.04f, 0.055f, 1.0f}};
    std::array<Channel, 4> m_channels{{
        {"Background", true, 1.0f},
        {"Game", true, 1.0f},
        {"HUD", true, 1.0f},
        {"Overlay", true, 1.0f},
    }};
    std::vector<Layer> m_layers;
    std::vector<Effect> m_masterEffects;
    bool m_orderedEffects=true;
    uint64_t m_effectHistoryRevision=1;
    std::vector<TimelineMarker> m_markers;
    Layer m_clipboardLayer;
    bool m_hasClipboardLayer = false;
    Effect m_clipboardEffect;
    bool m_hasClipboardEffect = false;
    std::vector<float> m_waveform;
    // Nombres de las pistas de la cancion y su onda ya calculada, una por
    // pista. Se piden al reconectar la fuente, no en cada frame.
    std::vector<std::string> m_audioTrackNames;
    // Lo ultimo que se le mando al motor. Publicar el montaje entero en cada
    // frame seria repartir memoria por el hilo de audio sesenta veces por
    // segundo para decirle lo mismo.
    std::vector<VisualizerHost::AudioClip> m_publishedAudioClips;
    std::vector<std::vector<float>> m_trackWaveforms;
    bool   m_masterWaveformDirty = true;
    double m_audioDurationMs = 0.0;
    std::vector<float> m_spectrum;
    // Pedir a proposito que un preset traiga tambien sus numeros. Vive en el
    // editor y no en el documento: es como estas trabajando ahora, no algo de
    // la capa. Apagado, porque el caso normal es no querer perder lo ajustado.
    bool m_spectrumPresetResetsValues = false;
    std::vector<VisualizerAsset> m_modAssets;
    std::vector<VisualizerEventMarker> m_eventMarkers;
    std::vector<VisualizerStrumLine> m_strumLines;
    std::vector<VisualizerNoteMarker> m_noteMarkers;
    std::vector<VisualizerTempoChange> m_tempo;
    // EL TEMPO A MANO. Sin cancion fuente el compas asumia 100 BPM y no habia
    // forma de decirle otra cosa: un audio importado no trae tempo. Puesto,
    // manda sobre el mapa de la cancion; el desfase es donde cae el primer
    // tiempo fuerte.
    bool  m_tempoManual = false;
    float m_tempoManualBpm = 120.0f;
    float m_tempoManualOffsetMs = 0.0f;
    std::vector<double> m_tempoTaps;   // los ultimos «Tap», en segundos de reloj
    // Los BPM que mandan en un instante, vengan de donde vengan: para la
    // interfaz y para las reglas.
    float tempoBpmAt(double ms) const;
    double m_effectAnalysisAtMs = -1.0;
    // full, bass, mid, treble
    std::array<float, 4> m_effectAudioLevels{{0.0f, 0.0f, 0.0f, 0.0f}};
    // Si el analisis de este instante trajo algo. SIN audio cargado todas las
    // bandas valen cero, y un cero de banda apagaba el efecto entero: la mitad
    // de los efectos se veian «rotos» cuando lo que faltaba era la musica.
    bool m_effectAudioHasSignal = false;
    int m_sourceStepsPerBeat = 4;
    std::string m_sourceStageId;
    std::vector<std::string> m_sourceCharacters;
    std::string m_defaultFont;
    // De donde puede salir una fuente. Las del mod son rutas del mod, como
    // siempre; las del sistema y las de las carpetas son rutas absolutas del
    // disco. `label` es el nombre de familia leido de la propia fuente.
    struct FontChoice {
        std::string label;
        std::string source;
        std::string group;
    };
    // Las fuentes GUARDADAS: las que se trajeron de otras carpetas -otro mod,
    // una descarga- copiadas al almacen de FML, `<storage>/fonts/<carpeta>/`.
    // Desde ahi valen para cualquier documento, sin volver a buscar la
    // carpeta y sin depender de que siga donde estaba. El mod no se toca.
    std::vector<FontChoice> m_systemFonts;
    std::vector<FontChoice> m_savedFonts;
    bool m_systemFontsScanned = false;
    bool m_savedFontsScanned = false;
    std::array<char, 96> m_fontFilter{};
    // Copia las fuentes de una carpeta al almacen y las deja en la lista.
    void addFontFolder(const std::string& path);
    void scanSystemFonts();
    void scanSavedFonts();
    std::filesystem::path savedFontsRoot() const { return m_storageRoot / "fonts"; }
    // EL ESPACIO ES DE QUIEN EDITA, NO DEL DOCUMENTO. Se guarda aparte, en
    // el almacen del visualizador: abrir un proyecto viejo que llevaba el
    // interruptor puesto no te cambia de espacio, y cambiar de espacio no
    // ensucia el documento ni entra en deshacer.
    std::filesystem::path workspacePreferencePath() const { return m_storageRoot / "workspace.json"; }
    void loadWorkspacePreference();
    void saveWorkspacePreference() const;
    // Los bytes de una fuente, venga de donde venga: del mod por la VFS, o
    // del disco si la ruta es absoluta.
    std::vector<unsigned char> readFontBytes(VisualizerHost& host,
                                             const std::string& source) const;
    // El nombre de familia de una fuente, leido de su tabla `name`. Vacio si
    // no se puede.
    static std::string fontFamilyName(const std::vector<unsigned char>& bytes);
    // El texto con las mayusculas que pide la capa. Solo se toca el latin
    // basico y extendido; lo demas sale tal cual.
    static std::string applyTextCase(const std::string& text, int mode);
    static void scanFontsUnder(const std::string& folder, const std::string& group,
                               std::vector<FontChoice>& out, int depthLeft);
    int m_libraryTab = 0;
    bool m_effectLibraryMaster = true;
    int m_libraryAsset = -1;
    int m_libraryAnimation = 0;
    std::array<char, 160> m_librarySearch{};
    int  m_libraryKindFilter = -1;  // -1 = todos
    bool m_librarySourceOnly = false;
    bool m_keyframeEditorOpen = false;
    int  m_keyframeProperty = -1;
    int  m_effectKeyframeProperty = 0;
    int  m_curveHandle = -1;
    std::string m_documentName;
    // Que audio lleva ESTE documento. Se guarda con el, para que al reabrirlo
    // suene lo mismo sin volver a elegirlo, y para que el documento sea
    // completo por si solo en vez de depender de lo que hubiera abierto.
    std::string m_audioSongId;
    std::string m_audioDifficulty;
    std::string m_audioLabel;
    bool m_audioWantsInstrumental = true;
    bool m_audioWantsVocals = true;
    // Rutas absolutas de audio importado. Cuando esta lleno manda sobre la
    // eleccion de cancion: el documento suena con lo que trajiste, no con lo
    // que hubiera indexado. Se guardan tal cual porque son ficheros de fuera
    // del mod y no tienen ruta virtual que valga.
    std::vector<std::string> m_audioImported;
    // LAS HOJAS SUELTAS DEL DOCUMENTO: rutas de Sparrow o Animate de fuera
    // del mod. Se montan cada vez que falten en la biblioteca -al abrir, al
    // reconectar el mod- y sus capas son personajes con id «sheet:<ruta>».
    std::vector<std::string> m_looseSheets;
    std::vector<std::string> m_looseSheetsFailed;   // para no insistir cada cuadro
    void syncLooseSheets(VisualizerHost& host);
    void addLooseSheets(const std::vector<std::string>& paths);
    void removeLooseSheet(const std::string& path);
    static std::string looseSheetId(const std::string& path);
    bool m_audioAttempted = false;   // ya se intento cargarlo en esta sesion
    // Lo que tiene cargado el reproductor propio, en orden. Recargar el banco
    // con la misma lista no es recargar: deshacer reconstruye el documento y
    // con el el sonido de sus videos, y eso no puede sonar a corte.
    std::vector<std::string> m_audioBankPaths;
    // Otro documento empieza por el principio y parado. Es una decision de
    // abrir, no un efecto secundario de cargar el audio.
    bool m_transportRestart = false;
    // El selector. Se abre solo cuando el documento no tiene audio, porque es
    // la primera pregunta que hay que contestar para trabajar.
    bool m_audioPickerOpen = false;
    int  m_pickerSong = -1;
    int  m_pickerDifficulty = 0;
    bool m_pickerInstrumental = true;
    bool m_pickerVocals = true;
    std::vector<VisualizerSongChoice> m_songChoices;
    // La duracion es una propiedad del DOCUMENTO y sale del CONTENIDO, no del
    // fichero que se importo. Antes seguia la duracion del audio de origen, de
    // modo que recortar Inst y Voices dejaba al final una franja plana sin nada
    // que ademas se exportaba. Ahora manda el ultimo instante con algo activo;
    // en cuanto fijas la duracion a mano deja de recalcularse.
    bool m_fitDurationToContent = true;
    // Rango de exportacion explicito. Por defecto no hay ninguno y se exporta
    // el contenido efectivo; existe para quien SI quiera conservar silencio o
    // imagen despues del ultimo clip, o sacar solo un fragmento.
    bool  m_exportRangeSet = false;
    float m_exportInMs = 0.0f;
    float m_exportOutMs = 0.0f;
    std::filesystem::path m_storageRoot;
    std::string m_contextKey;
    std::string m_songName;
    std::string m_difficulty;
    std::filesystem::path m_projectPath;
    std::filesystem::path m_diskRevisionPath, m_autosaveRevisionPath;
    viz::persist::Revision m_diskRevision, m_autosaveRevision;
    std::string m_status;
    double m_durationMs = 10000.0;
    double m_lastChangeAt = 0.0;
    float m_timelineZoom = 1.0f;
    // Cuanto mide el timeline en pantalla, sin las etiquetas. Se guarda porque
    // el zoom minimo depende de ello y se ajusta desde sitios que no lo tienen
    // a mano -el deslizador de la vista, por ejemplo-.
    float m_timelineViewWidth = 900.0f;
    // El zoom minimo NO puede ser fijo: depende de lo larga que sea la
    // cancion. Con el 0.5 de antes, `85 px/s * 0.5` son 42 px por segundo, o
    // sea unos 37 segundos en pantalla: en una cancion de dos minutos y medio
    // no se podia ver mas de un quinto de golpe, y «Encajar el documento
    // entero» calculaba bien y luego tiraba el resultado contra ese tope.
    float minTimelineZoom() const;
    float m_playheadMs = 0.0f;
    Tool  m_tool = Tool::Select;
    TimelineGrid m_timelineGrid = TimelineGrid::Step;
    float m_timelineFps = 60.0f;
    // El timeline sigue al cabezal mientras suena. Se apaga solo cuando el
    // usuario arrastra la barra, porque perseguir la reproduccion mientras
    // intentas mirar otro punto es peor que no seguirla.
    bool  m_followPlayhead = true;
    // Que extremo se esta arrastrando. Vive fuera del bucle de dibujo porque
    // el arrastre dura varios frames. El tipo es `TimeEdit` y no uno propio
    // del efecto: la capa usaba ESTE mismo enum llamandolo `EffectDrag`, que
    // es lo que escondia que los dos gestos eran el mismo.
    TimeEdit m_effectDrag = TimeEdit::None;
    bool m_effectDragMaster = false;
    bool m_snapToGrid = true;
    bool m_snapToTimeGrid = true;
    bool m_snapToClipEdges = true;
    bool m_snapToMarkers = true;
    bool m_snapToPlayhead = true;
    bool m_snapToKeyframes = true;
    float m_snapPixels = 9.0f;
    // Lo que capturo el arrastre en curso, para dibujar la guia. Se apaga al
    // soltar: una guia que se queda pintada miente sobre lo que esta pasando.
    SnapHit m_snapFeedback;
    bool    m_snapFeedbackActive = false;
    bool m_rippleEditing = false;
    bool m_masterTimelineExpanded = false;
    // El iman del LIENZO, deliberadamente separado del iman al compas de
    // arriba: pegar un sprite a la rejilla y pegar un clip al beat son dos
    // decisiones distintas, y compartir interruptor obliga a apagar la que si
    // querias para poder usar la que no. Alt lo suspende mientras se pulse.
    // Que tirador de la seleccion se esta arrastrando. Los cuatro rombos de las
    // esquinas se dibujaban desde el principio y no hacian nada: parecian
    // tiradores de escala y eran adorno. Una afordancia que miente cansa mas
    // que una que falta, porque la pruebas una y otra vez.
    // El orden importa: las cuatro esquinas van seguidas y los cuatro lados
    // detras, porque el impacto se calcula sumando el indice del tirador.
    enum class CanvasGrab { None, ScaleTL, ScaleTR, ScaleBR, ScaleBL,
                            ScaleT, ScaleR, ScaleB, ScaleL, Rotate };
    CanvasGrab m_canvasGrab = CanvasGrab::None;
    // El lienzo no tenia zoom: se veia al tamano que cupiera en el panel y ya.
    // Colocar algo al pixel en un encuadre de 1280x720 metido en 400 px es
    // adivinar. `m_canvasZoom` multiplica el ajuste automatico y `m_canvasPan`
    // guarda el desplazamiento, en pixeles de LIENZO para que no dependa del
    // tamano del panel.
    float  m_canvasZoom = 1.0f;
    std::array<float, 2> m_canvasPan{{0.0f, 0.0f}};
    bool  m_canvasSnap = true;
    float m_canvasSnapStep = 16.0f;
    bool m_canvasGridSnap = false;
    float m_canvasSnapDistance = 5.0f;
    int m_canvasMoveLayer = -1;
    std::array<float,2> m_canvasFreePosition{{0,0}};
    viz::VisualKeyArea m_keyboardArea=viz::VisualKeyArea::Timeline;
    std::vector<viz::VisualBounds> m_compositionBounds;
    float m_compositionAtMs=-1, m_compositionScale=1, m_compositionRotation=0;
    bool m_alignToSelection=false;
    bool m_audioGainDb=true;
    // Mismo gesto para el clip de una capa: extremos para recortar, cuerpo
    // para desplazar. Se guarda aparte del de efectos porque son dos objetos
    // distintos y arrastrar uno no debe mover el otro.
    // Que rombo del timeline se esta arrastrando. Poner y quitar claves en el
    // cabezal no basta: retemporizar una animacion obligaba a quitar la clave,
    // ir al nuevo instante, ponerla y volver a ajustar el valor, porque el que
    // se muestreaba alli era otro.
    // Reordenar arrastrando la CABECERA de la pista. El cuerpo del clip ya
    // significa «mover en el tiempo», asi que la cabecera es el unico sitio
    // libre para significar «mover de plano» sin inventar un modificador.
    int   m_rowDragLayer = -1;
    int   m_keyDragLayer = -1;
    float m_keyDragAtMs = 0.0f;
    // Coger no es mover. La clave se suelta del sitio cuando el raton recorre
    // el umbral de arrastre -el mismo de cualquier control-, y desde entonces
    // sigue al raton con el desfase con que se cogio, como un clip.
    bool  m_keyDragLive = false;
    float m_keyDragGrabMs = 0.0f;
    // LA SELECCION DE CLAVES. Una clave se nombra por identidad -dueno,
    // propiedad, instante-, nunca por indice: mover una reordena la lista.
    // `effectId < 0` es una clave de capa; `layerId < 0` con efecto, el bus.
    struct KeyRef {
        int   layerId = -1;
        int   effectId = -1;
        int   property = 0;
        float atMs = 0.0f;
    };
    std::vector<KeyRef> m_selectedKeys;
    void drawAutomationGraph(VisualizerHost& host);
    static float sampleCurveTrack(const std::vector<PropertyKey>& keys,float atMs,float fallback);
    struct CurveGraphState {
        int layerId=-2,effectId=-2,property=-1;
        float start=0,span=10000,low=0,high=1;
        bool fit=true,dragging=false,marquee=false;
        int handle=-1,segment=-1;
        ImVec2 mouseStart{},screenMin{},screenMax{};
        std::vector<PropertyKey> before,clipboard;
        std::vector<int> moving;
        std::vector<KeyRef> selectionBefore;
    } m_curveGraph;
    // El rombo sobre el que se abrio el menu contextual: sus claves.
    KeyRef m_keyContext;
    bool   m_keyContextOpen = false;
    float m_keyContextRadiusMs=.5f;
    float m_timelineFocusMs=-1;
    bool keySelected(const KeyRef& ref) const;
    bool m_keyTimingOpen=false;
    float m_keyTimingOffset=0,m_keyTimingScale=1;
    bool retimeSelectedKeys(float offsetMs,float scale);
    void drawKeyTimingDialog();
    // Selecciona TODAS las claves de ese dueno en ese instante -un rombo son
    // todas las propiedades que coinciden ahi-. Con `add`, se suman o se
    // quitan si ya estaban.
    void selectKeysAt(int layerId, int effectId, float atMs, bool add);
    std::vector<KeyRef> keysAt(int layerId, int effectId, float atMs,float radiusMs=.5f) const;
    void deleteKey(const KeyRef& ref);
    void deleteSelectedKeys();
    void deleteAllKeysOf(int layerId, int effectId);
    int  keyCountOf(int layerId, int effectId) const;
    // LA CURVA ES LA QUE LLEGA. El dato vive en la clave de la que sale el
    // tramo; lo que se edita es el tramo que ENTRA en la clave elegida, que
    // es como lo piensa cualquiera. `shapedKeyIndex` dice que clave guarda
    // ese tramo: la anterior, o ella misma si es la primera y hay otra.
    static int shapedKeyIndex(int index, std::size_t count) {
        if (index > 0) return index - 1;
        return count > 1 ? 0 : -1;
    }
    void applyCurveToSelectedKeys(int easing, const std::array<float, 4>& curve);
    // Que toca una clave y cuanto vale, para ensenarlo: «X 352», «Blur 6.0».
    std::string describeKey(const KeyRef& ref) const;
    // La clave de efecto que guarda el tramo que entra en `atMs`, o nula.
    static EffectKeyframe* shapedEffectKey(std::vector<EffectKeyframe>& keys, int property, float atMs);
    // La seleccion sigue al rombo que se arrastra: nombra por instante, y el
    // instante acaba de cambiar.
    void retargetSelectedKeys(int layerId, int effectId, float fromMs, float toMs);
    // Un rombo de efecto mueve todas las propiedades que coinciden en ese
    // instante, igual que el rombo agregado de una capa.
    bool  m_effectKeyDragMaster = false;
    int   m_effectKeyDragLayer = -1;
    float m_effectKeyDragAtMs = 0.0f;
    bool  m_effectKeyDragLive = false;
    float m_effectKeyDragGrabMs = 0.0f;
    TimeEdit m_layerDrag = TimeEdit::None;
    float      m_layerDragGrabMs = 0.0f;   // desfase del raton dentro del clip
    float      m_layerDragOriginalStartMs = 0.0f;
    float      m_layerDragOriginalEndMs = 0.0f;
    float      m_effectDragGrabMs = 0.0f;  // lo mismo para la barra del efecto
    // Arrastre del cabezal. Vive fuera del dibujo porque el raton se sale de la
    // banda del tiempo constantemente mientras recorres, y el gesto no puede
    // cortarse por eso.
    bool       m_scrubbing = false;
    // Seleccion multiple: el cuadro de arrastre, Ctrl+clic, o clic sobre algo
    // que ya estaba dentro. `m_selected` sigue siendo la seleccion que manda
    // para el inspector -ahi solo cabe una cosa-; esta es la que responde a
    // los gestos que actuan sobre varias a la vez: las tijeras, el borrado, y
    // mover en grupo -en el tiempo desde el timeline, en X e Y desde el
    // lienzo-.
    //
    // POR IDENTIDAD, no por posicion. Mientras la seleccion moria en el mismo
    // gesto que la creaba, un indice valia; ahora sobrevive a clics y
    // arrastres, y un indice que sobrevive a un borrado apunta a otra cosa.
    std::vector<int>                 m_multiLayers;    // ids de capa
    std::vector<std::pair<int, int>> m_multiEffects;   // (id de capa o -1, id de efecto)
    std::vector<int> m_marqueeLayersBefore;
    std::vector<std::pair<int,int>> m_marqueeEffectsBefore;
    bool  m_marqueeActive = false;
    float m_marqueeFromX = 0.0f;
    float m_marqueeFromY = 0.0f;
    // El mismo cuadro, en el lienzo: arrastrar desde el vacio selecciona lo
    // que toque.
    bool   m_canvasMarqueeActive = false;
    ImVec2 m_canvasMarqueeFrom{0.0f, 0.0f};
    int        m_selectedMarker = -1;
    int        m_markerDrag = -1;
    float      m_timelineContextMs = 0.0f;
    std::array<char, 128> m_markerEditName{};
    // La onda es la referencia sobre la que se coloca todo, asi que tiene que
    // poder adaptarse: en una cancion densa una linea fina estorba y en una
    // suave no se ve nada. Cuatro formas cubren los casos reales sin convertir
    // esto en un editor de graficos.
    enum class WaveStyle { Mirror, Bars, Filled, Line };
    bool       m_waveVisible = true;
    WaveStyle  m_waveStyle = WaveStyle::Mirror;
    float      m_waveGain = 1.0f;      // amplitud dibujada, no del audio
    float      m_waveDetail = 1400.0f; // columnas de picos que se piden
    std::array<float, 3> m_waveColor{{0.32f, 0.69f, 0.86f}};
    bool m_videoProviderAttempted = false;
    std::filesystem::path m_videoProviderRoot;

    struct PostProcessState {
        std::vector<fx::CreativePass> creative;
        float blurPx = 0.0f;
        float grain = 0.0f;
        float grainSizePx = 1.0f;
        float timeSeconds = 0.0f;
        float brightness = 0.0f;
        float contrast = 1.0f;
        float saturation = 1.0f;
        std::array<float, 3> tint{{1.0f, 1.0f, 1.0f}};
        float tintMix = 0.0f;
        float vignette = 0.0f;
        float vignetteSoftness = 0.45f;
        float chromaticPx = 0.0f;
        float scanlines = 0.0f;
        float scanlineSizePx = 3.0f;
        float glitch = 0.0f;
        float glitchBands = 24.0f;
        float glitchTime = 0.0f;
        float pixelSize = 1.0f;
        // Normalizados (0..1 y el eje como 0/1/2), asi que NO se escalan con
        // `pixelScale` como el resto: un pliegue a la mitad del cuadro esta a
        // la mitad del cuadro tanto en la preview como al exportar.
        float mirrorAmount = 0.0f;
        float mirrorAxis = 0.0f;
        float mirrorCenter = 0.5f;
        float feedbackAmount = 0.0f;
        float feedbackZoom = 1.0f;
        float feedbackRotate = 0.0f;
        float feedbackHalfLife=0,feedbackDriftX=0,feedbackDriftY=0;
        // Se borra la estela: al saltar el cabezal arrastraria un manchon del
        // sitio del que vienes. Lo decide el visualizador porque es el unico
        // que sabe que el tiempo ha dado un salto; el renderer solo ve
        // fotogramas sueltos.
        bool feedbackReset = false;
        uint64_t feedbackKey=0,feedbackRevision=0;
        float feedbackAtMs=-1;
        bool preserveAlpha=false;
        // Cuanto de cada pieza va a cada eje. Los pares por defecto son lo
        // de siempre: 1/1 en las redondas, 1/0 en las que ya eran horizontales.
        float blurX = 1.0f, blurY = 1.0f;
        float chromaticX = 1.0f, chromaticY = 0.0f;
        float glitchX = 1.0f, glitchY = 0.0f;
        float pixelX = 1.0f, pixelY = 1.0f;
        float vignetteX = 1.0f, vignetteY = 1.0f;
        float scanlineH = 1.0f, scanlineV = 0.0f;
        float feedbackX = 1.0f, feedbackY = 1.0f;
        // Posicion de los patrones, en pixeles del LIENZO; se escalan con
        // `pixelScale` como el resto de medidas en pixeles.
        float pixelOffsetX = 0.0f, pixelOffsetY = 0.0f;
        float scanlineOffsetX = 0.0f, scanlineOffsetY = 0.0f;
        float vignetteCenterX = 0.0f, vignetteCenterY = 0.0f;
        bool active = false;
    };
    struct PostCallbackContext {
        std::shared_ptr<CompoundCacheDraw> compoundCache;
        GlRenderer* renderer = nullptr;
        PostProcessState state;
        int x = 0, y = 0, width = 0, height = 0;
        int viewportW = 0, viewportH = 0;
        bool isolated=false;
        int blendMode=0;
        bool* failed=nullptr;
        bool* captureValid=nullptr;
        viz::LayerMask mask;
    };
    // Lo que el bus Master le hace al ENCUADRE en un instante. Es el gemelo
    // de `masterPostProcess`: uno contesta que pasa con los pixeles y el otro
    // que pasa con la camara. Estaba metido dentro de la funcion de dibujo, y
    // por eso no habia forma de preguntarselo sin dibujar -ni de comprobar que
    // un cambio interno lo dejaba igual-.
    struct MasterTransform {
        float scale = 1.0f;
        float x = 0.0f, y = 0.0f;
        float rotation = 0.0f;
        float opacity = 1.0f;
        float glow = 0.0f;
    };
    MasterTransform masterTransform(VisualizerHost& host, float atMs);

    PostProcessState masterPostProcess(VisualizerHost& host, float atMs);
    PostProcessState effectsPostProcess(VisualizerHost& host,float atMs,const Effect* effects,size_t count);
    void drawEffectGenerators(VisualizerHost& host,ImDrawList* draw,const ImVec2& origin,float fit,float atMs,const Effect* effects,size_t count);
    void appendOrderedEffects(VisualizerHost& host,ImDrawList* draw,const ImVec2& origin,float fit,float atMs,
        const std::vector<Effect>& effects,int owner,ImVec2 pivot,int outputWidth,int outputHeight,
        std::vector<CanvasHit>* hits,CanvasSelection* selection);
    void configurePostContext(VisualizerHost& host,PostCallbackContext& context,const ImVec2& origin,float fit,int outputWidth,int outputHeight);
    fx::CreativePass creativePassFor(VisualizerHost& host,const Effect& effect,float atMs);
    bool appendEffectPostPasses(VisualizerHost& host,const Effect& effect,float atMs,std::vector<fx::CreativePass>& passes);
    void appendPostProcessCallback(VisualizerHost& host, ImDrawList* draw,
                                   const ImVec2& origin, float fit, float atMs,
                                   PostCallbackContext& context);
    static void postProcessDrawCallback(const ImDrawList*, const ImDrawCmd* command);
    static void beginLayerPostCallback(const ImDrawList*,const ImDrawCmd* command);
    void beginCompoundCache(ImDrawList*,PostCallbackContext&,bool eligible);
    void finishCompoundCache(ImDrawList*,PostCallbackContext&);
    static void beginCompoundCacheCallback(const ImDrawList*,const ImDrawCmd*);
    static void endCompoundCacheCallback(const ImDrawList*,const ImDrawCmd*);
    static void endLayerPostCallback(const ImDrawList*,const ImDrawCmd* command);
    static void endMaskCallback(const ImDrawList*,const ImDrawCmd* command);
    std::deque<PostCallbackContext> m_layerPostContexts;
    bool m_postprocessFailed=false;
    PostCallbackContext m_previewPostCallback;

    struct VideoRuntime;
    std::unique_ptr<VideoRuntime> m_video;
    struct BakeRuntime;
    std::shared_ptr<BakeRuntime> m_bakes;
    bool m_bakeRendering=false;
    void drawBakeControls(int);
    bool beginCompoundBake(int,double from,double to,int height,int fps);
    void stepCompoundBake(VisualizerHost&);
    bool drawBakedCompound(VisualizerHost&,ImDrawList*,int,const ImVec2&,float,float);
    void releaseBakes(GlRenderer*);
    std::string bakeIdentity(int)const;
};

}  // namespace fml
