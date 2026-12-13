// fml_formats — Exportacion de personajes a V-Slice (juego base moderno).
//
// Esto NO es una preview de V-Slice: es interoperabilidad, la mitad entregable
// de «multi-motor» que fija DESIGN §51. Traduce lo que FML ya modela de un
// personaje de Codename al `CharacterData` del juego base y dice, con nombre,
// que parte no viaja.
//
// El esquema esta verificado contra la fuente en disco, no supuesto:
// `Funkin-0.8.6/source/funkin/data/character/CharacterData.hx`
//   CHARACTER_DATA_VERSION      = '1.0.2'
//   CHARACTER_DATA_VERSION_RULE = '1.0.x'
#pragma once

#include "../fml_core/Model.hpp"
#include "../fml_core/Chart.hpp"
#include "../fml_core/Diagnostics.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace fml {

class Vfs;

// Version del formato que emite este exportador. Se escribe en el JSON y se
// comprueba en el check: si el juego base sube de familia, el fallo tiene que
// ser ruidoso y no un personaje que el juego rechaza en silencio.
extern const char* const kVSliceCharacterDataVersion;

// Por que un fichero esta en el paquete. Es el vocabulario del informe, y es el
// mismo que usan los informes de script: describe la relacion, no una nota.
enum class VSliceFileRole {
    Required,     // sin esto el personaje no funciona
    Optional,     // extras: icono de freeplay, sonidos
    Shared,       // tambien lo usa otro elemento del mod de origen
    Report,       // el informe de compatibilidad que acompana al paquete
};

const char* toString(VSliceFileRole role);

struct VSliceExportFile {
    std::string    path;             // ruta DENTRO del paquete
    std::string    text;             // contenido, si es texto generado
    std::string    copyFromVirtual;  // ruta virtual a copiar, si es binario
    // ...o ruta REAL de disco, cuando el recurso no vive dentro del mod. Un
    // Inst importado con el dialogo de Windows no esta indexado en la VFS, y
    // sin esto la exportacion moria con «no se pudo leer C:\...» justo en el
    // caso que mas sentido tiene: audio propio que todavia no es del mod.
    std::string    copyFromReal;
    VSliceFileRole role = VSliceFileRole::Required;
};

// Lo que no viaja. Se separa de los avisos porque no es un detalle de la
// conversion: es comportamiento que el personaje pierde, y quien lo exporta
// tiene que verlo antes de escribir nada.
struct VSliceUnsupported {
    std::string subject;   // que se pierde
    std::string reason;    // por que no tiene traduccion
};

struct VSliceCharacterPackage {
    std::string modId;
    std::string characterId;
    std::string displayName;
    std::string assetPath;     // relativo a images/, sin extension
    std::string iconId;

    std::vector<VSliceExportFile>  files;
    std::vector<std::string>       warnings;
    std::vector<VSliceUnsupported> unsupported;
};

// Origen del paquete. Se pasan las rutas resueltas en vez del adaptador para
// que `fml_formats` no dependa de `fml_adapters`.
struct VSliceCharacterSource {
    const UniversalCharacter* character = nullptr;
    std::string imageVirtualPath;   // images/characters/<x>.png
    std::string atlasVirtualPath;   // .xml o .txt; vacio si no hay
    std::string spritemapJsonVirtualPath; // Animate: JSON del PNG correspondiente
    std::vector<std::string> animatePageVirtualPaths;
    std::string iconVirtualPath;    // images/icons/<x>.png; vacio si no hay
    std::string displayName;        // nombre visible; vacio = el id
    std::string characterId;        // id destino; vacio = el id de origen
    std::string modId;              // id del mod destino
    std::string assetNamespace;     // ruta de recursos; vacio = characters/<id>
};

// Construye el paquete completo. No escribe nada: el destino se elige despues.
Result<VSliceCharacterPackage> buildVSliceCharacterPackage(
    const VSliceCharacterSource& source, DiagnosticSink& sink);

// Versiones de los formatos de cancion, verificadas en
// `funkin/data/song/SongData.hx` del juego base 0.8.6.
extern const char* const kVSliceSongMetadataVersion;   // 2.2.4, regla 2.2.x
extern const char* const kVSliceSongChartVersion;      // 2.0.0, regla 2.0.x

