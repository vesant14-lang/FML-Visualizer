// fml_adapters — Crear y modificar canciones de Codename Engine.
//
// La referencia no es la intuicion: es el propio editor del motor.
//   `editors/charter/SongCreationScreen.hx`  — que se pregunta al crear
//   `editors/charter/CharterSelection.hx:82` — que archivos se escriben
//   `editors/charter/ChartCreationScreen.hx` — strumlines por defecto
//   `backend/assets/Paths.hx:92`             — como se localiza el audio
//
// Tres cosas medidas ahi que cambian el diseño del importador:
//
//   1. El audio se guarda SIEMPRE como `Inst<sufijo>.ogg` / `Voices<sufijo>.ogg`.
//      El nombre original se descarta. Por eso «musica.ogg» pasa a «Inst.ogg»:
//      no es una comodidad nuestra, es lo unico que el motor va a buscar.
//
//   2. `Paths.inst`/`Paths.voices` clavan la extension a `Flags.SOUND_EXT`, que
//      en escritorio es "ogg". Un .wav dentro de `song/` NO se encuentra jamas,
//      aunque el motor sepa reproducir wav en otros sitios. Aceptar un .wav ahi
//      seria mentirle al usuario, asi que se rechaza y se explica por que.
//
//   3. Existe variante por dificultad: `Inst-hard.ogg` gana sobre `Inst.ogg`.
//      El importador lo soporta porque si no, la unica via es renombrar a mano.
#pragma once

#include "../fml_core/Chart.hpp"
#include "../fml_core/Diagnostics.hpp"
#include "../fml_core/Model.hpp"
#include "../fml_formats/SongMeta.hpp"
#include "../fml_io/AudioImport.hpp"
#include "../fml_io/SafeWrite.hpp"
#include "../fml_io/Vfs.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace fml {

enum class AudioRole {
    Instrumental,
    Voices,
    VoicesPlayer,     // CORPUS §18: Codename tambien parte las voces
    VoicesOpponent,
};

const char* toString(AudioRole role);
const char* displayName(AudioRole role);

// Nombre de archivo final, sin carpeta. `difficulty` vacio = pista comun.
std::string audioFileName(AudioRole role, const SongMeta& meta,
                          const std::string& difficulty = {});

struct AudioImportPlan {
    bool        accepted = false;
    std::string reason;      // por que NO se acepta, en claro y accionable
    std::string warning;     // se acepta, pero conviene saberlo

    std::string           destVirtual;   // songs/<id>/song/Inst.ogg
    std::filesystem::path destReal;      // ruta absoluta en la raiz de escritura
    bool                  overwrites = false;

    AudioProbe probe;
};

// Decide sin tocar el disco. Separar el plan de la ejecucion es lo que permite
// enseñar el dialogo de confirmacion con datos reales antes de escribir nada.
AudioImportPlan planAudioImport(const Vfs& vfs, const std::string& songId,
                                const SongMeta& meta, AudioRole role,
                                const std::filesystem::path& source,
                                const std::string& difficulty = {});

// Copia el archivo al destino del plan. Pasa por SafeWriter, asi que si ya
// habia un Inst.ogg queda respaldado y la operacion aparece en el historial.
bool importAudio(SafeWriter& writer, const AudioImportPlan& plan,
                 const std::filesystem::path& source, DiagnosticSink& sink);

// ---------------------------------------------------------------------------
// Que sale en Freeplay
// ---------------------------------------------------------------------------
//
// Leido de `FreeplayState.hx:527-543`: la lista sale de
// `data/config/freeplaySonglist.txt` -o del `data/freeplaySonglist.txt` viejo,
// que el motor acepta avisando de que esta obsoleto-, y **si ese fichero no
// existe el motor ensena TODAS las carpetas de `songs/`**. El formato es una
// linea por cancion; `CoolUtil.coolTextFile` (`:530-534`) recorta espacios y se
// salta las lineas vacias y las que empiezan por `#`.
//
// Esa ultima regla es la que importa: esconder una cancion cuando no hay lista
// obliga a CREARLA con todas las demas, o se esconderian todas menos ella.
struct FreeplayListing {
    bool                     listExists = false;
    std::string              virtualPath;   // el fichero que manda
    std::vector<std::string> songs;         // en su orden, sin comentarios
};

