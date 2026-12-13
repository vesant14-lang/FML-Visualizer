// fml_app — Escritor GIF animado, deliberadamente independiente de la UI.
//
// Recibe frames RGBA ya montados sobre un lienzo comun. La preparacion de
// atlas/offsets vive en AnimationGif; esta unidad solo se ocupa de producir un
// GIF89a valido y de sustituir el destino de forma atomica.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace fml {

struct GifRgbaFrame {
    std::vector<std::uint8_t> rgba;
};

struct PreparedGifAnimation {
    int width = 0;
    int height = 0;
    int fps = 24;
    bool loop = true;
    std::vector<GifRgbaFrame> frames;
    // Retardo por frame en centisegundos. Vacio = ritmo uniforme derivado de
    // `fps`, que es el caso de una sola animacion. Una secuencia encadena
    // animaciones con fps distintos y ahi cada frame trae el suyo; si esta
    // relleno debe tener exactamente tantas entradas como frames.
    std::vector<int> frameDelaysCs;
};

struct GifWriteResult {
    bool ok = false;
    std::size_t bytes = 0;
    std::string error;
};

GifWriteResult writeAnimatedGif(const std::filesystem::path& destination,
                                const PreparedGifAnimation& animation);

// Escribe UN frame ya montado como PNG RGBA, con la misma sustitucion atomica.
// Sale del mismo lienzo que el GIF y sin cuantizar a 256 colores, asi que el
// PNG conserva el degradado y el alpha exactos del spritesheet.
GifWriteResult writeMountedPng(const std::filesystem::path& destination,
                               const PreparedGifAnimation& animation,
                               std::size_t frameIndex);

}  // namespace fml