struct VSliceSongSource {
    const UniversalChart* chart = nullptr;
    std::string songId;            // vacio = el del chart
    std::string displayName;       // vacio = el songId
    std::string artist;
    std::string charter;
    // Dificultad DESTINO.
    //
    // Comprobado en 0.8.6: una dificultad con nombre propio SI aparece en
    // Freeplay. `SongRegistry.listAllDifficulties` recorre las canciones y se
    // queda con los nombres que declaren, y `Song.listDifficulties` devuelve
    // `playData.difficulties` tal cual -solo filtra por visibilidad, no contra
    // una lista fija-. Lo unico que hacen `easy/normal/hard/erect/nightmare` es
    // ordenarse primero; el resto va detras, alfabeticamente.
    //
    // Se sigue eligiendo al exportar porque la de origen puede no querer decir
    // lo mismo en el juego base, no porque no se pueda.
    std::string difficulty;        // vacio = "normal"
    std::string stageId;           // vacio = el del chart
    // `true` cuando el stage viaja DENTRO del paquete. Sin esto no se puede
    // decidir nada sobre el nombre del stage: uno que viaja se registra al
    // instalar y vale cualquiera, y uno que no viaja tiene que existir ya en
    // ese Funkin o la cancion no arranca.
    bool        stageTravels = false;
    std::string instVirtualPath;   // audio, si se resolvio
    std::string voicesVirtualPath;
    std::string modId;

    // --- lo que Freeplay ensena de la cancion -------------------------------
    // Coleccion. V-Slice llena Freeplay recorriendo NIVELES, asi que una
    // «coleccion» es un nivel: `collectionId` es el fichero y `collectionName`
    // el rotulo visible (`LevelData.capsule.name`). Vacio = un nivel propio
    // por cancion, que es lo que se hacia hasta ahora.
    std::string collectionId;
    std::string collectionName;
    // `playData.ratings` de esta dificultad. El juego LO LEE
    // (`Song.hx:332` -> `difficulty.difficultyRating`) pero en 0.8.6 todavia no
    // lo dibuja: la capsula tiene el sprite comentado y llama a
    // `updateDifficultyRating(FlxG.random.int(0, 20))`. Se escribe porque es
    // metadato real que se conserva, no porque vaya a verse hoy.
    int rating = 0;
    // `playData.album`. Vacio = sin album, que es el valor por defecto.
    std::string albumId;
    // `playData.stickerPack`. Vacio = los que herede del personaje.
    std::string stickerPack;
    // Vista previa de Freeplay, en MILISEGUNDOS de la cancion. Se convierte a
    // fraccion al escribir, que es lo que el juego exige; hace falta la
    // duracion para poder dividir.
    double previewStartMs = 0.0;
    double previewEndMs = 0.0;
    double songLengthMs = 0.0;
    // Icono pixelado de Freeplay ya montado: PNG + XML Sparrow. V-Slice lo
    // busca en `images/freeplay/icons/<personaje>pixel` y exige dentro los
    // prefijos `idle0`, `confirm0` y `confirm-hold0`.
    std::string freeplayIconImagePath;
    std::string freeplayIconAtlasPath;
    std::string freeplayIconCharacter;   // vacio = el jugador del chart
    // Sprite de la dificultad, para el menu de historia. `StoryMenuState.hx`
    // busca `images/storymenu/difficulties/<dificultad>.png` y, SI existe un
    // `.xml` al lado, lo carga como Sparrow y reproduce `idle0` a 24 FPS en
    // bucle -eso es lo que hace animado a `nightmare`-. Sin el XML es una
    // imagen quieta; sin ninguno de los dos, el juego no dibuja nada para esa
    // dificultad.
    std::string difficultySpriteImagePath;
    std::string difficultySpriteAtlasPath;

