// Complete mounted poses, not the component atlas. An optional derived export;
// source Animate/Sparrow files are never replaced.
#pragma once
#include "AnimationGif.hpp"
#include "../../third_party/pugixml.hpp"
#include <cmath>
#include <cstring>
#include <sstream>

namespace fml {
struct MountedSheet {
    PreparedGifAnimation png;
    std::string xml, metadata, name;
};
inline bool packMountedSheet(const GifPrepareResult& mounted, const AnimationDef& definition,
                              MountedSheet& out, std::string& error) {
    out = {};
    const auto& source = mounted.animation;
    if (!mounted.ok || source.frames.empty() || source.width <= 0 || source.height <= 0) {
        error = "No hay poses montadas para exportar."; return false;
    }
    constexpr int sideLimit = 8192;
    const int maxColumns = sideLimit / source.width, maxRows = sideLimit / source.height;
    if (maxColumns <= 0 || maxRows <= 0 || source.frames.size() > static_cast<size_t>(maxColumns) * maxRows) {
        error = "La animacion completa no cabe en una hoja de 8192 px. Exporta una secuencia mas corta."; return false;
    }
    const int minimumColumns = static_cast<int>((source.frames.size() + maxRows - 1) / maxRows);
    const int idealColumns = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(source.frames.size()) * source.height / source.width)));
    const int columns = std::clamp(idealColumns,minimumColumns,maxColumns);
    const int rows = static_cast<int>((source.frames.size() + columns - 1) / columns);
    out.png.width = columns * source.width; out.png.height = rows * source.height;
    const auto bytes = static_cast<size_t>(out.png.width) * out.png.height * 4;
    if (bytes > 256u * 1024u * 1024u) { error = "La hoja supera 256 MB de memoria."; return false; }
    out.png.frames.resize(1); out.png.frames.front().rgba.resize(bytes,0);
    pugi::xml_document document;
    auto atlas = document.append_child("TextureAtlas"); atlas.append_attribute("imagePath") = "sheet.png";
    out.name = definition.name;
    const std::string prefix = definition.name.empty() ? "pose" : definition.name;
    for (size_t f = 0; f < source.frames.size(); ++f) {
        if (source.frames[f].rgba.size() != static_cast<size_t>(source.width) * source.height * 4) {
            error = "Una pose tiene datos incompletos."; out = {}; return false;
        }
        const int x = static_cast<int>(f % columns) * source.width;
        const int y = static_cast<int>(f / columns) * source.height;
        for (int row = 0; row < source.height; ++row)
            std::memcpy(out.png.frames.front().rgba.data() + (static_cast<size_t>(y + row) * out.png.width + x) * 4,
                source.frames[f].rgba.data() + static_cast<size_t>(row) * source.width * 4, static_cast<size_t>(source.width) * 4);
        auto frame = atlas.append_child("SubTexture");
        auto number = std::to_string(f); number.insert(0, number.size() < 5 ? 5 - number.size() : 0, '0');
        frame.append_attribute("name") = (prefix + number).c_str();
        frame.append_attribute("x") = x; frame.append_attribute("y") = y;
        frame.append_attribute("width") = source.width; frame.append_attribute("height") = source.height;
    }
    std::ostringstream text; document.save(text,"  "); out.xml = text.str();
    out.metadata = "Complete mounted frames; original atlas unchanged.\nAnimation: " + definition.name +
        "\nPrefix: " + prefix + "\nFPS: " + std::to_string(source.fps) +
        "\nLoop: " + (definition.loop ? "true" : "false") +
        "\nOffsets already baked into the poses. Do not apply the original animation offsets twice.\n" +
        "Anchor compensation (animation offset X/Y): " + std::to_string(-mounted.originX) + ", " + std::to_string(-mounted.originY) +
        "\nEvery frame has the same canvas and anchor, including empty poses.\n";
    return true;
}
} // namespace fml
