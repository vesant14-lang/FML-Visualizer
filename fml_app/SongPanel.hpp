// fml_app — Panel de canciones: importar audio, crear canciones, cambiar quien
// las canta.
//
// Vive fuera de main.cpp a proposito. Lo unico que necesita de la app es un
// puñado de referencias y tres callbacks, asi que no hay razon para meterlo en
// el monolito y si varias para no hacerlo.
//
// El flujo de entrada es ARRASTRAR Y SOLTAR, no un dialogo de archivo: FML no
// enlaza ningun toolkit nativo, y de todas formas soltar el .ogg encima es lo
// que uno quiere hacer. Lo que se suelta cae en una bandeja y desde ahi se
// decide que es cada cosa.
#pragma once

#include "../fml_adapters/CodenameSongAuthor.hpp"
#include "../fml_adapters/CodenameDifficultyAudio.hpp"
#include "ChartReferences.hpp"
#include "../fml_core/Model.hpp"
#include "../fml_core/ResolvedSong.hpp"
#include "../fml_formats/SongMeta.hpp"
#include "../fml_formats/PsychImportRecovery.hpp"
#include "../fml_io/AudioImport.hpp"
#include "../fml_io/Vfs.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace fml {

struct SongPanelHost {
    // Trae un personaje de Psych desde su JSON, para cuando un chart importado
    // pide uno que no esta. Lo resuelve el importador de Psych, que ya sabe.
std::function<bool(const std::string& jsonPath, std::string& report, std::string& importedId)>
        bringPsychCharacter;
    // Y el escenario que el chart nombra, convertido a `data/stages/`.
std::function<bool(const std::string& jsonPath, std::string& report, std::string& importedId)>
        bringPsychStage;

    Vfs*            vfs  = nullptr;
    ProjectIndex*   px   = nullptr;
    DiagnosticSink* sink = nullptr;
    std::string     rootPath;
    std::string     sessionStamp;

    // Reindexar el proyecto tras escribir archivos nuevos. Sin esto, la cancion
    // recien creada no aparece hasta reiniciar.
    std::function<void()> reindex;
    // Se llama despues de guardar meta.json. Permite que el reproductor y el
    // chart abierto adopten el BPM nuevo sin reiniciar el audio.
    std::function<void(const std::string&, float)> metaChanged;
    // Vista previa no persistente del BPM mientras se edita el campo. Si el
    // usuario pulsa Descartar, el panel vuelve a mandar el valor guardado.
    std::function<void(const std::string&, float)> metaPreviewChanged;
    // Abrir una cancion en el preview (indice en px.songs + dificultad).
    std::function<void(int, const std::string&)> openSong;
    std::function<void(const std::string&)> setStatus;
    std::function<void(const std::string&)> inspectAsset;
    std::function<void()> choosePsychRecoverySource;
    // Indice de la cancion cargada ahora mismo, o -1.
    std::function<int()> currentSong;
    std::function<std::string()> currentVariant;
    // Cargar la cancion y abrir el editor de charts en esa dificultad.
    std::function<void(int, const std::string&)> openChartEditor;
    // Cargar la cancion y abrir el editor FX independiente.
    std::function<void(int, const std::string&)> openFxEditor;
    // Escuchar una pista suelta (ruta virtual). Devuelve false si no se pudo.
    std::function<bool(const std::string&)> previewTrack;
    std::function<void()> stopPreview;
    // true mientras suena una pista suelta en vez de la cancion. Lo dice la app
    // y no el panel porque se puede salir de ahi desde otros sitios.
    std::function<bool()> previewingTrack;
    // Volver a la cancion cargada y seguir reproduciendo. `stopPreview` tambien
    // la recarga, pero deja el audio parado, que no es «volver a la preview».
    std::function<void()> resumeSong;
    // Abrir el explorador. El resultado vuelve por onFileDropped, igual que
    // arrastrar: los dos caminos acaban en la misma bandeja.
    // 0 = audio y charts, 1 = solo audio, 2 = solo charts.
    // Textura de un asset para previsualizarlo en la interfaz. Sin esto el
    // campo de icono es una caja de texto a ciegas: hay que saberse el nombre
    // exacto de memoria y no hay forma de comprobar si existe.
    struct IconTexture {
        unsigned int id = 0;
        int width = 0, height = 0;
        float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
        bool rotated = false;
        float frameW = 1, frameH = 1, trimX = 0, trimY = 0, drawW = 1, drawH = 1;
    };
    std::function<IconTexture(const std::string&)> iconTexture;
    // Trae un PNG de fuera y lo deja como icono del proyecto. Lo hace el host
    // porque implica dialogo de archivos y escritura con copia de seguridad,
    // que no son cosa de un panel.
    std::function<void()> importIcon;

