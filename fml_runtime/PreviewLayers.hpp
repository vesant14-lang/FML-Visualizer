#pragma once
#include "Scene.hpp"
#include <set>

namespace fml {
// Separate from authored StageObject::visible: never serialized or exported.
struct PreviewLayerMask {
    std::set<std::string> hidden;
    static bool selectable(const StageObject& o) {
        return o.kind==StageObject::Kind::Sprite || o.kind==StageObject::Kind::Box;
    }
    static std::string key(const UniversalStage& stage,size_t index) {
        const auto& object=stage.objects[index];
        return stage.sourcePath+"\x1f"+stage.id+"\x1f"+std::to_string(index)+"\x1f"+object.runtimeObjectId;
    }
    bool shown(const UniversalStage& stage,size_t index) const { return !hidden.count(key(stage,index)); }
    void set(const UniversalStage& stage,size_t index,bool visible) {
        const auto id=key(stage,index);
        if(visible) hidden.erase(id); else hidden.insert(id);
    }
    void all(const UniversalStage& stage,bool visible) {
        for(size_t i=0;i<stage.objects.size();++i) if(selectable(stage.objects[i])) set(stage,i,visible);
    }
    void apply(const UniversalStage& original,RenderList& render) const {
        for(auto& cmd:render.cmds) if(cmd.objectIndex>=0 && static_cast<size_t>(cmd.objectIndex)<original.objects.size() &&
            selectable(original.objects[cmd.objectIndex]) && !shown(original,cmd.objectIndex)) cmd.visible=false;
    }
};
} // namespace fml