FreeplayListing readFreeplayList(const Vfs& vfs);
bool isInFreeplay(const FreeplayListing& listing, const std::string& songId);

// Mete o saca la cancion de Freeplay. `allSongs` son los ids de todas las
// canciones del proyecto, necesarios para poder crear la lista sin esconder de
// paso lo que nadie pidio esconder. `note`, si se pasa, recibe en claro lo que
// hubo que hacer.
// `vfs` NO es const a proposito: despues de escribir hay que publicarlo, o el
// proyecto sigue leyendo la lista vieja y la casilla parece no hacer nada.
bool setFreeplayVisible(Vfs& vfs, SafeWriter& writer,
                        const std::string& songId, bool visible,
                        const std::vector<std::string>& allSongs,
                        DiagnosticSink& sink, std::string* note = nullptr);

// ---------------------------------------------------------------------------
// Canciones nuevas
// ---------------------------------------------------------------------------

struct NewSongRequest {
    std::string id;              // nombre de carpeta: songs/<id>/
    std::string displayName;
    float       bpm             = codename_defaults::kBpm;
    double         beatsPerMeasure = codename_defaults::kBeatsPerMeasure;
    int         stepsPerBeat    = codename_defaults::kStepsPerBeat;
    std::string icon            = codename_defaults::kHealthIcon;
    std::string color           = codename_defaults::kColor;
    bool        coopAllowed         = codename_defaults::kCoopAllowed;
    bool        opponentModeAllowed = codename_defaults::kOpponentMode;
    bool        needsVoices         = true;

    // Cadenas libres (CORPUS §19). Vacio = no se crea ningun chart todavia.
    std::vector<std::string> difficulties;

    std::string stage       = codename_defaults::kStage;
    float       scrollSpeed = codename_defaults::kScrollSpeed;

    // Vacio = las tres de `ChartCreationScreen` (dad / bf / gf).
    std::vector<ChartStrumLine> strumLines;

    // Charts ya existentes que el usuario aporta, por dificultad. Si una
    // dificultad tiene texto aqui, se escribe eso en vez de un chart vacio.
    std::vector<std::pair<std::string, std::string>> providedCharts;
};

// Las tres strumlines por defecto de `ChartCreationScreen.hx`.
std::vector<ChartStrumLine> defaultStrumLines();

// Comprueba todo lo que puede fallar ANTES de crear nada: id vacio, caracteres
// que Windows no admite en carpetas, la cancion ya existe, dificultades
// repetidas o vacias. Lista vacia = se puede crear.
std::vector<std::string> validateNewSong(const Vfs& vfs, const NewSongRequest& req);

struct CreateSongResult {
    bool                     ok = false;
    std::string              songFolderVirtual;   // songs/<id>
    std::filesystem::path    songFolderReal;
    std::vector<std::string> filesWritten;
};

CreateSongResult createSong(const Vfs& vfs, SafeWriter& writer,
                            const NewSongRequest& req, DiagnosticSink& sink);

// Texto de un chart vacio con las strumlines pedidas.
std::string buildEmptyChart(const NewSongRequest& req);

// ---------------------------------------------------------------------------
// Importar un chart que el usuario ya tiene
// ---------------------------------------------------------------------------

struct ChartImportReport {
    bool        accepted = false;
    std::string reason;

    std::string format;       // "codename-native" | "legacy"
    int         notes = 0;
    int         events = 0;
    int         strumLineCount = 0;
    float       bpm = 0.0f;
    std::string stage;
    std::vector<std::string> characters;

    // Cosas que no impiden importar pero que el usuario debe saber: BPM que no
    // coincide con el meta, stage inexistente, personajes que no estan en el mod.
    std::vector<std::string> warnings;

    std::string normalizedText;   // exactamente lo que se escribiria
};

// Valida un chart aportado sin escribirlo. `vfs` se usa para comprobar que el
// stage y los personajes que menciona existen de verdad en el mod.
ChartImportReport validateChartImport(const Vfs& vfs, const std::string& text,
                                      const std::string& songId,
                                      const std::string& difficulty,
                                      const SongMeta& meta);

