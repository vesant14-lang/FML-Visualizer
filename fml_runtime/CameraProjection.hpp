#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

namespace fml {

// Flixel scroll is pre-zoom. Zoom scales around the viewport center; it does
// not change the conversion between world center and the stored scroll.
inline float cameraCenterFromScroll(float scroll, float viewportSize) {
    return scroll + viewportSize * 0.5f;
}
inline float cameraScrollFromCenter(float center, float viewportSize) {
    return center - viewportSize * 0.5f;
}
inline float boundedCameraCenter(float center, float viewportSize, float zoom,
                                std::optional<float> minimum,
                                std::optional<float> maximum) {
    const float halfView = viewportSize / (2.0f * std::max(0.001f, zoom));
    // FlxMath.bound applies minimum then maximum, even for a small level.
    if (minimum) center = std::max(center, *minimum + halfView);
    if (maximum) center = std::min(center, *maximum - halfView);
    return center;
}

} // namespace fml
