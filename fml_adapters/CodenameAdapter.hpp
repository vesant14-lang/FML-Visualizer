// fml_adapters — Adaptador de Codename Engine.
//
// Regla de la arquitectura (DESIGN §3.2): los adaptadores dependen de
// fml_formats / fml_io / fml_core, y NADIE depende de los adaptadores salvo la
// app. El runtime jamas los conoce: solo consume el modelo universal.
#pragma once

#include "../fml_core/Diagnostics.hpp"
#include "../fml_core/Chart.hpp"
#include "../fml_core/Model.hpp"
#include "../fml_core/ResolvedSong.hpp"
#include "../fml_io/SafeWrite.hpp"
#include "../fml_io/Vfs.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace fml {

class CodenameAdapter {
public:
    const char* id() const { return "codename"; }

    // Nunca devuelve un enum pelado: motor + version + confianza + evidencia.
    DetectResult detect(const std::filesystem::path& root) const;

    // Monta la pila de raices de la VFS y enumera el proyecto.
    // `preferredMod` selecciona una carpeta concreta de mods/ (vacio = la primera).
    // `forceBaseOnly` conserva la base como eleccion explicita aun cuando haya
    // mods disponibles; en ese modo assets/ es la raiz editable directa.
    Result<ProjectIndex> index(const std::filesystem::path& root,
                               Vfs&               vfs,
                               DiagnosticSink&    sink,
                               const std::string& preferredMod = {},
                               const std::filesystem::path& externalBase = {},
                               bool forceBaseOnly = false) const;

    // Carpetas de mods/ que parecen mods de verdad.
    std::vector<std::string> listModFolders(const std::filesystem::path& root) const;

    // FNF tiene TRES formatos de atlas y el juego base usa los tres:
    // Sparrow (.xml, dominante), Packer (.txt, p.ej. `spirit`) y Adobe Animate
    // (una carpeta con Animation.json, p.ej. `gf`).
    enum class AtlasKind { None, Sparrow, Packer, Animate };

    struct SpriteAssets {
        std::string image;   // ruta virtual del .png (vacio = no encontrado)
        std::string atlas;   // ruta virtual del .xml o .txt (vacio = no hay)
        AtlasKind   kind = AtlasKind::None;
    };

    // Convenciones de ruta de Codename: `images/<carpeta>/<sprite>.png`.
    // Es especifico del motor, por eso vive en el adaptador y no en fml_io.
    SpriteAssets resolveSprite(const Vfs&                      vfs,
                               const std::vector<std::string>& searchFolders,
                               const std::string&              spriteName,
                               bool preferAnimate = false,
                               const EngineProfile* profile = nullptr) const;

    // Segunda pasada: resuelve todos los assets y comprueba que las animaciones
    // referenciadas existan de verdad en el atlas. Esto ya es Mod Doctor.
    void validateAssets(const Vfs& vfs, ProjectIndex& px, DiagnosticSink& sink,
                        DiagnosticScope scope = DiagnosticScope::WorkspaceInventory) const;

    struct AuthoringText {std::string virtualPath,text;int changes=0;};
    // Pure preparation shared by Save and recovery; never reads/writes a mod.
    Result<AuthoringText> prepareStageText(const UniversalStage& pristine,const UniversalStage& current,DiagnosticSink& sink) const;
    Result<AuthoringText> prepareCharacterText(const UniversalCharacter& pristine,const UniversalCharacter& current,DiagnosticSink& sink) const;

    // Escribe al XML SOLO lo que cambio respecto a `pristine`, por rango de
    // bytes (DESIGN §1.4). Todo lo demas del archivo queda intacto: comentarios,
    // indentacion, orden de atributos, saltos de linea, atributos que ni siquiera
    // entendemos. Devuelve cuantos atributos se tocaron, o -1 si fallo.
    int saveStage(Vfs& vfs, SafeWriter& writer,
                  const UniversalStage& pristine, const UniversalStage& current,
                  DiagnosticSink& sink) const;

    // Chart de una cancion. Detecta tanto el legacy de FNF como el formato
    // nativo de Codename (`strumLines` + `events`) y combina events.json.
    // Nunca lanza: un chart que rompa al parser se reporta y se rechaza.
    Result<UniversalChart> loadChart(Vfs& vfs, const SongEntry& song,
                                     const std::string& difficulty,
                                     DiagnosticSink& sink,
                                     const std::string& variant = {},
                                     const EngineProfile* profile = nullptr) const;

    // Resuelve de forma atomica toda la seleccion que consumira el runtime.
    // A diferencia del indice, aqui ya no quedan candidatos ambiguos.
    Result<ResolvedSong> resolveSong(Vfs& vfs, const ProjectIndex& project,
                                     const SongSelectionKey& key,
                                     DiagnosticSink& sink) const;

    // Rutas REALES de las pistas de audio, en orden (Inst primero).
    std::vector<std::string> songAudioPaths(Vfs& vfs, const SongEntry& song) const;

    // Igual para personajes. Lo que de verdad se toca aqui son los offsets por
    // animacion (<anim x= y=>), que es el trabajo diario de un Character Lab.
    int saveCharacter(Vfs& vfs, SafeWriter& writer,
                      const UniversalCharacter& pristine, const UniversalCharacter& current,
                      DiagnosticSink& sink) const;

private:
    // El cuerpo real de loadChart. Separado para que el try/catch de arriba sea
    // una sola linea y no se pueda colar un `return` sin proteger.
    Result<UniversalChart> loadChartUnguarded(Vfs& vfs, const SongEntry& song,
                                              const std::string& difficulty,
                                              DiagnosticSink& sink,
                                              const std::string& variant,
                                              const EngineProfile* profile) const;
};

}  // namespace fml