    std::function<void(int)> browseFiles;
    std::function<bool()>    browseBusy;
};

class SongPanel {
public:
    void draw(SongPanelHost& host);

    // Llamar desde el bucle de eventos con SDL_EVENT_DROP_FILE.
    void onFileDropped(SongPanelHost& host, const std::string& path);
    void cancelFileBrowse() { m_replace = PendingReplace{}; }

    bool wantsFocus() const { return m_focusRequested; }
    void clearFocusRequest() { m_focusRequested = false; }
    bool dirty() const {
        return documentModified() ||
               (m_wizardOpen && newSongDraftDirty()) || !m_tray.empty();
    }
    bool savePendingChanges(SongPanelHost& host);
    void discardPendingChanges(SongPanelHost& host);
    // Tras importar: relistar y dejar elegido el que se acaba de traer.
    void adoptImportedIcon(const std::string& name);
    void adoptPsychRecoverySource(const std::string& path) {
        m_recoverySource = path; m_recoveryReady = false; m_recoveryStatus.clear();
    }

private:
    // ---- selector de icono ----
    // Los iconos del proyecto, con su ruta resuelta. Se enumera UNA vez por
    // proyecto: recorrer la VFS por cada frame del popup costaria mas que
    // dibujarlo.
    struct IconChoice {
        std::string name;         // lo que va en meta.json
        std::string virtualPath;  // el png que lo representa
    };
    std::vector<IconChoice> m_iconChoices;
    bool m_iconChoicesLoaded = false;
    char m_iconFilter[64] = "";
    void refreshIconChoices(SongPanelHost& host);
    void drawIconField(SongPanelHost& host);

    // ---- bandeja de archivos soltados ----
    struct Dropped {
        std::string           label;      // nombre visible
        std::filesystem::path path;
        bool                  isAudio = false;
        bool                  isJson  = false;
        AudioProbe            probe;
        int                   role = 0;   // indice en kRoles
        std::string           difficultyVariant;
        std::string           targetStemId;
        std::optional<DifficultyAudioEditTarget> editTarget;
    };
    std::vector<Dropped> m_tray;

    // ---- estado del asistente de cancion nueva ----
    bool        m_wizardOpen = false;
    bool        m_confirmWizardClose = false;
    char        m_newId[96]          = "";
    char        m_newDisplay[96]     = "";
    char        m_newIcon[64]        = "face";
    char        m_newDifficulties[192] = "easy, normal, hard";
    char        m_newStage[96]       = "stage";
    float       m_newBpm             = 100.0f;
    int         m_newBeatsPerMeasure = 4;
    int         m_newStepsPerBeat    = 4;
    bool        m_newNeedsVoices     = true;
    bool        m_newCoop            = false;
    bool        m_newOpponentMode    = false;
    int         m_newInstFromTray    = -1;
    int         m_newVoicesFromTray  = -1;
    // Voces partidas por personaje (CORPUS §18). 0 = una pista, 1 = una por lado.
    int         m_newSplitVocals            = 0;
    int         m_newVoicesPlayerFromTray   = -1;
    int         m_newVoicesOpponentFromTray = -1;
    // Tambien se puede reutilizar una pista que ya vive dentro del mod. Se
    // guarda la ruta real porque puede venir de un paquete content editable o
    // de la base de solo lectura y el destino siempre se calcula aparte.
    std::string m_newInstFromProject;
    std::string m_newVoicesFromProject;
    std::string m_newVoicesPlayerFromProject;
    std::string m_newVoicesOpponentFromProject;
    // Por dificultad: -1 = chart vacio, >=0 = indice en la bandeja.
    std::vector<int>         m_newChartSource;
    std::vector<std::string> m_newDiffCache;

    // ---- edicion de la cancion seleccionada ----
    int                m_selected = -1;
    int                m_pendingSelected = -1;
    bool               m_selectionSaveFailed = false;