    // --- stickers y album propios ---------------------------------------------
    //
    // `stickerPack` y `albumId` a secas son REFERENCIAS: apuntan a algo que ya
    // tiene que existir en el juego de destino, y si no existe no pasa nada
    // visible -no hay error, simplemente no se usa-. Con imagenes aqui, en
    // cambio, el pack y el album SE CREAN dentro del paquete.
    //
    //   data/stickerpacks/<id>.json  {version, name, artist, stickers: [claves]}
    //   cada clave la resuelve `StickerSprite` con `loadTexture`, o sea
    //   `images/<clave>.png`.
    std::vector<std::string> stickerImagePaths;
    std::string stickerPackName;
    std::string stickerPackArtist;
    //   data/albums/<id>.json  {version, name, artists, albumArtAsset,
    //                           albumTitleAsset}
    //   `AlbumRoll.hx:95` hace `Paths.image(getAlbumArtAssetKey())`, asi que la
    //   clave es una ruta de imagen sin extension.
    std::string albumArtPath;
    std::string albumTitlePath;
    std::string albumName;
    std::string albumArtist;

    // --- voces partidas e instrumentales alternativos -------------------------
    //
    // V-Slice busca las voces como `Voices-<personaje><-variacion>.ogg` y las
    // declara en `playData.characters.playerVocals` / `opponentVocals`
    // (`Song.buildPlayerVoiceList`). Codename las parte por strumline
    // -`Voices-Player.ogg`, `Voices-Opponent.ogg`-, asi que el contenido es el
    // mismo y lo que cambia es el nombre: pasa a llamarse como el PERSONAJE.
    //
    // Sin esto, una cancion con voces partidas se exportaba muda: el exportador
    // solo miraba el rol de voz comun, y en una cancion partida no hay ninguna.
    std::string playerVoicesVirtualPath;
    std::string opponentVoicesVirtualPath;

    // Instrumentales alternativos. No es una funcion de depuracion: en
    // escritorio, si una cancion trae alguno, confirmarla en Freeplay abre un
    // menu para elegir con cual sonar (`FreeplayState.hx:2684`). El id es el
    // sufijo del fichero: `Inst-<id>.ogg`.
    struct AltInstrumental {
        std::string id;
        std::string virtualPath;
    };
    std::vector<AltInstrumental> altInstrumentals;

    // --- audio por dificultad ------------------------------------------------
    //
    // V-Slice no tiene audio por dificultad: lo tiene por VARIACION.
    // `Song.getBaseInstrumentalId(dif, var)` saca el sufijo de
    // `playData.characters.instrumental`, y los metadatos son por variacion
    // -`<id>-metadata-<var>.json`, `<id>-chart-<var>.json`-, asi que dos
    // dificultades de la MISMA variacion comparten instrumental. Para que
    // suenen distinto hacen falta dos variaciones, y eso es lo que se emite.
    //
    // Las voces usan como sufijo el nombre de la VARIACION
    // (`Voices-<personaje>-<var>.ogg`, o `Voices-<var>.ogg` si no hay voces por
    // personaje), mientras que el instrumental usa `characters.instrumental`.
    // Son campos distintos, asi que se escriben iguales al id de la variacion
    // para que los dos resuelvan al mismo sitio.
    struct DifficultyAudio {
        std::string difficulty;        // id de la dificultad en el juego
        std::string instVirtualPath;
        std::string voicesVirtualPath;
    };
    // La PRIMERA entrada va en la variacion por defecto; las demas, cada una en
    // la suya. Vacio = se usa `instVirtualPath`/`voicesVirtualPath` y la
    // dificultad de `difficulty`, que es el comportamiento de siempre.
    std::vector<DifficultyAudio> perDifficultyAudio;

    // --- eventos y scripts --------------------------------------------------
    // Los dos llegan a V-Slice a medias, y cual de las dos medias quieres es
    // una decision tuya, asi que se piden.
    //
    // Eventos: el registro de V-Slice es SUYO -`funkin/play/event/`:
    // FocusCamera, ZoomCamera, PlayAnimation, ScrollSpeed, SetCameraBop,
    // SetCharacter, SetStage, SetHealthIcon, SetTargetBopSpeed- y nada obliga a
    // que un nombre de Codename signifique lo mismo. Se exportan con su nombre
    // y sus valores intactos: los que ya coinciden funcionan, y de los demas se
    // conserva la linea de tiempo para reasignarlos a mano. Traducir nombres
    // sin haber comprobado el ORDEN DE LOS PARAMETROS a los dos lados daria
    // eventos que se ejecutan y hacen otra cosa, que es peor que uno que el
    // juego ignora.
    bool includeEvents = true;
    // Scripts: un `.hx` de Codename NO se ejecuta en V-Slice -son dos APIs
    // distintas-, asi que copiarlos como ejecutables seria fingir. Se copian
    // tal cual a una carpeta que Polymod no mira, para no perder el trabajo y
    // poder portarlo. Vacio = no se copia ninguno.
    std::vector<std::string> scriptVirtualPaths;
};

