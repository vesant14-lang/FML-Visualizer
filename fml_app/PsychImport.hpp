// fml_app — Panel del importador de personajes de Psych Engine.
//
// El nucleo -leer el JSON, resolver el atlas, contar fotogramas y emitir el
// <character> de Codename- vive en `fml_formats/PsychCharacter`. Aqui solo esta
// lo que hace falta para VERLO antes de escribir nada, que es justo donde este
// puente se rompe en silencio:
//
//   - una animacion cuyo prefijo no existe en el atlas se registra igual en el
//     motor y no dibuja NADA, sin error en ninguna parte. Por eso cada
//     animacion trae su recuento de fotogramas y las que no resuelven salen
//     marcadas y desactivadas, no ocultas.
//   - `anim` y `name` estan CRUZADOS entre los dos motores, asi que la tabla
//     ensena las dos columnas con su papel escrito.
//   - los offsets solo se pueden juzgar mirandolos: la vista previa dibuja el
//     rectangulo del atlas colocado como lo colocaria Flixel, en `x - offset`.
//
// La vista previa NO pasa por la VFS del proyecto: lee el PNG del mod de Psych
// alli donde este. Mirar un personaje ajeno no puede montar nada en el proyecto
// abierto ni ensuciar su indice.
#pragma once

#include "../fml_core/Diagnostics.hpp"
#include "ChartReferences.hpp"
#include "../fml_formats/PsychCharacter.hpp"
#include "../fml_formats/PsychStage.hpp"
#include "../fml_formats/PsychScriptDependencies.hpp"
#include "../fml_formats/PsychBehaviorPlan.hpp"
#include "../fml_formats/PsychScriptLibrary.hpp"
#include "../fml_formats/PsychScriptRelations.hpp"
#include "../fml_core/Timings.hpp"
#include "../fml_formats/AnimateAtlas.hpp"
#include "../fml_formats/SparrowAtlas.hpp"
#include "../fml_adapters/EngineCompatibility.hpp"

#include <functional>
#include <algorithm>
#include <memory>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fml {
namespace psych { namespace hx { struct Document; } }

// Una cancion de Psych lista para crearse como cancion de Codename. El panel
// decide QUE se trae; la app sabe COMO se escribe -createSong, SafeWriter,
// importAudio-, y por eso el plan viaja en vez del trabajo.
struct PsychSongPlan {
    std::string id;             // carpeta destino: songs/<id>
    std::string displayName;
    std::string stage;          // el que declara el chart de Psych
    // Como sale en el menu. En Psych lo declara la semana y en Codename la
    // cancion (`meta.json`), asi que aqui viaja con ella. Vacio = el de
    // repuesto del motor.
    std::string icon;
    std::string color;          // "#RRGGBB", si la semana lo traia
    // Dificultad -> ruta REAL del JSON de Psych. La primera es la que manda
    // para bpm, personajes y strumlines.
    std::vector<std::pair<std::string, std::string>> charts;
    std::string instPath;
    std::string voicesPath;
    std::string playerVoicesPath;
    std::string opponentVoicesPath;
    // Every difficulty can name a different song/audio in its Psych header.
    struct Audio {
        std::string difficulty, songPath, instPath, voicesPath, playerVoicesPath, opponentVoicesPath;
    };
    std::vector<Audio> audioByDifficulty;
    // Lo que el usuario decidio sustituir: `de` -> `a`, sobre el chart ya
    // convertido. Sin esto, una cancion importada nombra un stage o un
    // personaje que aqui no existe y falla en el juego, no aqui.
    struct Rename { std::string role, from, to, stageSongContext; };
    std::vector<Rename> renames;
    // Todo lo demas que la cancion ocupa en el mod de Psych: sus scripts y sus
    // modcharts (`data/<cancion>/*.lua|.hx`, `PlayState.hx:590-600`), el JSON y
    // el script de su stage, y los de sus eventos y tipos de nota. Nada de esto
    // se EJECUTA en Codename -son dos APIs distintas-, pero sin traerlo el
    // porteo empieza buscando archivos por el disco. Pares (origen, destino
    // relativo dentro de la carpeta que no se ejecuta).
    std::vector<std::pair<std::string, std::string>> carryOn;
    // Lo que SI va a su sitio de verdad, no a la carpeta de consulta: hoy los
    // shaders, que Codename lee de `shaders/<clave>.frag` igual que Psych
    // (`Paths.hx:70,73`), asi que el archivo vale tal cual. Pares (origen,
    // ruta virtual del proyecto).
    std::vector<std::pair<std::string, std::string>> copyAsIs;
    // Lo GENERADO, que no es lo mismo que lo copiado: ruta virtual ->
    // contenido. No tiene origen en el disco, asi que no se puede comparar con
    // el, y por eso no cabe en `copyAsIs`. Hoy es la HUD.
    std::vector<std::pair<std::string, std::string>> generated;
    std::vector<std::pair<std::string, std::string>> noteTypeRenames;
    std::string bundleManifest;
    std::vector<std::string> bundleWarnings;
    // Intentar traducir los `.lua` a HScript al traerlos. Es una traduccion,
    // no un milagro: lo que la tabla no conoce sale marcado en el propio .hx
    // para que se mire, y el .lua original viaja igual al lado.
    bool translateLua = false;
    // ACTIVAR: los scripts del mod, traducidos sobre la capa de
    // compatibilidad (`songs/fml-psych-compat.hx`), se instalan en su sitio
    // ejecutable de Codename con sus pendientes visibles (DESIGN §58). Es lo
    // que hace que una cancion importada FUNCIONE y no solo exista.
    bool activate = false;
    bool cosmeticOnly = false;
    bool connectLibrary = false;
    std::vector<psychlib::Entry> libraryMatches;
    std::map<std::string, std::string> librarySources; // key -> verified original Lua
    bool includeGlobals = true;     // los scripts generales del mod tambien
    bool compatVerbose = false;     // [FML] hook/pending en la consola del juego
    bool windowReal = false;        // efectos de ventana de verdad (decision del usuario)
    std::string psychSongName;      // SONG.song, para los globales con rama por cancion
    std::vector<psych::ScriptDependency> dependencies;  // lo que collectBundle encontro
    // Donde anota sus fases la instalacion (la del importador que la pide).
    fml::Timings* timings = nullptr;
    std::shared_ptr<const psych::hx::Document> haxeSource;
    std::string haxeSourcePath;
    bool installHaxeEvents = false;
    bool translateXml = false;
    bool installTranslatedXml = false;
    int xmlDurationUnit = 0; // steps, beats, seconds, milliseconds; explicit UI choice
    struct BehaviorBinding { std::string source, difficulty; };
    std::vector<BehaviorBinding> manualBehavior;
    // La carpeta del mod, para poder traer de ahi los personajes que el chart
    // nombre y el proyecto no tenga.
    std::string modRoot;
    bool        bringMissingCharacters = true;
};

