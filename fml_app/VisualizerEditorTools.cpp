#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualEditorOperations.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fml {
namespace { std::string editorToolTime(double ms){char text[64];std::snprintf(text,sizeof text,"%02d:%06.3f",int(ms/60000),std::fmod(ms*.001,60.));return text;} }
void VisualizerEditor::requestCutPreview(int id,float at,const ImVec2& minimum,const ImVec2& maximum) {
    const int i=layerIndexById(id);if(i<0 || layerEditingLocked(id) || m_export.running)return;
    m_cutAudition={id,ImGui::GetFrameCount(),at,minimum,maximum};
}
bool VisualizerEditor::cutPreviewActive(const VisualizerHost& host) const {
    if(!ImGui::GetCurrentContext() || m_tool!=Tool::Cut || m_export.running ||
       (host.playing && host.playing()) || ImGui::IsKeyPressed(ImGuiKey_Escape,false))return false;
    const int age=ImGui::GetFrameCount()-m_cutAudition.frame;
    const int i=layerIndexById(m_cutAudition.layer);
    return age>=0 && age<=1 && i>=0 && m_layers[i].type!=LayerType::Audio && !m_layers[i].audioGroup &&
        !layerEditingLocked(m_cutAudition.layer) && m_cutAudition.at>m_layers[i].startMs && m_cutAudition.at<m_layers[i].endMs &&
        ImGui::IsMouseHoveringRect(m_cutAudition.minimum,m_cutAudition.maximum,false);
}
bool VisualizerEditor::composeCutPreview(VisualizerHost& host,ImDrawList* draw,const ImVec2& origin,float fit) {
    if(!cutPreviewActive(host))return false;
    const auto& layer=m_layers[layerIndexById(m_cutAudition.layer)];
    struct Restore {
        VisualizerEditor& e;int parent,only;bool phase;
        ~Restore(){e.m_renderParent=parent;e.m_renderOnlyLayer=only;e.m_phasePreviewRendering=phase;}
    } restore{*this,m_renderParent,m_renderOnlyLayer,m_phasePreviewRendering};
    m_renderParent=layer.parentGroupId;m_renderOnlyLayer=layer.id;m_phasePreviewRendering=true;
    composeLayers(host,draw,origin,fit,m_cutAudition.at,nullptr,nullptr);
    draw->AddText({origin.x+8,origin.y+8},IM_COL32(255,220,145,255),
        (std::string(uiText("Cut preview"))+" · "+editorToolTime(m_cutAudition.at)+" · "+layer.name).c_str());
    return true;
}
void VisualizerEditor::finishTimelineFade() {
    if(m_fadeDragLayer<0)return;
    if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)) {
        const auto before=m_fadeBefore;const bool dirty=m_fadeBeforeDirty;
        m_fadeDragLayer=-1;m_fadeBefore.clear();applyDocumentText(before);m_dirty=dirty;m_changedSinceSnapshot=false;
        return;
    }
    if(!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        pushUndoSnapshot(uiText("Adjust clip fade"));m_changedSinceSnapshot=false;
        m_fadeDragLayer=-1;m_fadeBefore.clear();
    }
}
void VisualizerEditor::drawTimelineOverview() {
    finishTimelineFade();
    ImGui::TextDisabled("%s",uiText("Timeline overview · drag the window or its edges"));
    const ImVec2 at=ImGui::GetCursorScreenPos();const float width=std::max(40.f,ImGui::GetContentRegionAvail().x),height=28;
    ImGui::InvisibleButton("##timeline-overview",{width,height});
    auto* draw=ImGui::GetWindowDrawList();const double duration=std::max(1.,m_durationMs);
    std::array<std::array<int,257>,2> occupancy{};
    for(const auto& l:m_layers)if(compoundScopeContains(l.id)) {
        const int lane=l.type==LayerType::Audio || l.audioGroup;
        const int begin=int(std::clamp(double(l.startMs)/duration*256,0.,255.));
        const int end=int(std::clamp(std::ceil(double(l.endMs)/duration*256),double(begin+1),256.));
        ++occupancy[lane][begin];--occupancy[lane][end];
    }
    draw->AddRectFilled(at,{at.x+width,at.y+height},IM_COL32(27,31,40,255),3);
    for(int lane=0;lane<2;++lane) {
        int count=0;for(int bin=0;bin<256;++bin) {count+=occupancy[lane][bin];if(!count)continue;
            const float left=at.x+width*bin/256.f,right=at.x+width*(bin+1)/256.f;
            draw->AddRectFilled({left,at.y+4+lane*10},{right,at.y+11+lane*10},lane?IM_COL32(93,180,164,170):IM_COL32(164,133,204,170));
        }
    }
    auto range=viz::overviewRange((m_overviewScrollX+m_timelineViewWidth*.5)/std::max(.000001f,85.f*m_timelineZoom/1000.f),
        m_timelineViewWidth/std::max(.000001f,85.f*m_timelineZoom/1000.f),duration);
    if(ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const double target=std::clamp(double(ImGui::GetIO().MousePos.x-at.x)/width,0.,1.)*duration;
        const double grip=duration*7/width;
        m_overviewGrab=std::abs(target-range.start)<grip?1:std::abs(target-range.end)<grip?2:3;
        m_overviewStart=float(range.start);m_overviewEnd=float(range.end);
    }
    if(m_overviewGrab && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const double target=std::clamp(double(ImGui::GetIO().MousePos.x-at.x)/width,0.,1.)*duration;
        if(m_overviewGrab==1)range={std::clamp(target,0.,double(m_overviewEnd)-1),m_overviewEnd};
        else if(m_overviewGrab==2)range={m_overviewStart,std::clamp(target,double(m_overviewStart)+1,duration)};
        else range=viz::overviewRange(target,m_overviewEnd-m_overviewStart,duration);
        m_timelineZoom=std::clamp(float(m_timelineViewWidth*1000/(85*(range.end-range.start))),minTimelineZoom(),24.f);
        m_overviewCenter=float((range.start+range.end)*.5);m_followPlayhead=false;
    } else m_overviewGrab=0;
    if(ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        m_timelineZoom=minTimelineZoom();m_overviewCenter=float(duration*.5);
    }
    const float left=at.x+float(range.start/duration)*width,right=at.x+float(range.end/duration)*width;
    draw->AddRectFilled({left,at.y},{right,at.y+height},IM_COL32(220,208,255,26),2);
    draw->AddRect({left,at.y},{right,at.y+height},IM_COL32(218,194,255,230),2);
    for(float x:{left,right})draw->AddLine({x,at.y+3},{x,at.y+height-3},IM_COL32(238,224,255,255),2);
    const float head=at.x+float(std::clamp(double(m_playheadMs)/duration,0.,1.))*width;
    draw->AddLine({head,at.y},{head,at.y+height},IM_COL32(255,189,102,255),1.5f);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s — %s",editorToolTime(range.start).c_str(),editorToolTime(range.end).c_str());
}
bool VisualizerEditor::drawTimelineFades(int index,ImDrawList* draw,float left,float right,float top,float bottom,float ppm,bool hovered) {
    auto& l=m_layers[index];const bool audio=l.type==LayerType::Audio || l.audioGroup;
    const float span=std::max(1.f,l.endMs-l.startMs),width=right-left;
    const bool active=m_fadeDragLayer==l.id;
    if(width<23 || ppm<=0)return active;
    bool claimed=active;
    ImGui::PushID(l.id);
    for(int side=0;side<2;++side) {
        const bool out=side!=0;
        const float duration=visibleFadeDuration(l,audio,out);
        const int curve=audio?(out?l.audioFadeOutCurve:l.audioFadeInCurve):(out?l.fadeOutCurve:l.fadeInCurve);
        const float handle=out?std::clamp(right-duration*ppm,left+8,right-8):std::clamp(left+duration*ppm,left+8,right-8);
        const float y=top+3;
        if(duration>0)for(int point=0;point<16;++point) {
            const float a=point/16.f,b=(point+1)/16.f;
            const float x0=out?right-duration*ppm+duration*ppm*a:left+duration*ppm*a;
            const float x1=out?right-duration*ppm+duration*ppm*b:left+duration*ppm*b;
            const float v0=viz::editorFadeCurve(out?1-a:a,curve),v1=viz::editorFadeCurve(out?1-b:b,curve);
            draw->AddLine({x0,bottom-v0*(bottom-top)},{x1,bottom-v1*(bottom-top)},IM_COL32(255,239,192,210),1.2f);
        }
        draw->AddRectFilled({handle-3,y-3},{handle+3,y+3},IM_COL32(255,238,184,245),1);
        const auto mouse=ImGui::GetIO().MousePos;
        const bool hit=hovered && m_tool==Tool::Select && std::abs(mouse.x-handle)<=6 && std::abs(mouse.y-y)<=6;
        if(hit){claimed=true;ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            ImGui::SetTooltip("%s · %.3f s\n%s",uiText(audio?(out?"Audio fade out":"Audio fade in"):(out?"Video fade out":"Video fade in")),duration*.001f,
                uiText("Drag to adjust duration. Right-click for curve and exact duration."));
            if(ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !layerEditingLocked(l.id) && !m_export.running) {
                m_fadeBefore=serializeDocumentText();m_fadeBeforeDirty=m_dirty;pushUndoSnapshot(uiText("Edit"));
                m_fadeDragLayer=l.id;m_fadeDragSide=side;m_fadeDragAudio=audio;
                m_layerDrag=TimeEdit::None;m_keyDragLayer=-1;m_marqueeActive=false;selectLayer(index);
            }
            if(ImGui::IsMouseClicked(ImGuiMouseButton_Right))ImGui::OpenPopup(out?"##fade-out":"##fade-in");
        }
        if(ImGui::BeginPopup(out?"##fade-out":"##fade-in")) {
            ImGui::TextUnformatted(uiText(audio?(out?"Audio fade out":"Audio fade in"):(out?"Video fade out":"Video fade in")));
            ImGui::BeginDisabled(layerEditingLocked(l.id) || m_export.running);
            float seconds=duration*.001f;int chosen=curve;
            if(ImGui::DragFloat(uiText("Duration (s)"),&seconds,.01f,0,span*.001f,"%.3f"))setClipFade(l.id,audio,out,seconds*1000,chosen);
            const char* names[]={"Linear","Smooth","Ease in","Ease out"};
            for(int c=0;c<4;++c)if(ImGui::MenuItem(uiText(names[c]),nullptr,curve==c))setClipFade(l.id,audio,out,duration,c);
            ImGui::EndDisabled();ImGui::EndPopup();
        }
    }
    if(active && ImGui::IsMouseDown(ImGuiMouseButton_Left) && !layerEditingLocked(l.id)) {
        const float duration=m_fadeDragSide?(right-ImGui::GetIO().MousePos.x)/ppm:(ImGui::GetIO().MousePos.x-left)/ppm;
        const int curve=audio?(m_fadeDragSide?l.audioFadeOutCurve:l.audioFadeInCurve):(m_fadeDragSide?l.fadeOutCurve:l.fadeInCurve);
        setClipFade(l.id,m_fadeDragAudio,m_fadeDragSide!=0,duration,curve);
    }
    ImGui::PopID();return claimed;
}
void VisualizerEditor::drawAnimationState(ImDrawList* draw,const ImVec2& at,bool animated,bool onKey) const {
    const ImVec2 c(at.x+9,at.y+9);
    const ImU32 color=onKey?IM_COL32(255,199,70,255):animated?IM_COL32(115,199,241,255):IM_COL32(155,164,184,255);
    if(onKey)draw->AddQuadFilled({c.x,c.y-5},{c.x+5,c.y},{c.x,c.y+5},{c.x-5,c.y},color);
    else if(animated){draw->AddLine({c.x-5,c.y+3},{c.x+5,c.y-3},color,2);draw->AddTriangleFilled({c.x+5,c.y-3},{c.x,c.y-3},{c.x+5,c.y+2},color);}
    else {draw->AddCircle(c,5,color,12,1.3f);draw->AddLine({c.x-2,c.y},{c.x+2,c.y},color,1.3f);}
}
void VisualizerEditor::drawAnimationStateLegend() {
    ImGui::TextWrapped("%s",uiText("Property state: fixed / animated / key here"));
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",uiText("Circle: fixed value. Arrow: between keys. Filled diamond: a key at this time. Editing a fixed value does not create animation."));
}
} // namespace fml
