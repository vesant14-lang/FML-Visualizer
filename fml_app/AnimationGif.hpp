// Convierte una animacion de Codename ya resuelta a frames RGBA montados.
// Respeta orden/indices, trim Sparrow/Packer, offset, flip y matrices Animate.
#pragma once

#include "GifWriter.hpp"

#include "../fml_core/Model.hpp"
#include "../fml_formats/AnimateAtlas.hpp"
#include "../fml_formats/SparrowAtlas.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fml {

struct GifPrepareResult {
    bool ok = false;
    PreparedGifAnimation animation;
    std::string error;
    std::string note;
    int originX = 0, originY = 0; // mounted canvas origin, before export packing
};

// Un paso de una secuencia: una animacion y cuantas veces seguidas se repite.
// Existe porque hay mods cuyo reposo no es `idle` sino la alternancia
// `danceLeft`/`danceRight` de GF, y verla una sola vez no dice nada.
struct AnimationSequenceStep {
    AnimationDef definition;
    int repeat = 1;
};

GifPrepareResult prepareMountedAnimationGif(
    const std::vector<std::uint8_t>& encodedImage,
    const AnimationDef& definition,
    const SparrowAtlas* sparrow,
    const AnimateAtlas* animate,
    bool characterFlipX,
    bool characterFlipY,
    bool loop);

// Encadena varias animaciones en un solo GIF. El lienzo es la union de los de
// cada paso, asi que cada animacion conserva su propio offset y no se recentra
// nada: un `singRIGHT` detras de un `idle` salta lo que salta en el juego.
GifPrepareResult prepareMountedAnimationSequenceGif(
    const std::vector<std::uint8_t>& encodedImage,
    const std::vector<AnimationSequenceStep>& steps,
    const SparrowAtlas* sparrow,
    const AnimateAtlas* animate,
    bool characterFlipX,
    bool characterFlipY,
    bool loop);

}  // namespace fml
