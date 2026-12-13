#include "Visualizer.hpp"
#include "UiText.hpp"
#include <cmath>

namespace fml {
namespace {
const char* phases[]={"Entrance","Middle motion","Exit","Clip transition"};
const char* presets[]={"Fade","Slide from left","Slide from right","Slide from below","Zoom in","Zoom out","Turn","Soft focus"};
const char* transitions[]={"Disabled","Cross dissolve","Slide horizontally","Slide vertically","Zoom dissolve"};
const char* curves[]={"Linear","Smooth","Ease in","Ease out","Sine"};
bool seconds(const char* label,float& ms,float low=0) {
    ImGui::TextUnformatted(uiText(label));ImGui::SetNextItemWidth(-1);float v=ms*.001f;
    ImGui::PushID(label);bool changed=ImGui::DragFloat("##seconds",&v,.01f,low,600,"%.3f s",ImGuiSliderFlags_AlwaysClamp);ImGui::PopID();
    if(changed)ms=std::isfinite(v)?std::clamp(v,low,600.f)*1000:low*1000;return changed;
}
bool number(const char* label,float& value,float step,float low,float high) {
    ImGui::TextUnformatted(uiText(label));ImGui::SetNextItemWidth(-1);ImGui::PushID(label);
    bool changed=ImGui::DragFloat("##number",&value,step,low,high,"%.3f",ImGuiSliderFlags_AlwaysClamp);ImGui::PopID();
    if(!std::isfinite(value)){value=low;changed=true;}return changed;
}
bool lookControls(viz::PhaseLook& p) {
    bool changed=false;if(ImGui::TreeNode(uiText("Independent phase effects"))) {
        changed|=number("Phase blur (px)",p.blur,.2f,0,80);
        changed|=number("Phase bloom",p.bloom,.01f,0,3);
        changed|=number("Tinted flash",p.flash,.01f,0,1);
        changed|=number("Phase RGB separation (px)",p.chromatic,.1f,0,40);
        changed|=ImGui::ColorEdit3(uiText("Phase light colour"),p.color.data());
        ImGui::TextWrapped("%s",uiText("These effects belong only to this phase, not to the clip FX stack."));ImGui::TreePop();
    }return changed;
}
}
void VisualizerEditor::drawClipMotionPreview(VisualizerHost& host,const Layer& layer,int part,const viz::MotionPhase* sample,int transition,bool tooltip) {
    // A preset tooltip takes precedence over the inline preview. Sampling two
    // different identities every frame would continually reset the hover clock.
    if(!tooltip && m_phaseHoverClock.lastFrame==ImGui::GetFrameCount())return;
    if(tooltip)ImGui::BeginTooltip();
    ImGui::TextUnformatted(uiText(part==3?"Transition preview":"Animation preview"));
    const float width=tooltip?320.f:std::min(340.f,ImGui::GetContentRegionAvail().x);
    const float fit=std::min(width/std::max(1,m_canvasWidth),210.f/std::max(1,m_canvasHeight));
    const ImVec2 origin=ImGui::GetCursorScreenPos(),end{origin.x+m_canvasWidth*fit,origin.y+m_canvasHeight*fit};
    ImGui::Dummy({end.x-origin.x,end.y-origin.y});auto* draw=ImGui::GetWindowDrawList();draw->PushClipRect(origin,end,true);
    draw->AddRectFilled(origin,end,IM_COL32(20,25,36,255));
    const auto p=sample?*sample:viz::MotionPhase{};
    const float duration=part==3?layer.transition.durationMs:p.durationMs;
    const float cycle=part==1?p.delayMs+2*duration+p.holdMs+p.restMs:duration+(part==3?400:p.delayMs)+400;
    const int identity=layer.id*100+part*20+(part==3?transition:p.preset);
    const float elapsed=std::fmod(m_phaseHoverClock.sample(identity,ImGui::GetFrameCount(),ImGui::GetTime()),std::max(1.f,cycle));
    float progress=0;
    if(part==3)progress=std::clamp(elapsed/std::max(1.f,duration),0.f,1.f);
    else if(part==0)progress=1-viz::motionEase((elapsed-p.delayMs)/std::max(1.f,duration),p.easing);
    else if(part==2)progress=viz::motionEase(elapsed/std::max(1.f,duration),p.easing);
    else if(elapsed>=p.delayMs && elapsed<p.delayMs+duration)progress=viz::motionEase((elapsed-p.delayMs)/std::max(1.f,duration),p.easing);
    else if(elapsed>=p.delayMs && elapsed<p.delayMs+duration+p.holdMs)progress=1;
    else if(elapsed>=p.delayMs && elapsed<p.delayMs+2*duration+p.holdMs)progress=1-viz::motionEase((elapsed-p.delayMs-duration-p.holdMs)/std::max(1.f,duration),p.easing);
    struct Restore {
        VisualizerEditor& e;int parent,only,owner,part,type;float progress;bool rendering;viz::MotionPhase sample;
        ~Restore(){e.m_renderParent=parent;e.m_renderOnlyLayer=only;e.m_phasePreviewOwner=owner;e.m_phasePreviewPart=part;e.m_phasePreviewTransition=type;e.m_phasePreviewProgress=progress;e.m_phasePreviewRendering=rendering;e.m_phasePreviewSample=sample;}
    } restore{*this,m_renderParent,m_renderOnlyLayer,m_phasePreviewOwner,m_phasePreviewPart,m_phasePreviewTransition,m_phasePreviewProgress,m_phasePreviewRendering,m_phasePreviewSample};
    m_phasePreviewRendering=true;m_phasePreviewOwner=layer.id;m_phasePreviewPart=part;m_phasePreviewSample=p;
    if(part==3 && !sample)m_phasePreviewSample.easing=layer.transition.easing;
    m_phasePreviewTransition=transition;m_phasePreviewProgress=progress;m_renderParent=layer.parentGroupId;
    const int source=layerIndexById(layer.transition.sourceId);
    if(part==3 && source>=0) {
        const auto& s=m_layers[source];m_renderOnlyLayer=s.id;
        composeLayers(host,draw,origin,fit,std::clamp(m_playheadMs,s.startMs,std::max(s.startMs,s.endMs-.01f)),nullptr,nullptr);
    } else if(part==3)draw->AddRectFilledMultiColor(origin,end,IM_COL32(220,84,48,255),IM_COL32(96,42,170,255),IM_COL32(60,37,98,255),IM_COL32(230,130,65,255));
    m_renderOnlyLayer=layer.id;
    composeLayers(host,draw,origin,fit,std::clamp(m_playheadMs,layer.startMs,std::max(layer.startMs,layer.endMs-.01f)),nullptr,nullptr);
    draw->PopClipRect();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+width);
    ImGui::TextDisabled("%s",uiText("Live motion on the current image; playback stays unchanged."));
    if(part==3 && source<0)ImGui::TextWrapped("%s",uiText("Test background: choose an outgoing clip for a two-clip preview."));
    ImGui::PopTextWrapPos();if(tooltip)ImGui::EndTooltip();
}
void VisualizerEditor::drawClipMotionInspector(Layer& layer,VisualizerHost& host) {
    ImGui::SeparatorText(uiText("Animations and transitions"));
    ImGui::TextWrapped("%s",uiText("Hover a preset to preview it. Click to apply. Existing keyframes are preserved."));
    if(ImGui::BeginCombo("##motionPart",uiText(phases[m_motionInspectorPart]))) {
        for(int i=0;i<4;++i)if(ImGui::Selectable(uiText(phases[i]),m_motionInspectorPart==i))m_motionInspectorPart=i;
        ImGui::EndCombo();
    }
    const int part=m_motionInspectorPart;bool changed=false;
    ImGui::BeginDisabled(layerEditingLocked(layer.id));
    if(part<3) {
        auto& p=layer.clipMotion.phases[part];
        changed|=ImGui::Checkbox(uiText("Enable this phase"),&p.enabled);
        ImGui::TextUnformatted(uiText("Motion preset"));ImGui::SetNextItemWidth(-1);
        if(ImGui::BeginCombo("##motionPreset",uiText(presets[std::clamp(p.preset,0,7)]))) {
            for(int i=0;i<8;++i) {
                if(ImGui::Selectable(uiText(presets[i]),p.preset==i)){p=viz::motionPreset(i,part);changed=true;}
                if(ImGui::IsItemHovered()){auto sample=viz::motionPreset(i,part);drawClipMotionPreview(host,layer,part,&sample,0,true);}
            }ImGui::EndCombo();
        }
        changed|=seconds("Motion duration",p.durationMs,.001f);
        changed|=seconds(part==2?"Hold final pose before clip end":"Delay before motion",p.delayMs);
        if(part==1) {
            changed|=seconds("Hold at peak",p.holdMs);changed|=seconds("Rest between cycles",p.restMs);
            changed|=ImGui::Checkbox(uiText("Repeat middle motion"),&p.repeat);
        }
        ImGui::TextUnformatted(uiText("Interpolation"));ImGui::SetNextItemWidth(-1);
        if(ImGui::BeginCombo("##phaseCurve",uiText(curves[p.easing]))) {
            for(int i=0;i<5;++i){if(ImGui::Selectable(uiText(curves[i]),p.easing==i)){p.easing=i;changed=true;}
                if(ImGui::IsItemHovered()){auto sample=p;sample.easing=i;drawClipMotionPreview(host,layer,part,&sample,0,true);}}
            ImGui::EndCombo();
        }
        if(ImGui::TreeNode(uiText("Detailed motion"))) {
            changed|=number("Motion X (px)",p.x,1,-100000,100000);changed|=number("Motion Y (px)",p.y,1,-100000,100000);
            changed|=number("Relative scale",p.scale,.01f,.01f,20);changed|=number("Motion rotation (degrees)",p.rotation,1,-1000000,1000000);
            changed|=number("Relative opacity",p.opacity,.01f,0,1);ImGui::TreePop();
        }
        changed|=lookControls(p.look);
        if(layer.clipMotion.fixedEnvelope) {
            ImGui::TextWrapped("%s",uiText("Cut clip: animation timing is preserved from the original clip."));
            if(ImGui::Button(uiText("Fit animation to these clip edges"))){layer.clipMotion.fixedEnvelope=false;changed=true;}
        }
        if(viz::motionWindow(layer.clipMotion,layer.startMs,layer.endMs).scale<1)ImGui::TextWrapped("%s",uiText("Short clip: entrance and exit are shortened proportionally."));
        if(ImGui::TreeNode(uiText("Play preview"))){drawClipMotionPreview(host,layer,part,&p,0,false);ImGui::TreePop();}
    } else {
        auto& t=layer.transition;
        const int s=layerIndexById(t.sourceId);
        ImGui::TextUnformatted(uiText("Outgoing clip"));ImGui::SetNextItemWidth(-1);
        if(ImGui::BeginCombo("##outgoing",s>=0?m_layers[s].name.c_str():uiText("Choose..."))) {
            for(const auto& candidate:m_layers) {
                if(candidate.id==layer.id)break;
                if(candidate.parentGroupId!=layer.parentGroupId || candidate.type==LayerType::Audio || candidate.audioGroup || candidate.maskOnly)continue;
                ImGui::PushID(candidate.id);if(ImGui::Selectable(candidate.name.c_str(),t.sourceId==candidate.id)){t.sourceId=candidate.id;changed=true;}ImGui::PopID();
            }ImGui::EndCombo();
        }
        ImGui::TextUnformatted(uiText("Transition style"));ImGui::SetNextItemWidth(-1);
        if(ImGui::BeginCombo("##transitionStyle",uiText(transitions[t.type]))) {
            for(int i=0;i<5;++i){if(ImGui::Selectable(uiText(transitions[i]),t.type==i)){t.type=i;changed=true;}
                if(i && ImGui::IsItemHovered())drawClipMotionPreview(host,layer,3,nullptr,i,true);}
            ImGui::EndCombo();
        }
        changed|=seconds("Transition duration",t.durationMs,.001f);
        ImGui::TextUnformatted(uiText("Interpolation"));ImGui::SetNextItemWidth(-1);
        if(ImGui::BeginCombo("##transitionCurve",uiText(curves[t.easing]))) {
            for(int i=0;i<5;++i){if(ImGui::Selectable(uiText(curves[i]),t.easing==i)){t.easing=i;changed=true;}
                if(ImGui::IsItemHovered()){viz::MotionPhase sample;sample.easing=i;drawClipMotionPreview(host,layer,3,&sample,std::max(1,t.type),true);}}
            ImGui::EndCombo();
        }
        if(t.type) {
            if(const char* why=transitionError(layer))ImGui::TextWrapped("%s",uiText(why));
            else ImGui::TextDisabled("%s: %.3f s",uiText("Actual overlap used"),(transitionEnd(layer)-layer.startMs)*.001f);
            if(ImGui::Button(uiText("Create transition overlap")))createTransitionOverlap(layer.id);
            ImGui::TextWrapped("%s",uiText("Moves this clip and its contents. Does not move other clips or change audio fades."));
        }
        changed|=lookControls(t.look);
        ImGui::TextWrapped("%s",uiText("Transition effects act on the incoming image, peak in the middle and return to zero."));
        if(ImGui::TreeNode(uiText("Play preview"))){drawClipMotionPreview(host,layer,3,nullptr,std::max(1,t.type),false);ImGui::TreePop();}
    }
    ImGui::EndDisabled();if(changed)markDirty();
}
}
