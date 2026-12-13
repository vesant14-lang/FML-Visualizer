#pragma once
#include "CreativeFx.hpp"

namespace fml::fx {
// Shader-time dependency, not editor animation: evaluated parameters, colours
// and geometry always remain in the pixel-cache key. Unknown passes keep time.
// Update alongside shader changes; do not infer this from UI speed controls.
inline bool creativePassReadsTime(const CreativePass& pass) {
    if(!std::isfinite(pass.time))return true;
    switch(pass.type) {
    case CreativeType::Shockwave: return pass.params[5]!=0.f;
    case CreativeType::ClassicFinish:
        // Exact known variants from CreativeFxShader.hpp. Grain (10) and
        // Glitch (15) read time. Future/invalid variants remain conservative.
        return !(pass.variant==11.f || pass.variant==12.f || pass.variant==13.f ||
                 pass.variant==14.f || pass.variant==16.f || pass.variant==17.f);
    case CreativeType::None:
    case CreativeType::Bloom: case CreativeType::RadialBlur: case CreativeType::DirectionalBlur:
    case CreativeType::Kaleidoscope: case CreativeType::Posterize: case CreativeType::Duotone:
    case CreativeType::Halftone: case CreativeType::Exposure: case CreativeType::Emboss:
    case CreativeType::Swirl: case CreativeType::Affine: case CreativeType::TextShape:
    case CreativeType::Perspective: case CreativeType::Vibrance: case CreativeType::ChromaKey:
    case CreativeType::LensDistortion: case CreativeType::ColorBalance: case CreativeType::Negative:
    case CreativeType::Solarize: case CreativeType::EdgeOutline: case CreativeType::Crosshatch:
    case CreativeType::TiltShift: case CreativeType::HexMosaic: case CreativeType::ColourWash:
    case CreativeType::BlackBars: case CreativeType::Blur2D: case CreativeType::DropShadow:
    case CreativeType::HSV: case CreativeType::Smudge: case CreativeType::Starburst:
        return false;
    default: return true; // Liquid, TubeTV and future types.
    }
}
}