// Escribe un chart (nuevo o importado) en songs/<id>/charts/<dificultad>.json y
// actualiza meta.json si hacia falta declarar la dificultad.
bool saveChartFile(const Vfs& vfs, SafeWriter& writer, const std::string& songId,
                   const std::string& difficulty, const std::string& chartText,
                   SongMeta& meta, DiagnosticSink& sink);

// Guarda meta.json conservando lo que no se toca.
bool saveSongMetaFile(const Vfs& vfs, SafeWriter& writer, const std::string& songId,
                      const SongMeta& meta, DiagnosticSink& sink);

// ---------------------------------------------------------------------------
// Voces partidas por personaje
// ---------------------------------------------------------------------------
//
// Codename admite las dos formas y NO son intercambiables:
//
//   una pista   `Voices.ogg`  — la carga `PlayState` para la cancion entera
//   dos pistas  `Voices-Player.ogg` / `Voices-Opponent.ogg` — cada strumline
//               carga la suya declarando `vocalsSuffix` (`StrumLine.hx:118`)
//
// La asimetria que hay que respetar, y que es la fuente de fallos aqui:
//
//   `PlayState.hx:1126`  comprueba `Assets.exists` antes de cargar  -> falta = silencio
//   `StrumLine.hx:118`   NO comprueba nada                          -> falta = revienta
//
// Por eso el sufijo se escribe SOLO en las strumlines cuyo archivo ya esta en
// disco. Nunca al reves.
//
// Marca `vocalsSuffix` en las strumlines de tipo jugador (1) y rival (0) de
// TODOS los charts de la cancion, segun que pistas existan.
bool applyVocalSuffixes(const Vfs& vfs, SafeWriter& writer, const std::string& songId,
                        bool hasPlayerTrack, bool hasOpponentTrack, DiagnosticSink& sink);

// Estado de las voces de una cancion que ya existe, para poder ofrecer el
// cambio a voces partidas sabiendo lo que va a pasar.
struct VocalLayout {
    bool hasCommon   = false;   // songs/<id>/song/Voices.ogg
    bool hasPlayer   = false;   // Voices-Player.ogg
    bool hasOpponent = false;   // Voices-Opponent.ogg
    bool needsVoices = true;    // lo que dice meta.json

    // Charts que declaran ya algun vocalsSuffix, y charts en formato legacy
    // (sin strumLines), que NO pueden usar voces partidas.
    int chartsWithSuffix = 0;
    int chartsNative     = 0;
    int chartsLegacy     = 0;

    // `Voices.ogg` presente + needsVoices true + alguna pista partida = el
    // motor reproduce LAS DOS (PlayState.hx:1053) y la voz se oye duplicada.
    bool wouldDoubleUp = false;
};

VocalLayout inspectVocals(const Vfs& vfs, const SongEntry& song, const SongMeta& meta);

// Pasa una cancion existente a voces partidas: escribe los `vocalsSuffix` que
// correspondan y apaga `needsVoices` para que la pista comun deje de sonar
// encima. No borra `Voices.ogg`: se queda por si quieres volver atras.
bool enableSplitVocals(const Vfs& vfs, SafeWriter& writer, const SongEntry& song,
                       SongMeta& meta, DiagnosticSink& sink);

// Y la vuelta atras: quita los sufijos y reactiva la pista comun.
bool disableSplitVocals(const Vfs& vfs, SafeWriter& writer, const SongEntry& song,
                        SongMeta& meta, DiagnosticSink& sink);

// ---------------------------------------------------------------------------
// Renombrar y borrar canciones enteras
// ---------------------------------------------------------------------------
//
// El nombre de una cancion NO vive solo en el nombre de su carpeta. Hay dos
// sitios mas que lo guardan, y olvidarse de cualquiera la hace desaparecer del
// juego sin ningun error:
//
//   `data/weeks/weeks/*.xml`          `<song>Bopeebo</song>` — la semana la pide por nombre
//   `data/config/freeplaySonglist.txt` una lista de nombres, uno por linea
//
// Lo segundo es lo traicionero: `FreeplayState.hx:529-538` — **si ese archivo
// existe, SUSTITUYE al escaneo de la carpeta `songs/`**. O sea que puedes tener
// la carpeta perfecta y la cancion no salir en Freeplay porque su nombre no
// esta en el .txt.