// Lo unico que el panel necesita de la app. Todo lo que toca proyecto, dialogos
// u OpenGL entra por aqui: asi el panel se puede leer entero sin main.cpp.
struct PsychImportHost {
    std::function<void()> chooseJson;            // dialogo: el JSON del personaje
    std::function<void()> chooseModFolder;       // dialogo: la carpeta del mod
    std::function<void()> chooseEngineAssets;    // dialogo: assets/ del motor
    std::function<void()> chooseHaxeSource;      // optional source file, never executed
    std::function<void()> chooseBehaviorFile;
    std::function<void()> chooseXmlDestination;  // dialogo: guardar el XML fuera

    // Sube una hoja BGRA como textura de vista previa y devuelve su id, o 0.
    std::function<unsigned int(const std::string& key, const unsigned char* bgra,
                               int width, int height)> uploadSheet;
    // La textura que hay AHORA bajo esa clave, o 0 si ya no esta.
    //
    // Se pregunta cada frame y nunca se guarda el id: el renderer desaloja por
    // presupuesto de VRAM (`evictUntilFits`) y las texturas de este panel son
    // las primeras candidatas, porque no las usa la escena. Un id guardado de
    // un frame anterior apunta a una textura BORRADA: se dibuja basura y
    // termina llevandose la ventana por delante.
    std::function<unsigned int(const std::string& key)> sheetTexture;

    // Lo que el proyecto tiene, para poder ofrecer un reemplazo a lo que un
    // chart importado pide y aqui no esta.
    std::function<std::vector<std::string>()> projectStageIds;
    std::function<std::vector<std::string>()> projectCharacterIds;

    std::function<bool()>        projectWritable;  // hay mod abierto y escribible
    std::function<std::string()> projectLabel;     // como se llama ese destino
    // Existe en el proyecto MONTADO: puede venir del juego base o de otro mod.
    std::function<bool(const std::string& virtualPath)> projectHasFile;
    psychlib::Read projectReadText;
    // Para dejar constancia de lo que el importador DECIDE. Sin esto, una
    // negativa suya -"no hay nada marcado", "ya hay una pregunta abierta",
    // "faltan dependencias"- no aparece en ningun registro, y desde fuera se
    // ve como un boton que no hace nada.
    std::function<void(const std::string& category, const std::string& name,
                       const std::vector<std::pair<std::string, std::string>>& fields)>
        trace;
    // Existe en la capa donde se escribe. Es distinto y la diferencia manda:
    // pisar un archivo del propio mod destruye trabajo, mientras que escribir
    // encima de uno del juego base es lo que hace un mod -un override- y es
    // reversible quitando el mod.
    std::function<bool(const std::string& virtualPath)> projectWouldOverwrite;

    // Escribe un archivo del proyecto por SafeWriter -copia de seguridad y
    // escritura atomica- y lo publica en la VFS. `bytes` puede ser binario.
    std::function<bool(const std::string& virtualPath, const std::string& bytes,
                       const std::string& detail, std::string& error)> writeProjectFile;

    // Publica en el indice el personaje recien escrito. Devuelve false si
    // despues de reindexar no aparece: un personaje importado que no sale en el
    // explorador es justo el fallo que este panel existe para no tener.
    std::function<bool(const std::string& virtualPath, const std::string& id,
                       std::string& error)> registerCharacter;

    // Crea la cancion en el proyecto: meta.json, un chart por dificultad y el
    // audio. Devuelve false y deja el motivo en `report`.
    std::function<bool(const PsychSongPlan& plan, std::string& report)> installSong;

    std::function<void(const std::string& status)> setStatus;
    std::function<void()> assetsChanged;
};

