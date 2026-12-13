#pragma once
#include "../fml_runtime/PreviewLayers.hpp"
#include "../../third_party/imgui/imgui.h"

namespace fml {
inline bool stageLayersControl(const UniversalStage& stage,PreviewLayerMask& mask,
        const char* label="Layers",const char* title="Visible stage layers",const char* show="Show all",
        const char* hide="Hide all",const char* hint="Preview only; export keeps every original layer.") {
    int total=0,visible=0;
    for(size_t i=0;i<stage.objects.size();++i) if(PreviewLayerMask::selectable(stage.objects[i])) {
        ++total; if(mask.shown(stage,i)) ++visible;
    }
    ImGui::PushID("stage-layers");
    const std::string button=std::string(label)+" "+std::to_string(visible)+"/"+std::to_string(total);
    if(ImGui::Button(button.c_str())) ImGui::OpenPopup("layers");
    bool changed=false;
    if(ImGui::BeginPopup("layers")) {
        ImGui::TextUnformatted(title);
        if(ImGui::Button(show)) {mask.all(stage,true);changed=true;}
        ImGui::SameLine();
        if(ImGui::Button(hide)) {mask.all(stage,false);changed=true;}
        ImGui::BeginChild("layer-list",ImVec2(300,220),ImGuiChildFlags_Borders);
        for(size_t i=0;i<stage.objects.size();++i) {
            const auto& object=stage.objects[i];
            if(!PreviewLayerMask::selectable(object)) continue;
            ImGui::PushID(static_cast<int>(i));
            bool shown=mask.shown(stage,i);
            const std::string name=object.name.empty() ? "Layer "+std::to_string(i+1) : object.name;
            if(ImGui::Checkbox(name.c_str(),&shown)) {mask.set(stage,i,shown);changed=true;}
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+300);ImGui::TextUnformatted(hint);ImGui::PopTextWrapPos();
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return changed;
}
} // namespace fml