struct SongReference {
    std::string virtualPath;
    std::string kind;      // "semana" | "lista de freeplay"
    int         line = -1; // 1-indexado, para poder enseñarlo
    std::string text;      // la linea tal cual
};

// Todo lo que menciona a esta cancion fuera de su propia carpeta.
std::vector<SongReference> findSongReferences(const Vfs& vfs, const std::string& songId);

struct SongOp {
    bool                     ok = false;
    std::string              error;
    std::vector<std::string> touched;
};

// Lista vacia = se puede. Avisa tambien si la cancion es del juego base y no
// del mod, porque entonces la operacion toca contenido que no es tuyo.
std::vector<std::string> validateSongRename(const Vfs& vfs, const SongEntry& song,
                                            const std::string& to);

// La carpeta se mueve con `fs::rename`: es atomico e instantaneo, y no puede
// perder datos (a diferencia de copiar 50 MB de .ogg y borrar el original). Las
// referencias si se editan por contenido, asi que esas van por SafeWriter y
// quedan respaldadas.
SongOp renameSong(const Vfs& vfs, SafeWriter& writer, const SongEntry& song,
                  const std::string& to, bool updateReferences, DiagnosticSink& sink);

// Aqui SI se borra, asi que va archivo por archivo con copia previa: se puede
// revertir desde el historial.
SongOp deleteSong(const Vfs& vfs, SafeWriter& writer, const SongEntry& song,
                  bool updateReferences, DiagnosticSink& sink);

// ---------------------------------------------------------------------------
// Renombrar y borrar dificultades
// ---------------------------------------------------------------------------
//
// Una dificultad no es solo `charts/<nombre>.json`. Arrastra hasta tres cosas
// mas, y olvidarse de cualquiera deja el mod medio roto:
//
//   `songs/<id>/meta-<dif>.json`      metadatos propios de esa dificultad
//                                     (Chart.hx:108 los busca antes que meta.json)
//   `songs/<id>/song/Inst-<dif>.ogg`  variante de audio por dificultad
//   `songs/<id>/song/Voices-<dif>.ogg`   (Paths.hx:99 los prefiere sobre los comunes)
//   `meta.json` -> `difficulties`     si la lista esta declarada
//
// Renombrar a mano el .json y dejarse el `Inst-hard.ogg` significa que la
// dificultad nueva suena con la pista comun sin que nadie te avise.

struct DifficultyOp {
    bool                     ok = false;
    std::string              error;
    std::vector<std::string> touched;   // rutas virtuales afectadas, para poder enseñarlas
};

// Comprueba antes de tocar nada. Lista vacia = se puede.
std::vector<std::string> validateDifficultyRename(const Vfs& vfs, const SongEntry& song,
                                                  const std::string& from,
                                                  const std::string& to);

DifficultyOp renameDifficulty(const Vfs& vfs, SafeWriter& writer, const SongEntry& song,
                              SongMeta& meta, const std::string& from,
                              const std::string& to, DiagnosticSink& sink);

// Borra la dificultad y todo lo que cuelga de ella. Todo pasa por SafeWriter,
// asi que queda copia y aparece en el historial: se puede revertir.
DifficultyOp deleteDifficulty(const Vfs& vfs, SafeWriter& writer, const SongEntry& song,
                              SongMeta& meta, const std::string& difficulty,
                              DiagnosticSink& sink);

