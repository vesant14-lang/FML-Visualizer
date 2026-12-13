// fml_app — Dialogo de archivos nativo.
//
// SDL3 trae `SDL_ShowOpenFileDialog`, que en Windows abre el explorador de
// verdad. No hace falta enlazar ningun toolkit: ya estaba ahi.
//
// Dos cosas de su contrato mandan sobre el diseño de esta clase:
//
//   1. «the callback may be called from a different thread than the one the
//      function was invoked on» — asi que el callback NO puede tocar ImGui ni
//      la bandeja del panel. Deja el resultado en una cola con mutex y el hilo
//      principal la vacia una vez por frame.
//
//   2. «filelist ... will automatically be freed when the callback returns» y
//      los filtros «must remain valid at least until the callback is invoked».
//      Por eso las rutas se COPIAN dentro del callback y los filtros son
//      estaticos.
//
// La ventana de inicio usa ademas `SDL_ShowOpenFolderDialog` para elegir una
// instalacion de Codename. Archivos y carpetas comparten la misma cola: la ruta
// de vuelta se procesa siempre en el hilo principal.
#pragma once

#include <SDL3/SDL_dialog.h>

#include <mutex>
#include <string>
#include <vector>

struct SDL_Window;

namespace fml {

class FileDialog {
public:
    // Lo que el panel de canciones sabe tragar. El dialogo enseña ademas «todos
    // los archivos», porque el usuario puede tener un .ogg mal llamado y el
    // sondeo por contenido lo detecta igual.
    enum class Filter {
        AudioAndCharts,
        AudioOnly,
        ChartsOnly,
        PsychChart,
        PsychCharacter,
        CharacterXml,
        FunkinChart,
        GifImage,
        PngImage,
        ImageFiles,
        VideoFiles,
        // Todo lo que el visualizador sabe colocar, en un solo dialogo. Las
        // entradas por tipo siguen debajo: aceptar de todo no puede quitarte
        // la opcion de filtrar cuando SI sabes lo que buscas.
        MediaFiles,
        // Una hoja de sprites suelta: Sparrow/Packer (png, xml, txt) o la
        // carpeta de Animate por su Animation.json.
        SpriteSheet,
        VSliceModZip,
        SparrowAtlas,
        LabelTrack,
        MidiFile,
        HaxeSource,
        BehaviorSource,
        VisualizerDocument,
    };

    // Devuelve false si ya habia otro dialogo abierto.
    bool openFiles(SDL_Window* window, Filter filter, bool allowMany);
    bool openFolder(SDL_Window* window,
                    const std::string& defaultLocation = {});
    bool saveFile(SDL_Window* window, Filter filter,
                  const std::string& suggestedName = {});

    // Se llama desde el hilo principal, una vez por frame. Devuelve false
    // cuando no hay nada pendiente.
    bool poll(std::vector<std::string>& paths);

    bool busy() const;

private:
    static void SDLCALL onChosen(void* userdata, const char* const* filelist, int filter);

    mutable std::mutex       m_mutex;
    std::vector<std::string> m_pending;
    std::string              m_defaultLocation;
    bool                     m_hasResult = false;
    bool                     m_open      = false;
};

}  // namespace fml
