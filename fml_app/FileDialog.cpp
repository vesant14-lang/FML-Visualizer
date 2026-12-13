#include "FileDialog.hpp"

#include "UiText.hpp"

#include <SDL3/SDL.h>

namespace fml {
namespace {

// Estaticos a proposito: SDL exige que los filtros sigan siendo validos hasta
// que se invoque el callback, y el dialogo es asincrono.
const SDL_DialogFileFilter kAudioAndChartsEn[] = {
    {"Audio and charts", "ogg;json"},
    {"Audio (Ogg Vorbis)", "ogg"},
    {"Charts", "json"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kAudioOnlyEn[] = {
    {"Audio (Ogg Vorbis)", "ogg"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kHaxeSource[] = {{"Haxe source (text only)", "hx"}};
const SDL_DialogFileFilter kVisualizerDocument[] = {{"FML visualizer", "fmlviz"}, {"All files", "*"}};
const SDL_DialogFileFilter kBehaviorSource[] = {{"Modchart / behavior (Lua, Haxe, XML)", "lua;hx;xml"}};
const SDL_DialogFileFilter kChartsOnlyEn[] = {
    {"Charts", "json"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kAudioAndChartsEs[] = {
    {"Audio y charts", "ogg;json"},
    {"Audio (Ogg Vorbis)", "ogg"},
    {"Charts", "json"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kAudioOnlyEs[] = {
    {"Audio (Ogg Vorbis)", "ogg"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kChartsOnlyEs[] = {
    {"Charts", "json"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kPsychChartEn[] = {
    {"Psych Engine chart", "json"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kPsychChartEs[] = {
    {"Chart de Psych Engine", "json"},
    {"Todos los archivos", "*"},
};
// Un personaje de Psych es un JSON suelto dentro de `characters/`, sin nada que
// lo distinga por extension del resto de JSON del mod.
const SDL_DialogFileFilter kPsychCharacterEn[] = {
    {"Psych Engine character", "json"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kPsychCharacterEs[] = {
    {"Personaje de Psych Engine", "json"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kCharacterXmlEn[] = {
    {"Codename character", "xml"},
};
const SDL_DialogFileFilter kCharacterXmlEs[] = {
    {"Personaje de Codename", "xml"},
};
const SDL_DialogFileFilter kFunkinChartEn[] = {
    {"Friday Night Funkin' chart package", "fnfc"},
    {"Funkin chart or metadata", "json"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kFunkinChartEs[] = {
    {"Paquete de chart de Friday Night Funkin'", "fnfc"},
    {"Chart o metadata de Funkin", "json"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kGifImageEn[] = {
    {"Animated GIF", "gif"},
};
const SDL_DialogFileFilter kGifImageEs[] = {
    {"GIF animado", "gif"},
};
const SDL_DialogFileFilter kPngImageEn[] = {
    {"PNG image", "png"},
};
const SDL_DialogFileFilter kPngImageEs[] = {
    {"Imagen PNG", "png"},
};
// Un atlas Sparrow son DOS ficheros y se eligen a la vez: ensenar solo
// imagenes esconderia el XML justo cuando hace falta.
// Etiquetas de editor de audio y MIDI. Se ensena tambien «todos» porque un
// export de etiquetas acaba con cualquier extension segun el programa.
const SDL_DialogFileFilter kLabelsEn[] = {
    {"Label track (txt)", "txt"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kLabelsEs[] = {
    {"Pista de etiquetas (txt)", "txt"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kMidiEn[] = {
    {"MIDI", "mid;midi"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kMidiEs[] = {
    {"MIDI", "mid;midi"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kSparrowEn[] = {
    {"Sparrow atlas (PNG + XML)", "png;xml"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kSparrowEs[] = {
    {"Atlas Sparrow (PNG + XML)", "png;xml"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kSpriteSheetEn[] = {
    {"Spritesheet or Animate (PNG, XML, TXT, Animation.json)", "png;xml;txt;json"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kSpriteSheetEs[] = {
    {"Hoja de sprites o Animate (PNG, XML, TXT, Animation.json)", "png;xml;txt;json"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kMediaFilesEn[] = {
    {"Video, audio and images", "mp4;webm;mkv;avi;mov;ogv;ogg;png;jpg;jpeg;bmp;webp"},
    {"Video", "mp4;webm;mkv;avi;mov;ogv"},
    {"Audio (Ogg Vorbis)", "ogg"},
    {"Images", "png;jpg;jpeg;bmp;webp"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kMediaFilesEs[] = {
    {"Video, audio e imagenes", "mp4;webm;mkv;avi;mov;ogv;ogg;png;jpg;jpeg;bmp;webp"},
    {"Video", "mp4;webm;mkv;avi;mov;ogv"},
    {"Audio (Ogg Vorbis)", "ogg"},
    {"Imagenes", "png;jpg;jpeg;bmp;webp"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kImageFilesEn[] = {
    {"Images", "png;jpg;jpeg;bmp;webp"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kImageFilesEs[] = {
    {"Imagenes", "png;jpg;jpeg;bmp;webp"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kVideoFilesEn[] = {
    {"Video", "mp4;webm;mkv;avi;mov;ogv"},
    {"All files", "*"},
};
const SDL_DialogFileFilter kVideoFilesEs[] = {
    {"Video", "mp4;webm;mkv;avi;mov;ogv"},
    {"Todos los archivos", "*"},
};
const SDL_DialogFileFilter kVSliceZipEn[] = {
    {"V-Slice mod (zip)", "zip"},
};
const SDL_DialogFileFilter kVSliceZipEs[] = {
    {"Mod de V-Slice (zip)", "zip"},
};

void filtersFor(FileDialog::Filter filter, bool spanish,
                const SDL_DialogFileFilter*& filters, int& count) {
    filters = spanish ? kAudioAndChartsEs : kAudioAndChartsEn;
    count = static_cast<int>(sizeof(kAudioAndChartsEn) / sizeof(kAudioAndChartsEn[0]));
    if (filter == FileDialog::Filter::AudioOnly) {
        filters = spanish ? kAudioOnlyEs : kAudioOnlyEn;
        count = static_cast<int>(sizeof(kAudioOnlyEn) / sizeof(kAudioOnlyEn[0]));
    } else if (filter == FileDialog::Filter::ChartsOnly) {
        filters = spanish ? kChartsOnlyEs : kChartsOnlyEn;
        count = static_cast<int>(sizeof(kChartsOnlyEn) / sizeof(kChartsOnlyEn[0]));
    } else if (filter == FileDialog::Filter::PsychChart) {
        filters = spanish ? kPsychChartEs : kPsychChartEn;
        count = static_cast<int>(sizeof(kPsychChartEn) / sizeof(kPsychChartEn[0]));
    } else if (filter == FileDialog::Filter::PsychCharacter) {
        filters = spanish ? kPsychCharacterEs : kPsychCharacterEn;
        count = static_cast<int>(sizeof(kPsychCharacterEn) / sizeof(kPsychCharacterEn[0]));
    } else if (filter == FileDialog::Filter::CharacterXml) {
        filters = spanish ? kCharacterXmlEs : kCharacterXmlEn;
        count = static_cast<int>(sizeof(kCharacterXmlEn) / sizeof(kCharacterXmlEn[0]));
    } else if (filter == FileDialog::Filter::FunkinChart) {
        filters = spanish ? kFunkinChartEs : kFunkinChartEn;
        count = static_cast<int>(sizeof(kFunkinChartEn) / sizeof(kFunkinChartEn[0]));
    } else if (filter == FileDialog::Filter::GifImage) {
        filters = spanish ? kGifImageEs : kGifImageEn;
        count = static_cast<int>(sizeof(kGifImageEn) / sizeof(kGifImageEn[0]));
    } else if (filter == FileDialog::Filter::VSliceModZip) {
        filters = spanish ? kVSliceZipEs : kVSliceZipEn;
        count = static_cast<int>(sizeof(kVSliceZipEn) / sizeof(kVSliceZipEn[0]));
    } else if (filter == FileDialog::Filter::PngImage) {
        filters = spanish ? kPngImageEs : kPngImageEn;
        count = static_cast<int>(sizeof(kPngImageEn) / sizeof(kPngImageEn[0]));
    } else if (filter == FileDialog::Filter::ImageFiles) {
        filters = spanish ? kImageFilesEs : kImageFilesEn;
        count = static_cast<int>(sizeof(kImageFilesEn) / sizeof(kImageFilesEn[0]));
    } else if (filter == FileDialog::Filter::LabelTrack) {
        filters = spanish ? kLabelsEs : kLabelsEn;
        count = static_cast<int>(sizeof(kLabelsEn) / sizeof(kLabelsEn[0]));
    } else if (filter == FileDialog::Filter::VisualizerDocument) {
        filters = kVisualizerDocument; count = 2;
    } else if (filter == FileDialog::Filter::HaxeSource) {
        filters = kHaxeSource; count = 1;
    } else if (filter == FileDialog::Filter::BehaviorSource) {
        filters = kBehaviorSource; count = 1;
    } else if (filter == FileDialog::Filter::MidiFile) {
        filters = spanish ? kMidiEs : kMidiEn;
        count = static_cast<int>(sizeof(kMidiEn) / sizeof(kMidiEn[0]));
    } else if (filter == FileDialog::Filter::SparrowAtlas) {
        filters = spanish ? kSparrowEs : kSparrowEn;
        count = static_cast<int>(sizeof(kSparrowEn) / sizeof(kSparrowEn[0]));
    } else if (filter == FileDialog::Filter::SpriteSheet) {
        filters = spanish ? kSpriteSheetEs : kSpriteSheetEn;
        count = static_cast<int>(sizeof(kSpriteSheetEn) / sizeof(kSpriteSheetEn[0]));
    } else if (filter == FileDialog::Filter::MediaFiles) {
        filters = spanish ? kMediaFilesEs : kMediaFilesEn;
        count = static_cast<int>(sizeof(kMediaFilesEn) / sizeof(kMediaFilesEn[0]));
    } else if (filter == FileDialog::Filter::VideoFiles) {
        filters = spanish ? kVideoFilesEs : kVideoFilesEn;
        count = static_cast<int>(sizeof(kVideoFilesEn) / sizeof(kVideoFilesEn[0]));
    }
}

}  // namespace

void SDLCALL FileDialog::onChosen(void* userdata, const char* const* filelist,
                                  int /*filter*/) {
    FileDialog* self = static_cast<FileDialog*>(userdata);
    if (!self) return;

    std::vector<std::string> paths;
    // filelist NULL = error; puntero a NULL = el usuario cancelo. En los dos
    // casos se publica una lista vacia y el que la recoge no hace nada.
    if (filelist) {
        for (const char* const* it = filelist; *it; ++it) paths.emplace_back(*it);
    }

    std::lock_guard<std::mutex> lock(self->m_mutex);
    self->m_pending   = std::move(paths);   // copiadas: SDL libera filelist al volver
    self->m_hasResult = true;
    self->m_open      = false;
}

bool FileDialog::openFiles(SDL_Window* window, Filter filter, bool allowMany) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_open) return false;   // ya hay uno abierto
        m_open = true;
        m_defaultLocation.clear();
    }

    const bool spanish = uiLanguage() == UiLanguage::Spanish;
    const SDL_DialogFileFilter* filters = nullptr;
    int count = 0;
    filtersFor(filter, spanish, filters, count);

    SDL_ShowOpenFileDialog(&FileDialog::onChosen, this, window, filters, count,
                           nullptr, allowMany);
    return true;
}

bool FileDialog::openFolder(SDL_Window* window,
                            const std::string& defaultLocation) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_open) return false;
        m_open = true;
        m_defaultLocation = defaultLocation;
    }

    SDL_ShowOpenFolderDialog(&FileDialog::onChosen, this, window,
                             m_defaultLocation.empty()
                                 ? nullptr : m_defaultLocation.c_str(),
                             /*allow_many=*/false);
    return true;
}

bool FileDialog::saveFile(SDL_Window* window, Filter filter,
                          const std::string& suggestedName) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_open) return false;
        m_open = true;
        m_defaultLocation = suggestedName;
    }
    const bool spanish = uiLanguage() == UiLanguage::Spanish;
    const SDL_DialogFileFilter* filters = nullptr;
    int count = 0;
    filtersFor(filter, spanish, filters, count);
    SDL_ShowSaveFileDialog(&FileDialog::onChosen, this, window, filters, count,
                           m_defaultLocation.empty() ? nullptr : m_defaultLocation.c_str());
    return true;
}

bool FileDialog::poll(std::vector<std::string>& paths) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_hasResult) return false;
    paths       = std::move(m_pending);
    m_pending.clear();
    m_hasResult = false;
    return true;
}

bool FileDialog::busy() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_open;
}

}  // namespace fml