// Que hacer con un atlas o un icono que YA existe debajo con ese nombre.
//
// El personaje se escribe bajo su id, que es suyo, pero su atlas y su icono
// viven en un nombre COMPARTIDO: `images/icons/bf.png` es el icono de todo lo
// que declare `icon="bf"`. Las tres salidas son legitimas y ninguna se puede
// adivinar por el usuario.
enum class AssetConflictChoice {
    Replace = 0,   // sustituir el que hay: repinta a quien lo use
    Rename  = 1,   // traerlo con nombre propio y apuntar ahi el personaje
    Reuse   = 2,   // no traerlo: el personaje usa el que ya estaba
};

// Ask is a preference, never an output scope. DataOnly is the safe choice
// until the user confirms; choosing it does not remove an existing HUD.
enum class SongHudMode { Ask, General, PerSong, DataOnly };
enum class SongBehaviorMode { Cosmetic, Store, Connect };

class PsychImport {
public:
    void invalidateCompatibilityReview() { if(!m_songWriteActive) {m_songAsk=false; m_songWriteQueue.clear();} }
    void open()        { m_open = true; }
    // 0 personajes, 1 canciones, 2 iconos. Lo usa `--psych-tab`, que existe
    // para poder mirar -y capturar- una pestana sin llegar a ella con el raton.
    void openTab(int tab) { m_open = true; m_tab = tab; m_tabRequest = tab; }
    bool isOpen() const { return m_open; }
    void draw(PsychImportHost& host);

    bool loaded() const { return m_loaded; }
    // Lo que dijo la ultima importacion, palabra por palabra.
    const std::string& result() const { return m_result; }
    // Importa sin pasar por el boton. Existe por lo mismo que `--export-vslice`:
    // una accion que solo se dispara desde un menu es una accion que en la
    // practica no se prueba.
    bool installNow(PsychImportHost& host) { return installIntoProject(host); }
    // Para la linea de ordenes: marca TODO lo que la pestana encontro y lo
    // importa. Una accion que solo se dispara desde un menu es una accion que
    // en la practica no se prueba, y estas dos escriben en el proyecto.
    void setTranslateLua(bool on) { m_scriptTranslateLua = on; }
    bool installTabNow(PsychImportHost& host, int tab);
    // The interactive two-step song workflow, also exercised without a window.
    // Request never writes while there are unresolved dependencies.
    void requestSongImport(PsychImportHost& host, const std::vector<std::string>& songs);
    bool songImportNeedsDecision() const { return m_songAsk; }
    // Una importacion de canciones escribiendo en pasos (ver stepSongWrite).
    bool songWriteInProgress() const { return m_songWriteActive; }
    // Un paso de la importacion en curso; la ventana da uno por fotograma.
    // Falso cuando ya termino.
    bool advanceSongWrite(PsychImportHost& host);
    void setSongHudMode(SongHudMode mode) { m_songHudMode = mode; }
    void setAskSongScripts(bool ask) { m_songAskScripts = ask; }
    void setIncludeGlobalScripts(bool include) { m_songIncludeGlobalScripts=include; }
    void setActivateScripts(bool on) { m_songBehavior = on ? SongBehaviorMode::Connect : SongBehaviorMode::Store; }
    void setSongBehaviorMode(SongBehaviorMode mode) { m_songBehavior = mode; }
    void setConnectLibrary(bool on) { if (m_songAsk) { m_songConnectLibrary = on; if (!on) m_songLibraryChosen.clear(); } }
    // Like the library permission: only for the request that is open, never
    // inherited by the next one.
    void setNativeCutscenes(bool on) { if (m_songAsk) m_songNativeCutscenes = on; }
    bool setLibraryScriptConnection(const std::string& key, bool on) {
        if (!m_songAsk) return false;
        const auto found=std::find_if(m_songLibraryMatches.begin(),m_songLibraryMatches.end(),
            [&](const psychlib::Entry& entry) { return entry.key==key; });
        if (found==m_songLibraryMatches.end()) return false;
        if (m_songConnectLibrary)
            for (const auto& entry:m_songLibraryMatches) m_songLibraryChosen.insert(entry.original);
        m_songConnectLibrary=false;
        if (on) m_songLibraryChosen.insert(found->original);
        else m_songLibraryChosen.erase(found->original);
        return true;
    }
    void setPrepareScriptBridge(bool on) { m_scriptBridge = on; }
    std::size_t songLibraryMatchCount() const { return m_songLibraryMatches.size(); }
    void setWindowReal(bool on) { m_songWindowReal = on; }
    void setCompatVerbose(bool on) { m_songCompatVerbose = on; }
    const std::string& songScriptReview() const { return m_songScriptReview; }
    // Las fases de la ultima importacion de canciones, en milisegundos.
    const fml::Timings& importTimings() const { return m_importTimings; }
    void setCustomNoteMode(int mode) { m_songCustomNotes = mode >= 0 && mode <= 2 ? mode : 0; }
    SongHudMode songHudMode() const { return m_songHudMode; }
    SongHudMode songHudChoice() const { return m_songHudChoice; }
    void setSongHudChoice(SongHudMode mode) {
        if (m_songAsk && mode != SongHudMode::Ask) m_songHudChoice = mode;
    }
    // Cuantas canciones siguen marcadas. El boton de importar se apaga con
    // cero, asi que perder la marca sin escribir nada deja la pestana muerta.
    std::size_t markedSongCount() const { return markedSongs().size(); }
    const std::vector<ChartReference>& songImportReferences() const { return m_songRefs; }
    bool confirmSongImport(PsychImportHost& host, bool progressive = false);
    void cancelSongImport();
    void allowPartialStages(bool allow) { m_stageAllowPartial = allow; }
    const std::string& tabReport(int tab) const;
    bool scanned() const { return !m_modFolder.empty(); }
    // Headless/read-only corpus audit; same scanners used by the import UI.
    std::string auditSource();