// ---------------------------------------------------------------------------
// Dejar una pista vacia
// ---------------------------------------------------------------------------
//
// «Sin voces» no se consigue metiendo un .ogg de silencio: se consigue quitando
// el archivo y diciendoselo al motor. Pero quitar el archivo a secas deja dos
// cabos sueltos, y los dos se ven en el juego, no aqui:
//
//   `meta.json` -> `needsVoices`  si no queda ninguna voz, hay que apagarlo o
//                                 el motor busca una pista que ya no existe
//   `vocalsSuffix` de cada strumline  `StrumLine.hx:118` carga la pista del
//                                 sufijo SIN comprobar que exista -> revienta
//
// Por eso esto no es un `remove()`: borra, recalcula que voces quedan y deja
// coherentes las dos cosas de arriba en la misma operacion.
//
// El instrumental NO se puede dejar vacio: `Paths.hx:92` lo carga siempre y no
// hay ninguna bandera equivalente a `needsVoices` para decir que no esta. Una
// cancion sin Inst.ogg no es una cancion sin instrumental, es una cancion rota,
// asi que se rechaza con su motivo en vez de dejarla a medias.
struct ClearTrackOp {
    bool                     ok = false;
    std::string              error;
    std::vector<std::string> touched;
    bool turnedOffNeedsVoices = false;   // se apago needsVoices en meta.json
    bool clearedSuffixes      = false;   // se quitaron vocalsSuffix huerfanos
};

// `track` es el nombre del archivo sin extension, tal como aparece en
// `SongEntry::audioTracks` ("Voices", "Voices-Player", "Voices-hard"...).
ClearTrackOp clearSongTrack(const Vfs& vfs, SafeWriter& writer, const SongEntry& song,
                            SongMeta& meta, const std::string& track,
                            DiagnosticSink& sink);

// ---------------------------------------------------------------------------
// Dejar una pista SIN SONAR, sin tocar el archivo
// ---------------------------------------------------------------------------
//
// Que una pista no suene y que la pista no exista son cosas distintas, y el
// motor las distingue. Para dejar de oir una voz no hay que borrar nada: basta
// decirle al motor que no la cargue.
//
//   `Voices.ogg`            -> `needsVoices: false` en meta.json
//                              (PlayState.hx:1126 ni siquiera la busca)
//   `Voices-Player.ogg`     -> quitar el `vocalsSuffix` de esa strumline
//   `Voices-Opponent.ogg`      (StrumLine.hx:118 deja de cargarla)
//
// El .ogg se queda donde estaba, asi que volver atras es reactivarlo, no
// recuperar un archivo. Y como solo se escribe meta.json o los charts, funciona
// aunque el audio viva en una capa de solo lectura: el cambio se guarda como
// override en la carpeta del mod, que es como Codename espera que un mod cambie
// algo del juego base.
struct MuteTrackOp {
    bool                     ok = false;
    std::string              error;
    std::string              detail;          // que cambio exactamente
    std::vector<std::string> touched;
    bool                     alreadySilent = false;   // no habia nada que hacer
};

MuteTrackOp muteSongTrack(const Vfs& vfs, SafeWriter& writer, const SongEntry& song,
                          SongMeta& meta, const std::string& track,
                          DiagnosticSink& sink);

// true si esa pista es el instrumental (y por tanto no se puede vaciar). La UI
// la usa para poder desactivar la opcion en vez de ofrecerla y luego negarla.
bool isInstrumentalTrack(const std::string& track);

// ---------------------------------------------------------------------------
// Canciones de las que solo existe el master (fancharts)
// ---------------------------------------------------------------------------
//
// Caso real: quieres chartear una cancion que nunca salio o que viene de un mod
// cancelado, y lo unico que hay es la mezcla final. La pones de instrumental y
// queda el hueco de las voces.
//
// La respuesta NO es fabricar un .ogg silencioso. `PlayState.hx:1126` dice:
//
//     if (SONG.meta.needsVoices && Assets.exists(vocalsPath))
//         vocals = FlxG.sound.load(vocalsPath);
//     else
//         vocals = new FlxSound();      // sonido vacio, sin archivo
//
// O sea que el motor ya trata ese hueco. Con `needsVoices: false` la cancion
// funciona con una sola pista y nadie tiene que crear nada.
//
// La excepcion, y por eso esto devuelve un diagnostico en vez de un bool: si
// alguna strumline declara `vocalsSuffix`, `StrumLine.hx:118` carga esa pista
// SIN comprobar que exista. Ahi si hace falta un archivo, y hay que decirlo.
struct MissingVocalsAdvice {
    bool        needsVoicesAlreadyFalse = false;
    bool        hasInstrumental = false;
    bool        hasAnyVocals    = false;
    // Strumlines que piden una pista propia por sufijo y se la van a encontrar
    // ausente. Estas si revientan.
    std::vector<std::string> strumLinesWithSuffix;
    std::string summary;
};