Result<VSliceCharacterPackage> buildVSliceSongPackage(
    const VSliceSongSource& source, DiagnosticSink& sink);

// Version verificada en `funkin/data/stage/StageData.hx`:
//   STAGE_DATA_VERSION      = '1.0.2'
//   STAGE_DATA_VERSION_RULE = '>=1.0.0 <1.1.0'
extern const char* const kVSliceStageDataVersion;
// LEVEL_DATA_VERSION = '1.0.2'. Freeplay recorre los niveles para listar
// canciones, asi que sin nivel la cancion se instala y no aparece.
extern const char* const kVSliceLevelDataVersion;
// `api_version` de `_polymod_meta.json`. Lo compara Polymod contra
// `API_VERSION_RULE` del juego (`>=0.8.0 <0.9.0` en 0.8.6): fuera de
// rango, el mod se rechaza entero antes de leer nada.
extern const char* const kVSliceModApiVersion;
// `StickerRegistry.STICKER_DATA_VERSION` y `AlbumRegistry.ALBUM_DATA_VERSION`.
extern const char* const kVSliceStickerDataVersion;
extern const char* const kVSliceAlbumDataVersion;

struct VSliceStageSource {
    const UniversalStage* stage = nullptr;
    std::string stageId;        // vacio = el del stage
    std::string displayName;
    std::string modId;
    // Ruta virtual del PNG y del atlas de CADA objeto, por indice. Se pasan
    // resueltas para que fml_formats no dependa del adaptador.
    std::vector<std::string> objectImagePaths;
    std::vector<std::string> objectAtlasPaths;
    std::vector<std::vector<std::string>> objectAnimatePagePaths;
};

Result<VSliceCharacterPackage> buildVSliceStagePackage(
    const VSliceStageSource& source, DiagnosticSink& sink);

// Una cancion no se puede jugar sola: necesita su stage y sus personajes. Esto
// compone los tres paquetes en uno, quitando ficheros repetidos y dejando UN
// solo informe. Es la diferencia entre entregar piezas y entregar algo que se
// puede soltar en `mods/` y jugar.
struct VSliceBundleSource {
    VSliceSongSource                   song;
    const VSliceStageSource*           stage = nullptr;
    std::vector<VSliceCharacterSource> characters;
};

// El id de stage que ese Funkin puede cargar, para uno que NO viaja en el
// paquete.
//
// `PlayState.hx:2094` no degrada: si `playData.stage` nombra algo que no esta
// registrado, saca «Unable to load stage <id>, is its data corrupted?» y ahi
// se acaba la cancion. Y un chart importado de Psych trae el nombre de SU
// stage -`stadium`, `phillyStreet`...-, que ahi no existe.
//
// Devuelve el id equivalente del juego base, el mismo id si ya es uno suyo, o
// vacio si no se reconoce -y entonces quien llama decide, y lo dice-.
std::string vsliceStageIdFor(const std::string& sourceId);

Result<VSliceCharacterPackage> buildVSliceBundle(
    const VSliceBundleSource& source, DiagnosticSink& sink);

// Destino 1: un ZIP instalable. Los ficheros binarios se leen de la VFS.
// `writtenPath`, si se pasa, recibe la ruta definitiva. El ZIP se arma en un
// temporal al lado del destino y solo se publica entero: un fallo a mitad no
// puede tocar el ZIP que hubiera con ese nombre.
bool writeVSliceCharacterZip(const std::filesystem::path& target,
                             const VSliceCharacterPackage& package,
                             const Vfs& vfs, std::string& error,
                             std::filesystem::path* writtenPath = nullptr);

// Destino 2: una carpeta `mods/<modId>/` de una instalacion del juego base.
// Aislado y reversible por Polymod, que es mejor que sobrescribir `assets`.
// Nunca escribe fuera de `modsRoot`.
bool installVSliceCharacterPackage(const std::filesystem::path& modsRoot,
                                   const VSliceCharacterPackage& package,
                                   const Vfs& vfs, std::string& error);

}  // namespace fml