    // Trae UN personaje por su ruta, sin pasar por el panel. Lo usa el
    // importador de charts: cuando un chart pide un personaje que el proyecto
    // no tiene, lo suyo es ofrecer traerlo, no mandarte a otra ventana.
    // Trae UN escenario desde su `stages/<id>.json`: lo convierte, se lleva sus
    // imagenes y deja su script al lado. Publico porque lo usa tambien la
    // pregunta de «esto falta» del editor de charts.
    bool importStageFile(PsychImportHost& host, const std::string& jsonPath,
                         std::string& report, std::string* importedId = nullptr,
                         const std::string& songName = {});
    bool importCharacterFile(PsychImportHost& host, const std::string& jsonPath,
                             std::string& report, std::string* importedId = nullptr);

    // Entran desde el hilo principal cuando el dialogo devuelve una ruta.
    void loadCharacter(const std::string& jsonPath);
    // Lista todos los personajes de un mod de Psych. Es la forma en que se
    // importa de verdad: un mod trae decenas y elegirlos de uno en uno por
    // nombre de archivo obliga a saber de antemano cual es cual.
    void scanMod(const std::string& folder);
    // El diagnostico de estructura, como texto: lo que la ventana ensena,
    // para la linea de ordenes y las reglas.
    std::string layoutReport();
    // Y en numeros: lo que las reglas del corpus comparan mod a mod.
    struct LayoutStats {
        int songs = 0, charts = 0;
        int characters = 0, charactersFoundByName = 0;
        int stages = 0, stagesFoundByName = 0, stagesReconstructed = 0;
        // Compilados en el motor, y de donde salieron sus piezas.
        int stagesCompiled = 0, stagesFromExecutable = 0, stagesFromFolder = 0, stagesUnrecovered = 0;
        int citedStages = 0, citedCharacters = 0;
        int missingStages = 0, missingCharacters = 0;      // sin archivo y no del juego base
        int baseGameStages = 0, baseGameCharacters = 0;    // los trae el motor
        int xmlModcharts = 0, xmlComplete = 0;             // reconocidos / convertibles enteros
        int discoveries = 0, problems = 0, notes = 0;
        std::vector<std::string> missingStageNames, reconstructedStages;
        // El comportamiento, con la capa: lo que se activaria al importar
        // cada cancion del mod (PsychBehaviorPlan sobre su bundle).
        int scripts = 0;              // .lua/.hx encontrados en los bundles
        int activeScripts = 0;        // los que se instalan activos
        int approximateScripts = 0;   // activos con alguna aproximacion dicha
        int conservedScripts = 0, detectedCompiled = 0, blockedScripts = 0;
        int pendingCalls = 0;
        std::vector<std::string> pendingNames;   // sin repetir
        int hooks = 0;                // hooks de Codename definidos (sin repetir por cancion)
        int customEvents = 0, customNotes = 0;
        int songsWithBehavior = 0;
    };
    LayoutStats layoutStats();
    // Las cuentas del comportamiento por separado: recorren los bundles de
    // todas las canciones y traducen, asi que tardan mas que el resto.
    void behaviorStats(LayoutStats& stats);
    // El plan de una cancion (por su id de Psych), sin escribir nada.
    psychplan::Plan behaviorPlan(const std::string& songId);
    std::vector<std::string> songIds() const {
        std::vector<std::string> ids;
        for (const ModSong& song : m_songs) ids.push_back(song.id);
        return ids;
    }
    void setEngineAssets(const std::string& folder);
    void setHaxeSource(const std::string& file);
    // Tests/portable hosts can isolate persisted source associations.
    void setSourceConfigDirectory(const std::string& path) { m_sourceConfigDirectory = path; }
    void adoptBehaviorFile(const std::string& file);
    bool addBehaviorFile(const std::string& song, const std::string& difficulty,
                         const std::string& file, std::string& report);
    void saveXmlTo(const std::string& path);

private:
    // Un personaje del mod, tal y como aparece en la lista. Solo lo barato:
    // el JSON y donde cae su atlas. Los fotogramas y la miniatura se hacen
    // despues, y solo mientras la lista se esta mirando.
    struct ModCharacter {
        std::string  id;
        std::string  jsonPath;
        std::string  modRoot;
        std::string  problem;        // por que no se pudo leer
        // Lo encontro el diagnostico por nombre, fuera de characters/.
        bool         foundByName = false;
        std::string  spriteAtlas;
        std::string  icon;
        std::string  atlasPath;      // el PNG, para agrupar el trabajo
        std::string  atlasXmlPath;
        int          anims = 0;
        bool         atlasFound = false;
        bool         animateAtlas = false;
        // Reposo: `danceLeft` si el personaje baila a dos tiempos y `idle` si
        // no (`Character.hx:437` y `:364-374`), y si no, la primera que dibuje.
        std::string  idleName;         // el nombre logico, para decirlo
        std::string  idlePrefix;       // el prefijo del atlas, para dibujarlo
        // Todas las animaciones, en orden y con la de reposo delante. Un
        // personaje cuya animacion de reposo no esta en el atlas no tiene por
        // que quedarse sin cara: se dibuja la primera que SI resuelva, y se
        // dice cual es.
        std::vector<std::pair<std::string, std::string>> animations;
        bool         idleIsFallback = false;
        int          idleFrames = -1;   // -1 sin comprobar
        bool         thumbnailDone = false;
        std::string  thumbKey;      // la clave, NO el id: ver `sheetTexture`
        int          thumbW = 0, thumbH = 0;
        // Los pixeles ya recortados y reducidos. El renderer desaloja texturas
        // por VRAM y la escena del juego se dibuja ANTES que este panel, asi
        // que una miniatura vista hace un frame es carne de desalojo. Con los
        // pixeles aqui, recuperarla es UNA SUBIDA y no volver a decodificar un
        // PNG de 4K: eso es lo que hacia que la lista parpadeara en orden y que
        // la pestana de personajes fuera a tirones.
        std::vector<unsigned char> thumbPixels;
        bool         take = false;
    };