    // ---- importacion de chart a una dificultad existente ----
    char              m_importDiff[96] = "";
    int               m_importFromTray = -1;
    ChartImportReport m_importReport;
    bool              m_importChecked = false;
    // El chart aportado, ya en forma universal, venga del motor que venga. Es
    // lo que permite comprobar QUE NOMBRA antes de escribirlo y sustituirlo si
    // hace falta.
    UniversalChart    m_importChart;
    std::string       m_importSourcePath;
    std::string       m_importFormatLabel;
    std::vector<ChartReference> m_importRefs;
    ChartReferenceHost referenceHost(SongPanelHost& host);
    // Lo que Freeplay ensena. Se lee al cambiar de cancion, no en cada frame.
    FreeplayListing   m_freeplay;
    std::string       m_freeplaySongId;
    std::string       m_freeplayNote;
    bool              m_freeplayDraft = true;
    // Al crear una cancion nueva.
    bool              m_newShowInFreeplay = true;
    // De que dificultad se hereda la base (stage, personajes, strumlines) al
    // crear una nueva. -1 = ninguna, chart desde cero.
    int               m_inheritFrom = 0;
    // Audio propio para la dificultad que se esta creando. Indices en la
    // bandeja; -1 = la dificultad usa la pista comun, que es lo normal.
    int  m_newDiffInst = -1;
    int  m_newDiffVoices = -1;
    bool              m_inheritEvents = true;

    // Pista concreta que se pidio cambiar. El explorador es asincrono, asi que
    // hay que recordar a donde iba el archivo mientras el usuario lo elige.
    struct PendingReplace {
        bool        active = false;
        std::string songId;
        int         role = 0;
        std::string variant;
        // Los selectores de la seccion "Enable vocals" no solo copian el
        // .ogg: tambien dejan meta.json/charts configurados para cargarlo.
        // Reemplazar una pista desde la lista normal conserva, en cambio, el
        // modo de voces que ya tenia la cancion.
        bool        activateVocals = false;
        std::string stemId;
        std::optional<DifficultyAudioEditTarget> editTarget;
    };
    PendingReplace m_replace;
    // Campo de audio sobre el que estaba el cursor en el frame anterior. SDL
    // entrega el drop antes de dibujar el frame siguiente, por eso se conserva
    // un frame y se invalida si ya no se esta sobre una pista.
    PendingReplace m_dropTarget;
    bool m_audioTargetSeen = false;

    // Pista pendiente de confirmar que se deja vacia, y que se esta escuchando
    // ahora mismo con "escuchar" (solo para poder decirlo por su nombre).
    std::string m_confirmClearTrack;
    std::string m_listening;

    // La configuracion de voces de una cancion existente vive junto a sus
    // archivos de audio, no en el bloque generico de meta.json. Esto evita que
    // una casilla edite un borrador arriba mientras el estado guardado se
    // sigue mostrando como "instrumental only" abajo.
    std::string m_voiceUiSongId;
    bool        m_voiceUiEnabled = false;
    int         m_voiceUiMode = 0;       // 0 = Voices.ogg, 1 = Player/Opponent

    // ---- renombrar / borrar dificultades ----
    std::string m_renaming;              // dificultad que se esta renombrando
    char        m_renameTo[96] = "";
    std::string m_confirmDelete;         // dificultad pendiente de confirmar

    // ---- renombrar / borrar canciones enteras ----
    std::string m_renamingSong;
    char        m_renameSongTo[96] = "";
    std::string m_confirmDeleteSong;
    bool        m_updateSongRefs = true;   // tocar semanas y lista de freeplay

    // ---- datos de la cancion seleccionada, editables en caliente ----
    std::string m_metaSongId;      // de que cancion es el borrador
    SongMeta    m_metaDraft;
    SongMeta    m_metaPristine;
    char        m_metaDisplay[96] = "";
    char        m_metaIcon[64]    = "";

