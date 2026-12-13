// fml_app — Una hoja de sprites SUELTA, descrita como personaje.
//
// POR QUE. El visualizador dibuja personajes del mod por `characterFrame`:
// un atlas Sparrow -o una carpeta de Animate- y una lista de animaciones.
// Una hoja que vive fuera del mod -otro mod, una descarga, algo hecho a
// mano- no esta en el indice, asi que no habia forma de colocarla. Aqui se
// describe con la MISMA forma que un personaje del indice, y el resto del
// camino -frames, Animate compuesto, idle, compas- ni se entera de donde
// viene.
//
// Lo que se acepta: un .xml o .txt de Sparrow/Packer con su .png al lado, un
// .png con su .xml/.txt al lado, o una carpeta de Animate (Animation.json +
// spritemap). Las animaciones de un Sparrow son sus prefijos -el nombre de
// cada SubTexture sin los digitos del final-; las de Animate, sus simbolos.
#pragma once

#include "../fml_core/Model.hpp"
#include "../fml_runtime/Scene.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fml {

struct LooseSheetInfo {
    std::string id;       // "sheet:<ruta normalizada>"
    std::string label;    // nombre del archivo, para la biblioteca
    std::string image;    // ruta absoluta del PNG
    std::string atlas;    // ruta absoluta del XML/TXT o del Animation.json
    bool animate = false;
    int width = 0, height = 0;   // del PNG, si se pudo leer su cabecera
    std::vector<AnimationDef> anims;
    std::vector<int> frameCounts;   // uno por animacion
};

// Ruta con barras hacia delante: el almacen de atlas separa carpetas por '/'.
inline std::string looseSheetKey(const std::filesystem::path& path) {
    std::string key = path.u8string();
    for (char& c : key) if (c == '\\') c = '/';
    return key;
}

// Ancho y alto de un PNG desde su cabecera, sin descodificarlo: bastan los
// 24 primeros bytes (firma + IHDR). 0 si no es un PNG.
inline bool pngHeaderSize(const std::filesystem::path& png, int& width, int& height) {
    std::ifstream input(png, std::ios::binary);
    unsigned char head[24];
    if (!input || !input.read(reinterpret_cast<char*>(head), sizeof head)) return false;
    static const unsigned char signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!std::equal(signature, signature + 8, head)) return false;
    if (head[12] != 'I' || head[13] != 'H' || head[14] != 'D' || head[15] != 'R') return false;
    const auto be = [&](int at) {
        return (static_cast<unsigned>(head[at]) << 24) | (static_cast<unsigned>(head[at + 1]) << 16) |
               (static_cast<unsigned>(head[at + 2]) << 8) | static_cast<unsigned>(head[at + 3]);
    };
    width = static_cast<int>(be(16));
    height = static_cast<int>(be(20));
    return width > 0 && height > 0;
}

// El prefijo de un frame Sparrow: el nombre sin los digitos del final. Es
// exactamente lo que `framesFor(prefix)` vuelve a juntar.
inline std::string sparrowPrefixOf(const std::string& frameName) {
    std::size_t end = frameName.size();
    while (end > 0 && std::isdigit(static_cast<unsigned char>(frameName[end - 1]))) --end;
    return frameName.substr(0, end);
}

inline bool describeLooseSheet(AtlasStore& atlases, const std::string& chosen,
                               LooseSheetInfo& out, std::string& error) {
    namespace fs = std::filesystem;
    out = LooseSheetInfo{};
    std::error_code ec;
    fs::path path = fs::u8path(chosen);
    if (!fs::exists(path, ec)) { error = "the file does not exist"; return false; }
    fs::path image, atlas;
    bool animate = false;
    const auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    if (fs::is_directory(path, ec)) {
        if (fs::is_regular_file(path / "Animation.json", ec)) {
            atlas = path / "Animation.json";
            animate = true;
        } else {
            error = "the folder has no Animation.json";
            return false;
        }
    } else {
        const std::string extension = lower(path.extension().u8string());
        const std::string name = lower(path.filename().u8string());
        if (name == "animation.json" || name.rfind("spritemap", 0) == 0) {
            atlas = path.parent_path() / "Animation.json";
            animate = true;
        } else if (extension == ".xml" || extension == ".txt") {
            atlas = path;
            image = path;
            image.replace_extension(".png");
        } else if (extension == ".png") {
            image = path;
            for (const char* candidate : {".xml", ".txt"}) {
                fs::path sibling = path;
                sibling.replace_extension(candidate);
                if (fs::is_regular_file(sibling, ec)) { atlas = sibling; break; }
            }
            if (atlas.empty()) {
                if (fs::is_regular_file(path.parent_path() / "Animation.json", ec)) {
                    atlas = path.parent_path() / "Animation.json";
                    animate = true;
                } else {
                    error = "no atlas next to the image: a plain image goes through Media";
                    return false;
                }
            }
        } else {
            error = "not a Sparrow atlas, a Packer atlas or an Animate folder";
            return false;
        }
    }
    if (animate) {
        const std::string key = looseSheetKey(atlas);
        const AnimateAtlas* parsed = atlases.getAnimate(key);
        if (!parsed) { error = "the Animate atlas could not be read"; return false; }
        image = atlas.parent_path() / fs::u8path(parsed->imageFile());
        for (const std::string& symbol : parsed->symbolNames()) {
            const int count = parsed->frameCount(symbol);
            if (count <= 0) continue;
            AnimationDef definition;
            definition.name = symbol;
            definition.atlasPrefix = symbol;
            definition.fps = 24;
            definition.loop = true;
            out.anims.push_back(definition);
            out.frameCounts.push_back(count);
        }
        if (out.anims.empty()) { error = "the Animate atlas declares no symbols"; return false; }
        out.atlas = key;
    } else {
        if (!fs::is_regular_file(atlas, ec)) { error = "the atlas file is missing"; return false; }
        const std::string key = looseSheetKey(atlas);
        const SparrowAtlas* parsed = atlases.get(key);
        if (!parsed || parsed->frames.empty()) { error = "the atlas could not be read or has no frames"; return false; }
        std::vector<std::string> prefixes;
        for (const AtlasFrame& frame : parsed->frames) {
            const std::string prefix = sparrowPrefixOf(frame.name);
            if (std::find(prefixes.begin(), prefixes.end(), prefix) == prefixes.end())
                prefixes.push_back(prefix);
        }
        for (const std::string& prefix : prefixes) {
            const std::vector<size_t> frames = parsed->framesFor(prefix);
            if (frames.empty()) continue;
            AnimationDef definition;
            definition.name = prefix.empty() ? std::string("frames") : prefix;
            definition.atlasPrefix = prefix;
            definition.allAtlasFrames = prefix.empty();
            definition.fps = 24;
            definition.loop = true;
            out.anims.push_back(definition);
            out.frameCounts.push_back(static_cast<int>(prefix.empty() ? parsed->frames.size() : frames.size()));
        }
        if (out.anims.empty()) { error = "the atlas has no usable frames"; return false; }
        out.atlas = key;
    }
    if (!fs::is_regular_file(image, ec)) { error = "the sheet image (.png) is missing"; return false; }
    out.image = looseSheetKey(image);
    out.animate = animate;
    out.id = "sheet:" + looseSheetKey(animate ? atlas.parent_path() : atlas);
    out.label = (animate ? atlas.parent_path() : atlas).stem().u8string();
    pngHeaderSize(image, out.width, out.height);
    return true;
}

}  // namespace fml