    // Una cancion del mod. Igual que con los personajes, el escaneo solo hace
    // lo barato -que ficheros hay- y los datos del chart se leen despues, uno
    // por frame, mientras la lista se mira.
    struct ModSong {
        std::string id;
        std::string displayName;
        std::string problem;
        // Dificultad -> ruta del JSON. `normal` es el que no lleva sufijo
        // (`Difficulty.hx:14-20`).
        std::vector<std::pair<std::string, std::string>> charts;
        bool        detailsDone = false;
        float       bpm = 0.0f;
        int         notes = 0;
        std::string stage;
        std::string player, opponent, girlfriend;
        // Lo que piden TODAS las dificultades, anotado al reconocer cada
        // chart: una cancion puede citar un stage solo en la dificil.
        std::vector<std::string> stages, characters;
        std::string instPath, voicesPath;
        std::string playerVoicesPath, opponentVoicesPath;
        bool        hasEvents = false;   // events.json al lado
        std::string sourceDir;           // donde se encontro, para poder decirlo
        // Lo que la cancion ocupa ademas del chart y el audio.
        std::vector<std::string> scripts;      // data/<cancion>/*.lua|*.hx
        std::vector<std::string> eventNames;   // para traer custom_events/
        std::vector<std::string> noteTypes;    // para traer custom_notetypes/
        // El icono y el color con los que la cancion sale en el menu. En Psych
        // no los declara la cancion: los declara la SEMANA, en
        // `weeks/<semana>.json` -> `songs: [[nombre, icono, [r,g,b]], ...]`
        // (`WeekData.hx:45`). En Codename son de la cancion (`meta.json`:
        // `icon` y `color`, `ChartData.hx:32-33`), asi que se traen aqui.
        std::string icon;        // lo que declara la semana, si alguna la lista
        std::string iconChoice;  // lo que se va a escribir: se puede cambiar
        std::string color;       // "#RRGGBB" de la semana, si lo trae
        bool        take = false;
    };

    // Un icono del mod. Psych los guarda como `images/icons/<x>.png` y, en las
    // versiones viejas, `icon-<x>.png`; Codename acepta el primero
    // (`HealthIcon.hx:136`), asi que el segundo se trae renombrado.
    //
    // La hoja lleva varios cuadros en fila y el motor deduce cuantos por la
    // proporcion: `iconAmt = round(ancho / alto)` (`HealthIcon.hx:169`). La
    // miniatura ensena el primero, que es el que se ve en la barra de vida.
    struct ModIcon {
        std::string  id;        // como se llamara aqui, ya sin `icon-`
        std::string  sourceName;
        std::string  path;
        int          width = 0, height = 0;
        int          frames = 0;
        bool         thumbnailDone = false;
        std::string  thumbKey;
        int          thumbW = 0, thumbH = 0;
        std::vector<unsigned char> thumbPixels;   // ver ModCharacter::thumbPixels
        bool         take = false;
    };

    // Un stage del mod. De los 159 stages de Psych que hay en disco NINGUNO
    // trae `objects`: son anteriores al editor de stages de 0.7 y lo que se ve
    // lo monta su `.lua`. Por eso la lista dice, por cada uno, si trae objetos
    // o solo el esqueleto, y si su script viaja al lado.
    struct ModStage {
        struct Context { std::string song, player, label; };
        std::vector<Context> contexts;
        int context = 0;
        std::string id;
        std::string jsonPath;
        std::string modRoot;
        std::string problem;
        std::string scriptPath;   // su .lua/.hx, si lo tiene
        // Lo encontro el diagnostico por nombre, fuera de stages/.
        bool        foundByName = false;
        // Sin archivo: entra reconstruido (por el ejecutable o por su carpeta).
        bool        reconstructed = false;
        // Compilado en el motor: el JSON solo trae zoom y marcas (o no hay
        // JSON) y no hay .lua ni .hx. Su decorado esta en el codigo.
        bool        compiled = false;
        // De donde salieron sus piezas si se reconstruyo ("ejecutable",
        // "carpeta") y la prueba, tal como las dio loadStage.
        std::string reconstruction, reconstructionNote;
        int         objects = 0;
        int         sprites = 0;
        bool        hasObjects = false;
        bool        detailsDone = false;
        float       zoom = 0.0f;
        int         warnings = 0;
        bool        take = false;
    };

    // Un script o un shader del mod. Se listan juntos porque comparten destino
    // y comparten motivo: Codename no ejecuta Lua (`Script.hx:243`) y un shader
    // de Psych es GLSL suelto que hay que volver a declarar.
    struct ModScript {
        std::string name;      // como se llama, con su carpeta relativa
        std::string path;
        std::string kind;      // "lua" | "hx" | "frag" | "vert"
        std::string group;     // scripts, custom_events, stages, shaders, <cancion>
        std::size_t bytes = 0;
        bool        take = false;
        int         importChoice = 0;
    };

