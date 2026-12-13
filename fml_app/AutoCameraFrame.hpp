#pragma once
#include "../fml_runtime/Scene.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace fml {
// Fit the real rendered character geometry, including Animate's transformed
// pieces. Backgrounds, HUD, invisible characters and missing-image proxies
// must not pull the camera away from the cast.
inline bool frameVisibleCharacters(const UniversalStage& stage, const RenderList& list,
                                   float margin, Camera& result) {
    float minX = std::numeric_limits<float>::infinity(), minY = minX;
    float maxX = -minX, maxY = -minX;
    for (const auto& cmd : list.cmds) {
        if (!cmd.visible || cmd.alpha <= 0.001f || cmd.texture < 0 ||
            cmd.objectIndex < 0 || cmd.objectIndex >= static_cast<int>(stage.objects.size())) continue;
        const auto kind = stage.objects[cmd.objectIndex].kind;
        if (kind != StageObject::Kind::Player && kind != StageObject::Kind::Opponent &&
            kind != StageObject::Kind::Girlfriend) continue;
        if (!cmd.cameraIds.empty() && std::find(cmd.cameraIds.begin(),cmd.cameraIds.end(),"camera:game") == cmd.cameraIds.end()) continue;
        float x[4], y[4], w[4]; drawCmdCorners(cmd,x,y,w);
        bool finite = true;
        for (int i=0; i<4; ++i) finite &= std::isfinite(x[i]) && std::isfinite(y[i]);
        if (!finite) continue;
        for (int i=0; i<4; ++i) {
            minX = std::min(minX,x[i]); minY = std::min(minY,y[i]);
            maxX = std::max(maxX,x[i]); maxY = std::max(maxY,y[i]);
        }
    }
    if (!std::isfinite(minX) || maxX-minX <= 0 || maxY-minY <= 0) return false;
    margin = std::clamp(margin,0.05f,0.4f);
    result = Camera{(minX+maxX)*0.5f,(minY+maxY)*0.5f,
        std::min(1280.0f*(1-2*margin)/(maxX-minX),720.0f*(1-2*margin)/(maxY-minY))};
    result.zoom = std::min(result.zoom,4.0f);
    return std::isfinite(result.zoom) && result.zoom > 0;
}
}
