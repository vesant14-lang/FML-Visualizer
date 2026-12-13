#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
namespace fml {
void VisualizerEditor::drawEffectMaskControls(Effect& effect) {
    if(!ImGui::TreeNode(uiText("Effect region mask")))return;
    const bool supported=m_orderedEffects && fxOf(effect.type).kind==FxKind::Post && effect.type!=EffectType::Feedback;
    if(!supported)ImGui::TextWrapped("%s",uiText("Region masks need sequential pixel effects. Object motion, generators and Feedback keep their own controls."));
    ImGui::BeginDisabled(!supported);
    auto& mask=effect.regionMask;int mode=mask.mode==3?1:mask.mode==4?2:0;
    const char* names[]={uiText("Disabled"),uiText("Ellipse"),uiText("Rectangle")};
    if(ImGui::Combo(uiText("Region shape"),&mode,names,3)){mask.mode=mode==1?3:mode==2?4:0;markDirty();}
    if(mask.mode) {
        if(ImGui::SliderFloat2(uiText("Region center"),&mask.centerX,0,1,"%.3f"))markDirty();
        if(ImGui::SliderFloat2(uiText("Region size"),&mask.width,.01f,2,"%.3f"))markDirty();
        if(ImGui::DragFloat(uiText("Region rotation"),&mask.rotation,.5f,0,0,"%.2f deg"))markDirty();
        if(ImGui::SliderFloat(uiText("Region feather"),&mask.feather,0,64,"%.1f px"))markDirty();
        if(ImGui::SliderFloat(uiText("Region strength"),&mask.amount,0,1,"%.2f"))markDirty();
        if(ImGui::Checkbox(uiText("Invert region"),&mask.inverted))markDirty();
        ImGui::TextWrapped("%s",uiText("Only this filter changes inside the region. The object and the other effects keep their alpha and settings."));
    }
    ImGui::EndDisabled();ImGui::TreePop();
}
} // namespace fml