    // Un grupo del lote: «todo el HUD», «todos los menus», «todo el sonido».
    // El lote es la unica parte del importador que puede cambiar el proyecto de
    // arriba abajo, asi que cada grupo dice cuanto ocupa y -sobre todo- cuantos
    // de sus archivos PISARIAN algo que ya existe en este mod.
    struct ModBatchGroup {
        std::string key;      // identificador estable, no se traduce
        std::string label;    // lo que se lee en pantalla
        std::string note;     // que va a pasar con esto, dicho sin adornos
        int         files = 0;
        std::size_t bytes = 0;
        int         collisions = 0;
        bool        converts = false;   // pasa por un conversor, no es copia
        bool        take = false;       // SIEMPRE apagado al empezar
        // Copias directas: origen real -> ruta virtual del proyecto. Los grupos
        // que convierten no la usan: su trabajo lo hacen los importadores.
        std::vector<std::pair<std::string, std::string>> items;
    };

    void resolveAtlas();          // atlas + recuento, con lo elegido ahora
    void buildPreviewSheet(PsychImportHost& host);
    void drawShape();
    void drawCharacter();
    void drawAtlas(PsychImportHost& host);
    void drawAnimations();
    void drawPreview(PsychImportHost& host);
    void drawModGallery(PsychImportHost& host);
    // Una miniatura por frame como mucho, y en orden de atlas para que los
    // personajes que comparten hoja la decodifiquen una sola vez.
    void pumpThumbnails(PsychImportHost& host);
    // Pide la miniatura de una tarjeta que se esta VIENDO. Solo se decodifica
    // lo que se mira: un mod trae decenas de hojas de 4K y decodificarlas todas
    // porque estan en la lista es pagar por lo que nadie ha mirado.
    void requestThumbnail(std::size_t index);
    void importSelected(PsychImportHost& host);
    void scanSongs(const std::string& root);
    void scanIcons(const std::string& root);
    void scanStages(const std::string& root);
    // Las semanas: de ahi salen el icono y el color de cada cancion.
    void scanWeeks(const std::string& root);
    void scanBatch(const std::string& root);
    void drawBatchList(PsychImportHost& host);
    void runBatch(PsychImportHost& host);
    void scanScripts(const std::string& root);
    void drawStageList(PsychImportHost& host);
    // --- el diagnostico de estructura ---
    // Que carpetas mira el importador y que hay en cada una; que citan las
    // canciones sin definicion; lo que se encuentra por NOMBRE en cualquier
    // raiz entra en las listas; y los archivos de las canciones que no son de
    // ningun formato conocido, con lo que traen dentro.
    struct LayoutLine { std::string text; int level = 0; };   // 0 dato, 1 aviso, 2 problema
    struct ModLayout {
        bool done = false;
        std::vector<LayoutLine> lines;
        std::string text;               // el informe plano, para copiar
        int foundStages = 0, foundCharacters = 0;
        LayoutStats stats;
        // Todos los stages que el mod conoce (archivos y citas de los charts):
        // las anclas con las que se lee el ejecutable del motor.
        std::vector<std::string> stageLabels;
    };
    ModLayout m_layout;
    void diagnoseLayout();
    void drawLayoutDiagnostic();
    // Donde esta la definicion de un stage o personaje citado, si el
    // diagnostico la encontro fuera de las carpetas del motor. Vacio si no.
    std::string locateDefinition(const std::string& role, const std::string& name) const;
    void drawStagePreview(PsychImportHost& host);
    void drawScriptList(PsychImportHost& host);
    void pumpStageDetails();
    void importSelectedStages(PsychImportHost& host);
    void importSelectedScripts(PsychImportHost& host);
    void drawIconList(PsychImportHost& host);
    void pumpIconThumbnails(PsychImportHost& host);
    void requestIconThumbnail(std::size_t index);
    void importSelectedIcons(PsychImportHost& host);
    void drawSongList(PsychImportHost& host);
    void drawBehaviorSources(PsychImportHost& host);
    std::string m_behaviorSong, m_behaviorDifficulty, m_behaviorPendingSong, m_behaviorPendingDifficulty;
    std::string m_behaviorReport;
    std::map<std::string,std::vector<PsychSongPlan::BehaviorBinding>> m_manualBehavior;
    // Un chart por frame: leer y convertir el de una cancion larga no es gratis
    // y en rafaga se nota en la ventana.
    void pumpSongDetails();
    void importSelectedSongs(PsychImportHost& host, bool progressive = false);
    void writeSelectedSongs(PsychImportHost& host);
    void startSongWrite();
    void beginSongWrite();
    bool stepSongWrite(PsychImportHost& host);
    void finishSongWrite(PsychImportHost& host);
    bool writeOneSong(PsychImportHost& host, ModSong& song);
    void drawSongWriteProgress(PsychImportHost& host);
    // Junta lo que falta de todas las marcadas. Devuelve cuantas cosas faltan.
    int  collectSongReferences(PsychImportHost& host);
    // Aparta las canciones sin dependencias resueltas y devuelve
    // cuantas quedan instalables.
    int  blockSongsWithUnmetReferences();
    int  requireInstalledStages(PsychImportHost& host);
    // Lo que estaba marcado, para poder devolverlo. `blockSongsWithUnmetReferences`
    // desmarca lo que aparta, y eso esta bien cuando se va a escribir -asi
    // `writeSelectedSongs` las salta- pero NO cuando no se escribe nada: ahi
    // deja al usuario con cero canciones marcadas, el boton apagado y sin
    // forma de reintentar.
    std::vector<std::string> markedSongs() const;
    void restoreMarkedSongs(const std::vector<std::string>& marked);
    // La HUD de una cancion, leida de sus scripts. Devuelve lo que se genero.
    std::vector<std::pair<std::string, std::string>> planSongHud(const ModSong& song,
                                                                 bool hasGeneralLayer,
                                                                 std::string& report);
    void drawSongQuestion(PsychImportHost& host);
    void collectSongScriptReview(PsychImportHost& host);
    void drawSongBehaviorOptions();
    void drawInstall(PsychImportHost& host);
    bool installIntoProject(PsychImportHost& host);
    // El trabajo de escribir un personaje, sin estado del panel: lo comparten
    // el boton de uno y la importacion de los marcados de la lista.
    bool installOne(PsychImportHost& host, const UniversalCharacter& character,
                    const PsychAtlasResolution& atlas, const std::vector<char>& take,
                    const std::string& id, const std::string& modRoot,
                    const std::string& vocalsFile, std::size_t unknownFields,
                    std::string& report);
    // Cuantas animaciones viajan y cuantas se quedan fuera.
    int  takenCount() const;

