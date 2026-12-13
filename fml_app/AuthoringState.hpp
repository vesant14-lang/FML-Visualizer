#pragma once

#include "../fml_core/Model.hpp"

namespace fml::authoring {
// These comparisons describe the declarative fields currently editable by
// Base. Preview/runtime state, resolved textures and parser offsets are not
// edits. Save, reload and context replacement must use the same definition.
inline bool objectModified(const StageObject& saved, const StageObject& current) {
    const bool cameraChanged = saved.hasCamOffset != current.hasCamOffset ||
        ((saved.hasCamOffset || current.hasCamOffset) &&
         (saved.camOffset.x != current.camOffset.x || saved.camOffset.y != current.camOffset.y));
    return saved.position.x != current.position.x || saved.position.y != current.position.y ||
        saved.scroll.x != current.scroll.x || saved.scroll.y != current.scroll.y ||
        saved.scale.x != current.scale.x || saved.scale.y != current.scale.y ||
        saved.alpha != current.alpha || saved.zoomFactor != current.zoomFactor ||
        saved.flipX != current.flipX || saved.angle != current.angle ||
        cameraChanged || saved.properties != current.properties;
}

inline bool stageModified(const UniversalStage& saved, const UniversalStage& current) {
    if (saved.id != current.id || saved.sourcePath != current.sourcePath ||
        saved.objects.size() != current.objects.size() || saved.zoom!=current.zoom ||
        saved.hasStartCamPosX!=current.hasStartCamPosX || saved.hasStartCamPosY!=current.hasStartCamPosY ||
        ((saved.hasStartCamPosX || current.hasStartCamPosX) && saved.startCamPos.x!=current.startCamPos.x) ||
        ((saved.hasStartCamPosY || current.hasStartCamPosY) && saved.startCamPos.y!=current.startCamPos.y)) return true;
    for (size_t i = 0; i < current.objects.size(); ++i)
        if (objectModified(saved.objects[i], current.objects[i])) return true;
    return false;
}

inline bool characterModified(const UniversalCharacter& saved,
                              const UniversalCharacter& current) {
    if (saved.id != current.id || saved.sourcePath != current.sourcePath ||
        saved.position.x != current.position.x || saved.position.y != current.position.y ||
        saved.camOffset.x != current.camOffset.x || saved.camOffset.y != current.camOffset.y ||
        saved.scale != current.scale || saved.holdTime != current.holdTime ||
        saved.flipX != current.flipX || saved.icon != current.icon ||
        saved.healthColor != current.healthColor || saved.anims.size() != current.anims.size())
        return true;
    for (size_t i = 0; i < current.anims.size(); ++i) {
        const auto& a = saved.anims[i];
        const auto& b = current.anims[i];
        if (a.offset.x != b.offset.x || a.offset.y != b.offset.y ||
            a.fps != b.fps || a.loop != b.loop) return true;
    }
    return false;
}
} // namespace fml::authoring