MissingVocalsAdvice adviseMissingVocals(const Vfs& vfs, const SongEntry& song,
                                        const SongMeta& meta,
                                        const std::string& chartText);

// ---------------------------------------------------------------------------
// Quien canta esta cancion
// ---------------------------------------------------------------------------
//
// Cambiar el personaje de una cancion es lo primero que hace cualquiera que
// monta un mod sobre el juego base, y hoy obliga a editar el JSON a mano.
//
// Los dos formatos guardan esto en sitios distintos y NO son intercambiables:
//   nativo de Codename -> strumLines[i].characters, una lista por linea
//   legacy de FNF      -> song.player1 / player2 / gfVersion, tres cadenas
// Por eso no se puede exponer un unico "personaje 1, 2, 3": se lee lo que hay y
// se escribe en el mismo sitio de donde salio.
struct SongCharacterSlots {
    bool nativeFormat = false;

    // Formato nativo: una entrada por strumline, con su tipo y posicion para
    // poder etiquetarlas en la UI ("rival", "jugador", "girlfriend", ...).
    struct Line {
        int                      type = 0;
        std::string              position;
        std::vector<std::string> characters;
    };
    std::vector<Line> lines;

    // Formato legacy.
    std::string player1, player2, gfVersion;
};

SongCharacterSlots readSongCharacters(const std::string& chartText);

// ---------------------------------------------------------------------------
// Dificultad nueva a partir de las que ya hay
// ---------------------------------------------------------------------------
//
// Una dificultad nueva de una cancion que ya existe NO parte de cero: comparte
// stage, personajes, strumlines, velocidad y tipos de nota con las demas.
// Generar un chart por defecto obliga a reconfigurar todo eso a mano y es la
// forma mas facil de que `hard` acabe con otro rival que `normal`.
//
// Se hace por splice sobre el chart de origen: se vacian las notas y se deja
// TODO lo demas intacto, incluidos campos que no entendemos.
std::string buildChartFromExisting(const std::string& sourceChartText, bool keepEvents);

// ---------------------------------------------------------------------------
// Guardar lo que se chartea
// ---------------------------------------------------------------------------

// Escribe notas y eventos al chart nativo por rango de bytes. Todo lo que no
// sean esos dos arreglos queda byte a byte como estaba.
std::string writeChartNotesAndEvents(const std::string& chartText,
                                     const UniversalChart& chart);

// Guardado completo del editor nativo. Si solo cambiaron notas/eventos usa el
// splice byte-a-byte anterior. Si cambio la estructura/configuracion de las
// strumlines, reconstruye el documento manteniendo claves y campos custom.
std::string writeCodenameChart(const std::string& chartText,
                               const UniversalChart& chart);

// Escribe exclusivamente los eventos marcados como globales en events.json.
// `eventsText` puede estar vacio cuando el archivo todavia no existe.
std::string writeCodenameEventsFile(const std::string& eventsText,
                                    const UniversalChart& chart);

// Corrige el defecto de las primeras versiones de FML: se copiaban al JSON
// las etiquetas visuales DAD/BOYFRIEND/GIRLFRIEND. El editor de Codename las
// muestra asi, pero al guardar las convierte a minusculas porque Stage usa una
// tabla sensible a mayusculas. Solo sustituye esos tres literales y conserva el
// resto del chart byte a byte.
std::string fixCodenamePositionCase(const std::string& chartText,
                                    int* changes = nullptr);

// Un chart legacy no tiene `strumLines`: las notas viven dentro de secciones y
// quien las canta sale de cruzar la direccion con `mustHitSection`. Editarlo en
// su sitio significa reconstruir esa estructura a cada nota, con la regla de
// volteo metida por medio. Se convierte al formato nativo, que es el que
// escribe el propio charter de Codename, y se avisa de que el archivo cambia
// entero (hay copia de seguridad).
std::string convertLegacyToNative(const UniversalChart& chart);

// Devuelve el chart con los personajes cambiados y TODO lo demas intacto:
// notas, eventos, campos que no entendemos, finales de linea.
std::string writeSongCharacters(const std::string& chartText,
                                const SongCharacterSlots& slots);

}  // namespace fml