    bool        m_open = false;
    std::string m_error;    // por que no se pudo leer el fichero
    std::string m_result;   // que hizo la ultima importacion

    std::string m_jsonPath, m_id, m_modRoot, m_engineAssets;
    std::shared_ptr<const psych::hx::Document> m_haxeSource;
    std::string m_haxeSourcePath, m_haxeSourceError;
    std::string m_sourceConfigDirectory;
    bool m_stageContextsReady = false;
    void ensureStageContexts();
    std::string stageContext(const std::string& id);
    bool m_haxeEnabled = false, m_haxeInstallEvents = false;
    void invalidateStageDetails();
    std::string m_previewFitKey;
    Vec2 m_previewFitMin, m_previewFitMax;
    float m_previewZoom = 1.0f;
    Vec2 m_previewPan;
    bool        m_loaded = false;

    PsychCharacterImport m_import;
    PsychAtlasResolution m_atlas;
    SparrowAtlas         m_sheet;
    bool                 m_sheetParsed = false;
    // Atlas de Adobe Animate. No es una tabla de rectangulos: los nombres de
    // animacion son NOMBRES DE SIMBOLO y cada fotograma se aplana a una lista
    // de sprites con matriz. Sin esto, un personaje de Animate se importaba a
    // ciegas: ni se veia ni se sabia que animaciones existian de verdad.
    AnimateAtlas         m_animate;
    bool                 m_animateParsed = false;
    std::vector<int>     m_animateFrames;   // fotogramas por animacion
    int                  m_resolvedAnims = 0;
    std::vector<std::string> m_atlasProblems;   // del parser del Sparrow

    // Por animacion, los indices de `m_sheet.frames` que le tocan, ya con
    // `indices` aplicado. Es lo que dibuja la vista previa y lo que confirma el
    // recuento de la tabla.
    std::vector<std::vector<size_t>> m_frames;
    std::vector<char>                m_take;

    // Vista previa. La hoja entera se sube UNA vez y cada fotograma se recorta
    // con UV: cortarla en texturas sueltas multiplicaria la memoria por nada.
    std::string  m_sheetKey;
    bool         m_sheetUploaded = false;
    int          m_sheetW = 0, m_sheetH = 0;
    std::string  m_previewProblem;
    int          m_previewAnim = -1;
    float        m_clock = 0.0f;
    bool         m_playing = true;
    // Repetir la animacion AQUI, aunque el personaje diga `loop=false`. Es de la
    // vista previa, no del personaje: un `sing` dura seis fotogramas y verlo una
    // vez no sirve para juzgar nada. Lo que hace el juego se sigue diciendo.
    bool         m_previewLoop = true;
    bool         m_applyOffset = true;
    // `flipX = (flip_x != isPlayer)` (`Character.hx:192`): el volteo EFECTIVO
    // depende del lado que ocupe, asi que se puede mirar de los dos modos.
    bool         m_playerSide = false;
    int          m_frame = 0;

    char m_destId[96] = "";
    // Que hacer con cada uno cuando choca. Por defecto se traen con nombre
    // propio: es lo unico que no cambia nada de lo que ya tenias.
    AssetConflictChoice m_atlasChoice = AssetConflictChoice::Rename;
    AssetConflictChoice m_iconChoice  = AssetConflictChoice::Rename;
    AssetConflictChoice m_stageChoice = AssetConflictChoice::Rename;
    bool m_stageAllowPartial = false;