    // ---- cache de lo caro ----
    //
    // ImGui redibuja el panel ENTERO cada frame. Sondear los .ogg y leer los
    // charts para saber el estado de las voces abre archivos, y hacerlo 60
    // veces por segundo se nota como microtirones. Se calcula al cambiar de
    // cancion y tras reindexar, no en cada frame.
    struct SongCache {
        std::string songId;
        bool        valid = false;
        std::vector<std::pair<std::string, AudioProbe>> probes;   // pista -> sondeo
        VocalLayout vocals;
        SongMeta    meta;
        struct Behavior { std::string name, status, path, detail; };
        std::vector<Behavior> behavior;
        std::vector<std::string> behaviorWarnings;
        bool hasPsychManifest = false;
        bool hasPsychImport = false;
    };
    SongCache m_cache;
    AudioManifest m_difficultyAudio;
    std::string m_audioDetailSong, m_audioDetailDifficulty, m_audioDetailVariant, m_audioDetailError;
    bool m_audioDetailValid = false;
    void drawDifficultyAudio(SongPanelHost& host, const SongEntry& song,
                             const std::string& difficulty);
    PsychRecoveryPlan m_recovery;
    bool m_recoveryReady = false;
    std::string m_recoveryStatus;
    std::string m_recoverySource;
    std::vector<MissingStage> m_missingStages;
    bool m_missingScanned = false;
    void drawImportedBehavior(SongPanelHost& host, const SongEntry& song);
    // Las canciones del proyecto entero que piden un escenario que no esta.
    // Se calcula al abrir la seccion, no al indexar: hay que leer los charts.
    void drawMissingStages(SongPanelHost& host);
    bool applyPsychRecovery(SongPanelHost& host, const SongEntry& song);
    void refreshCache(SongPanelHost& host, const SongEntry& song);
    void invalidateCache() { m_cache.valid = false; m_cache.songId.clear(); m_audioDetailValid = false; }

    // Inventario de audio reutilizable por la vista de una cancion y por el
    // asistente. Antes se recorria y ordenaba toda la VFS en cada frame. La
    // huella ya calculada por ProjectIndex lo invalida al remontar/reindexar el
    // proyecto sin convertir la comprobacion de validez en otro recorrido.
    std::vector<Vfs::Entry> m_projectAudio;
    std::string             m_projectAudioRoot;
    std::string             m_projectAudioFingerprint;
    size_t                  m_projectAudioFileCount = 0;
    bool                    m_projectAudioLoaded = false;
    const std::vector<Vfs::Entry>& projectAudioFiles(const SongPanelHost& host);

    // Igual con la comparacion de personajes: `writeSongCharacters` reparsea el
    // chart entero, asi que solo se recalcula cuando algo cambia.

    bool m_focusRequested = false;

    void drawTray(SongPanelHost& host);
    void drawSongList(SongPanelHost& host);
    void drawSongActions(SongPanelHost& host, const SongEntry& song);
    void drawSongDetail(SongPanelHost& host, int index);
    void drawWizard(SongPanelHost& host);
    bool metaModified() const;
    bool documentModified() const { return metaModified() || (!m_freeplaySongId.empty() &&
        m_freeplayDraft != isInFreeplay(m_freeplay, m_freeplaySongId)); }
    bool saveDocumentChanges(SongPanelHost& host);
    void discardDocumentChanges(SongPanelHost& host);
    void applySongSelection(int index);
    bool newSongDraftDirty() const;
    void resetNewSongDraft();
    void removeTrayItem(int index);

    bool doAudioImport(SongPanelHost& host, int trayIndex, const std::string& songId,
                       bool activateVocals = false);
    bool doAudioImportPath(SongPanelHost& host, const std::filesystem::path& source,
                           int role, const std::string& variant,
                           const std::string& songId, bool activateVocals = false,
                           const std::string& stemId = {},
                           const DifficultyAudioEditTarget* editTarget = nullptr);
    // mode: -1 = sin voces, 0 = Voices.ogg, 1 = voces separadas.
    bool applyVoiceMode(SongPanelHost& host, const SongEntry& song, int mode);
    // Deja de sonar la pista SIN tocar el archivo: `needsVoices` o el
    // `vocalsSuffix`, segun cual sea. true = se reindexo el proyecto.
    bool doAudioMute(SongPanelHost& host, const std::string& songId,
                     const std::string& track);
    // Y el borrado de verdad: quita el .ogg con copia y deja coherentes
    // `needsVoices` y los `vocalsSuffix`. true = se reindexo el proyecto.
    bool doAudioClear(SongPanelHost& host, const std::string& songId,
                      const std::string& track);
};

}  // namespace fml
