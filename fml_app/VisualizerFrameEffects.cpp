#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
#include <cmath>
namespace fml {
void VisualizerEditor::drawFrameEffectControls(Effect& e,float at) {
    drawEffectMaskControls(e);
    if(e.type==EffectType::Glitch) {
        int timing=e.beatSync ? 1 : 0;
        const char* modes[]={uiText("Continuous glitch"),uiText("Rhythmic glitch")};
        if(ImGui::Combo(uiText("Glitch timing"),&timing,modes,2)) {e.beatSync=timing==1;markDirty();}
        ImGui::TextWrapped("%s",uiText("Rhythmic mode can be at rest between hits. Bands divide the image; Tear X/Y displace it. A bound pattern or trigger takes priority."));
    }
    if(e.type==EffectType::Blur) {
        ImGui::TextWrapped("%s",uiText("Radius is the blur reach in pixels. Mix blends the blurred image with the original; it does not resize the object."));
        if(evaluateEffectPropertyBase(e,paramProperty(5),at)>.5f) {
            if(ImGui::Checkbox(uiText("Normalized blur mix"),&e.blurNormalized)) markDirty();
            if(!e.blurNormalized) ImGui::TextWrapped("%s",uiText("Compatibility blur mixes each axis separately. Enable normalized mix to update this effect."));
            const float x=evaluateEffectPropertyBase(e,paramProperty(0),at),y=evaluateEffectPropertyBase(e,paramProperty(1),at);
            int direction=x==1 && y==1 ? 0 : x==1 && y==0 ? 1 : x==0 && y==1 ? 2 : 3;
            const char* names[]={uiText("Both axes"),uiText("Horizontal only"),uiText("Vertical only"),uiText("Custom axes")};
            if(ImGui::Combo(uiText("Blur direction"),&direction,names,4) && direction<3) {
                setEffectPropertyAt(e,paramProperty(0),at,direction==2 ? 0.f : 1.f);
                setEffectPropertyAt(e,paramProperty(1),at,direction==1 ? 0.f : 1.f);
            }
            ImGui::TextWrapped("%s",uiText("Axis weights and angle are in detailed settings. Both axes at zero leave the image sharp."));
        }
    }
    if(e.type==EffectType::TubeTV && ImGui::TreeNode(uiText("TV signal details"))) {
        for(int i=6;i<12;++i) {
            const auto& p=fxOf(e.type).extra[i];
            effectPropertyDrag(e,p.property,uiText(p.label),at,p.step,p.min,p.max,p.format);
        }
        ImGui::TreePop();
    }
    if(e.type==EffectType::Mirror || e.type==EffectType::BlackBars) {
        const bool mirror=e.type==EffectType::Mirror;
        effectPropertyDiamond(e,paramProperty(0),at);ImGui::SameLine();
        int mode=std::clamp(static_cast<int>(std::round(evaluateEffectPropertyBase(e,paramProperty(0),at))),0,2);
        const char* axes[]={uiText("Mirror X"),uiText("Mirror Y"),uiText("Mirror X + Y")};
        const char* layouts[]={uiText("Top and bottom"),uiText("Left and right"),uiText("All four sides")};
        if(ImGui::Combo(uiText(mirror ? "Mirror axes" : "Bar layout"),&mode,mirror ? axes : layouts,3))
            setEffectPropertyAt(e,paramProperty(0),at,static_cast<float>(mode));
        if(mirror && e.refined) {
            effectPropertyDiamond(e,paramProperty(2),at);ImGui::SameLine();
            bool flip=evaluateEffectPropertyBase(e,paramProperty(2),at)>.5f;
            if(ImGui::Checkbox(uiText("Full-frame flip"),&flip)) setEffectPropertyAt(e,paramProperty(2),at,flip ? 1.f : 0.f);
            ImGui::TextWrapped("%s",uiText("Fold repeats one half. Full-frame flip reflects the entire image on the chosen axes."));
        } else if(!mirror) {
            ImGui::TextWrapped("%s",uiText("Amount opens or closes the bars. Keyframe it to animate their entrance; opacity is independent."));
        }
    }
    if(e.type==EffectType::Pulse || e.type==EffectType::CameraZoom) {
        ImGui::TextWrapped("%s",uiText(e.type==EffectType::Pulse ?
            "Pulse animates the same uniform zoom: attack, hold and return. Use Zoom before it for a permanent base scale." :
            "Uniform camera zoom: 0 = 100%, +0.10 = 110%. The centre stays fixed, including when rotating."));
        const float offset=evaluateEffectAmount(e,at);
        ImGui::TextDisabled("%s: %.1f%%",uiText("Target scale"),100*(1+offset));
    }
}
}