    // --- la lista del mod ---
    std::string               m_modFolder;        // lo que eligio el usuario
    std::vector<EngineVersionDetection> m_engineVersions;
    std::string m_readProfileOverride;
    bool sourceSplitVocals() const {
        const auto* release=findEngineRelease(!m_readProfileOverride.empty()?m_readProfileOverride:
            (m_engineVersions.size()==1?m_engineVersions.front().releaseId:std::string()));
        return !release || release->splitVocals;
    }
    std::string               m_charactersDir;    // donde estaban los JSON
    std::string               m_modProblem;
    std::vector<ModCharacter> m_mod;
    std::vector<std::size_t>  m_thumbQueue;       // pendientes, en orden de atlas
    // Una sola hoja decodificada a la vez: un mod repite el mismo atlas en
    // muchos personajes, y decodificarlo una vez por personaje seria pagar
    // decenas de veces el mismo PNG de 4K.
    std::string                m_decodedPath;
    std::vector<unsigned char> m_decoded;
    int                        m_decodedW = 0, m_decodedH = 0;
    std::string                m_batchReport;

    // --- las canciones del mismo mod ---
    std::vector<ModSong>      m_songs;
    std::vector<std::size_t>  m_songQueue;    // pendientes de leer sus datos
    std::string               m_songsDir;
    std::string               m_songReport;
    // Cancion -> por que quedo fuera. Una cancion bloqueada por una dependencia
    // que no se pudo traer no desaparece del informe: se dice cual y por que.
    std::vector<std::pair<std::string, std::string>> m_songBlocked;
    char                      m_songFilter[64] = "";
    // Lo que piden las canciones marcadas y este proyecto no tiene. Se pregunta
    // ANTES de escribir nada: importar una cancion que nombra a un personaje
    // que no esta deja el fallo para el juego, lejos de aqui.
    std::vector<ChartReference> m_songRefs;
    bool                        m_songAsk = false;
    SongHudMode m_songHudMode = SongHudMode::Ask;
    SongHudMode m_songHudChoice = SongHudMode::DataOnly;
    int m_songCustomNotes = 0; // none, cosmetics, supported mechanics
    bool m_songAskScripts = true;
    bool m_songIncludeGlobalScripts = true;
    std::string m_songScriptReview;
    SongBehaviorMode m_songBehavior = SongBehaviorMode::Store;
    bool m_songNativeCutscenes = false;
    bool m_songConnectLibrary = false;
    std::vector<psychlib::Entry> m_songLibraryMatches;
    std::set<std::string> m_songLibraryChosen;
    fml::Timings m_importTimings;
    std::vector<std::size_t> m_songWriteQueue;
    std::size_t m_songWriteAt = 0;
    int m_songWriteDone = 0, m_songWriteFailed = 0;
    bool m_songWriteActive = false;
    bool m_songWriteFirstFrame = false;
    std::unique_ptr<psych::SourceIndexSession> m_songWriteSession;
    // Escenarios que la pregunta ya trajo convertidos: su JSON crudo no vuelve
    // a viajar dentro del bundle de la cancion.
    std::vector<std::string>  m_songStagesBrought;
    std::vector<ModBatchGroup> m_batch;
    std::string                m_batchProblem;
    std::string                m_lotReport;
    bool                       m_lotAsk = false;      // el aviso, antes de nada
    bool                       m_lotUnderstood = false;
    AssetConflictChoice        m_lotChoice = AssetConflictChoice::Reuse;
    std::vector<ModStage>     m_stages;
    int m_selectedStage = -1;
    std::string m_stagePreviewPath;
    PsychStageImport m_stagePreview;
    struct StagePreviewImage {
        std::string source, key, problem;
        std::vector<unsigned char> pixels;
        int width = 0, height = 0;
        int textureWidth = 0, textureHeight = 0;
        bool loaded = false;
        SparrowAtlas atlas;
    };
    std::map<std::string, StagePreviewImage> m_stagePreviewImages;
    std::string m_stagePreviewProblem;
    std::vector<std::size_t>  m_stageQueue;
    std::string               m_stageReport;
    std::vector<ModScript>    m_scripts;
    std::string               m_scriptReport;
    bool                      m_scriptTranslateLua = false;
    bool                      m_scriptBridge = false;
    psychlib::RelationReview  m_scriptRelationReview;
    bool                      m_scriptRelationReviewReady = false;
    std::vector<ModIcon>      m_icons;
    int m_selectedIcon = -1;
    std::vector<std::size_t>  m_iconQueue;
    std::string               m_iconsDir;
    std::string               m_iconReport;
    // 0 personajes, 1 canciones, 2 iconos, 3 escenarios, 4 scripts y shaders,
    // 5 el lote entero.
    // El mod elegido es el mismo para todas: preguntarlo una vez por pestana
    // seria hacer trabajar al usuario por como esta partido nuestro codigo.
    int                       m_tab = 0;
    // Pedir una pestana no basta con guardar el numero: la barra de ImGui
    // decide cual esta activa en cada frame y pisaria el valor. Esto vive hasta
    // que la barra lo atiende una vez.
    int                       m_tabRequest = -1;
    // Un chart nombra a sus personajes. Si estan en el mismo mod, traerlos de
    // paso es lo que casi siempre se quiere; se pregunta, no se impone.
    bool                      m_songBringCharacters = true;
    // Apagado por defecto: traducir es una ayuda al porteo, no algo que deba
    // pasar sin que lo pidas.
    bool                      m_songTranslateLua = false;
    // Activacion de la capa: independiente de conservar los originales.
    bool                      m_songWindowReal = false;
    bool                      m_songCompatVerbose = false;
    // Marcadas: un modchart XML que se puede convertir entero se instala.
    // Apagadas, el mod «no importaba el modchart» y nadie sabia por que.
    bool                      m_songTranslateXml = true;
    bool                      m_songInstallXml = true;
    int                       m_songXmlDurationUnit = 0;
};

}  // namespace fml
