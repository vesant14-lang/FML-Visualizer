#include "Visualizer.hpp"
#include "UiText.hpp"
#include "VisualizerWidgets.hpp"
#include "../fml_core/VisualCurveEditing.hpp"
#include "../fml_core/VisualTextShape.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fml {
void VisualizerEditor::drawAutomationGraph(VisualizerHost& host) {
    static const char* easings[]={"Linear","Smooth","Ease in","Ease out","Ease in-out","Elastic","Bounce","Hold","Custom curve"};
    const auto easingName=[&](int e){return uiText(easings[std::clamp(e,0,8)]);};
    captureKeyboardArea(viz::VisualKeyArea::Curves);
    Effect* effect=selectedEffect();
    Layer* layer=m_selected>=0 && m_selected<static_cast<int>(m_layers.size()) ? &m_layers[m_selected] : nullptr;
    if(!effect && !layer) { ImGui::TextWrapped("%s",uiText("Select an object or MASTER effect to edit its curves.")); return; }
    const int owner=layer ? layer->id : -1, effectId=effect ? effect->id : -1;
    int& property=effect ? m_effectKeyframeProperty : m_keyframeProperty;
    const auto available=[&](int p) {
        if(effect) return continuousEffectProperty(effect->type,static_cast<EffectProperty>(p));
        if(layer->type==LayerType::Audio || layer->audioGroup) return p==static_cast<int>(LayerProperty::Volume);
        if(p>=static_cast<int>(LayerProperty::TextBend) && p<=static_cast<int>(LayerProperty::TextDepth)) return layer->type==LayerType::Text;
        return p!=static_cast<int>(LayerProperty::Volume) && (p!=static_cast<int>(LayerProperty::FontSize) || layer->type==LayerType::Text);
    };
    const auto label=[&](int p)->const char* {
        if(!effect) return propertyLabel(static_cast<LayerProperty>(p));
        if(p==1) return "Speed";
        const auto* spec=fxSpecFor(effect->type,static_cast<EffectProperty>(p)); return spec ? spec->label : "?";
    };
    const int count=effect ? static_cast<int>(EffectProperty::Count) : static_cast<int>(LayerProperty::Count);
    if(property<0 || property>=count || !available(property)) {
        property=0; while(property<count-1 && !available(property)) ++property;
    }
    ImGui::TextUnformatted(effect ? effect->name.c_str() : layer->name.c_str());
    ImGui::SetNextItemWidth(std::max(120.f,ImGui::GetContentRegionAvail().x*.45f));
    const int previousProperty=property;
    if(ImGui::BeginCombo("##curve-property",uiText(label(property)))) {
        for(int p=0;p<count;++p) if(available(p) && ImGui::Selectable(uiText(label(p)),property==p)) property=p;
        ImGui::EndCombo();
    }
    if(effect && m_effectCurveDialogOpen && previousProperty!=property) openEffectCurveDialog(static_cast<EffectProperty>(property));
    auto& graph=m_curveGraph;
    if(graph.layerId!=owner || graph.effectId!=effectId || graph.property!=property) {
        auto clipboard=std::move(graph.clipboard); graph={}; graph.clipboard=std::move(clipboard);
        graph.layerId=owner; graph.effectId=effectId; graph.property=property;
    }
    ImGui::SameLine(); if(ImGui::Button(uiText("Fit curve"))) graph.fit=true;
    std::vector<PropertyKey> keys;
    if(effect) {
        for(const auto& key:effect->keys) if(static_cast<int>(key.property)==property)
            keys.push_back({key.atMs,key.amount,key.easing,key.curve});
        std::stable_sort(keys.begin(),keys.end(),[](const auto& a,const auto& b){return a.atMs<b.atMs;});
    } else keys=layer->tracks[property].keys;
    const float fallback=effect ? staticEffectProperty(*effect,static_cast<EffectProperty>(property)) : staticProperty(*layer,static_cast<LayerProperty>(property));
    const float clipStart=effect ? effect->startMs : layer->startMs,clipEnd=effect ? effect->endMs : layer->endMs;
    const float playhead=host.positionMs ? static_cast<float>(host.positionMs()) : m_playheadMs;
    const bool locked=layer && layerEditingLocked(layer->id);
    float valueMin=-20000,valueMax=20000;
    if(effect) {
        if(const auto* spec=fxSpecFor(effect->type,static_cast<EffectProperty>(property))) {valueMin=spec->min;valueMax=spec->max;}
        else {valueMin=0;valueMax=100;}
    } else if(property>=static_cast<int>(LayerProperty::ColorR) && property<=static_cast<int>(LayerProperty::ColorA)) {valueMin=0;valueMax=1;}
    else if(property==static_cast<int>(LayerProperty::Opacity)) {valueMin=0;valueMax=1;}
    else if(property==static_cast<int>(LayerProperty::Volume)) {valueMin=0;valueMax=4;}
    else if(!effect && property>=static_cast<int>(LayerProperty::TextBend) && property<=static_cast<int>(LayerProperty::TextDepth)) {const auto& p=viz::textShapeParams()[property-static_cast<int>(LayerProperty::TextBend)];valueMin=p.min;valueMax=p.max;}
    else if(!effect && (property==static_cast<int>(LayerProperty::TiltX) || property==static_cast<int>(LayerProperty::TiltY))) {valueMin=-89;valueMax=89;}
    else if(!effect && property==static_cast<int>(LayerProperty::Depth)) {valueMin=-1500;valueMax=8000;}
    for(const auto& key:keys) {valueMin=std::min(valueMin,key.value);valueMax=std::max(valueMax,key.value);}
    auto ref=[&](float t){return KeyRef{owner,effectId,property,t};};
    auto selected=[&](float t){return keySelected(ref(t));};
    auto selectedIndices=[&] {
        std::vector<int> indices; for(int i=0;i<static_cast<int>(keys.size());++i) if(selected(keys[i].atMs)) indices.push_back(i); return indices;
    };
    const auto commit=[&] {
        if(effect) {
            prepareEffectPropertyAnimation(*effect,static_cast<EffectProperty>(property));
            auto& target=effect->keys;
            target.erase(std::remove_if(target.begin(),target.end(),[&](const auto& key){return static_cast<int>(key.property)==property;}),target.end());
            for(const auto& key:keys) target.push_back({static_cast<EffectProperty>(property),key.atMs,key.value,key.easing,key.curve});
            std::stable_sort(target.begin(),target.end(),[](const auto& a,const auto& b){return a.atMs<b.atMs;});
        } else {layer->tracks[property].keys=keys; syncLinkedScale(*layer,static_cast<LayerProperty>(property));}
        markDirty();
    };
    const auto add=[&](float t,float value) {
        t=std::clamp(t,clipStart,std::max(clipStart,clipEnd));
        if(std::any_of(keys.begin(),keys.end(),[&](const auto& key){return std::abs(key.atMs-t)<1.f;})) return;
        keys.push_back({t,std::clamp(value,valueMin,valueMax),0});
        std::sort(keys.begin(),keys.end(),[](const auto& a,const auto& b){return a.atMs<b.atMs;});
        m_selectedKeys={ref(t)}; commit();
    };
    const auto erase=[&] {
        const auto oldSize=keys.size();
        const float frozen=sampleCurveTrack(keys,playhead,fallback);
        keys.erase(std::remove_if(keys.begin(),keys.end(),[&](const auto& key){return selected(key.atMs);}),keys.end());
        if(keys.size()!=oldSize) {
            if(keys.empty()) {
                if(effect) setStaticEffectProperty(*effect,static_cast<EffectProperty>(property),frozen);
                else setStaticProperty(*layer,static_cast<LayerProperty>(property),sampleProperty(*layer,static_cast<LayerProperty>(property),playhead));
            }
            m_selectedKeys.clear(); commit();
        }
    };
    const auto copy=[&] {
        graph.clipboard.clear();
        for(const auto& key:keys) if(selected(key.atMs)) graph.clipboard.push_back(key);
        if(!graph.clipboard.empty()) {
            const float first=graph.clipboard.front().atMs;
            for(auto& key:graph.clipboard) key.atMs-=first;
        }
    };
    const auto paste=[&] {
        if(graph.clipboard.empty()) return;
        auto inserted=graph.clipboard;
        for(auto& key:inserted) {
            key.atMs+=playhead; key.value=std::clamp(key.value,valueMin,valueMax);
            if(key.atMs<clipStart || key.atMs>clipEnd || std::any_of(keys.begin(),keys.end(),[&](const auto& old){return std::abs(old.atMs-key.atMs)<1.f;})) {
                m_status=uiText("Keys were not pasted: outside the clip or occupied time. Move the playhead."); return;
            }
        }
        m_selectedKeys.clear();
        for(const auto& key:inserted) {keys.push_back(key);m_selectedKeys.push_back(ref(key.atMs));}
        std::sort(keys.begin(),keys.end(),[](const auto& a,const auto& b){return a.atMs<b.atMs;}); commit();
    };
    ImGui::BeginDisabled(locked);
    if(ImGui::SmallButton(uiText("+ Keyframe"))) add(playhead,sampleCurveTrack(keys,playhead,fallback));
    ImGui::SameLine(); if(ImGui::SmallButton(uiText("Delete"))) erase();
    ImGui::SameLine(); if(ImGui::SmallButton(uiText("Copy"))) copy();
    ImGui::SameLine(); if(ImGui::SmallButton(uiText("Paste"))) paste();
    ImGui::EndDisabled();
    ImGui::SameLine(); ImGui::TextDisabled("%zu %s%s",keys.size(),uiText("Keyframes"),locked ? uiText(" / locked") : "");
    auto indices=selectedIndices();
    // LA CURVA QUE LLEGA: la que se edita es la del tramo que ENTRA en la
    // clave elegida (lo guarda la anterior); la primera clave modela su salida.
    const auto shapedOf=[&](int i){return shapedKeyIndex(i,keys.size());};
    if(!indices.empty()) {
        const int shownShaped=shapedOf(indices.front());
        int easing=shownShaped>=0 ? keys[shownShaped].easing : 0;
        ImGui::SetNextItemWidth(155);
        ImGui::BeginDisabled(locked || shownShaped<0);
        if(ImGui::BeginCombo(uiText(indices.front()>0 ? "Curve into the key" : "Curve out of the first key"),easingName(easing))) {
            for(int e=0;e<9;++e) {
                if(ImGui::Selectable(easingName(e),e==easing)) {
                    for(int i:indices) { const int shaped=shapedOf(i); if(shaped>=0) keys[shaped].easing=e; }
                    commit();
                }
                vizui::curveHoverPreview(easingName(e),[&](float t){
                    PropertyKey a;a.atMs=0;a.value=0;a.easing=e;
                    if(shownShaped>=0) a.curve=keys[shownShaped].curve;
                    PropertyKey b;b.atMs=1;b.value=1;
                    return sampleCurveTrack({a,b},t,0);
                },[&]{if(shownShaped>=0) requestCurveHover(owner,effectId,property,keys[shownShaped],keys[shownShaped+1],e);});
            }
            ImGui::EndCombo();
        }
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText(shownShaped<0 ? "A single key has no transition yet: add another and the curve appears here."
            : indices.front()>0 ? "How the value travels from the previous key to this one." : "The first key has no way in: this shapes the way out to the next one."));
        if(indices.size()==1) {
            auto& key=keys[indices.front()];
            ImGui::SameLine(); ImGui::SetNextItemWidth(85); float value=key.value;
            if(ImGui::DragFloat(uiText("Value"),&value,.01f,valueMin,valueMax,"%.3f")) {key.value=std::clamp(value,valueMin,valueMax);commit();}
        }
        ImGui::EndDisabled();
        if(shownShaped>=0 && keys[shownShaped].easing==8)
            ImGui::TextDisabled("%s",uiText("Custom curve: drag the orange handles on the graph. Shift keeps one axis."));
    } else ImGui::TextDisabled("%s",uiText("Select keys; Ctrl adds, drag the background to select."));
    const ImVec2 outer=ImGui::GetCursorScreenPos();
    const ImVec2 size(std::max(100.f,ImGui::GetContentRegionAvail().x),std::max(100.f,ImGui::GetContentRegionAvail().y-22));
    const ImVec2 top(outer.x+55,outer.y+12),bottom(outer.x+size.x-14,outer.y+size.y-25);
    const float w=std::max(1.f,bottom.x-top.x),h=std::max(1.f,bottom.y-top.y);
    graph.screenMin=top;graph.screenMax=bottom;
    if(graph.fit) {
        float first=clipStart,last=clipEnd;
        if(!keys.empty()) {first=std::min(first,keys.front().atMs);last=std::max(last,keys.back().atMs);}
        graph.span=std::max(1000.f,last-first)*1.06f;graph.start=std::max(0.f,first-graph.span*.03f);
        graph.low=fallback;graph.high=fallback;
        for(int i=0;i<=512;++i) {const float v=sampleCurveTrack(keys,first+(last-first)*i/512.f,fallback);graph.low=std::min(graph.low,v);graph.high=std::max(graph.high,v);}
        for(size_t i=0;i<keys.size();++i) {
            graph.low=std::min(graph.low,keys[i].value);graph.high=std::max(graph.high,keys[i].value);
            if(i+1<keys.size() && keys[i].easing==8) for(int handle:{1,3}) {
                const float v=keys[i].value+(keys[i+1].value-keys[i].value)*keys[i].curve[handle];
                graph.low=std::min(graph.low,v);graph.high=std::max(graph.high,v);
            }
        }
        const float margin=std::max(.1f,(graph.high-graph.low)*.15f);graph.low-=margin;graph.high+=margin;graph.fit=false;
    }
    const auto point=[&](float t,float v){return ImVec2(top.x+(t-graph.start)/graph.span*w,bottom.y-(v-graph.low)/(graph.high-graph.low)*h);};
    const auto timeAt=[&](float x){return graph.start+(x-top.x)/w*graph.span;};
    const auto valueAt=[&](float y){return graph.low+(bottom.y-y)/h*(graph.high-graph.low);};
    auto* draw=ImGui::GetWindowDrawList();
    draw->AddRectFilled(outer,{outer.x+size.x,outer.y+size.y},IM_COL32(15,20,28,255),5);
    for(int i=0;i<=5;++i) {
        const float t=graph.start+graph.span*i/5.f,v=graph.low+(graph.high-graph.low)*i/5.f;
        char text[48]; std::snprintf(text,sizeof text,"%.2fs",t/1000);
        const float x=point(t,0).x;draw->AddLine({x,top.y},{x,bottom.y},IM_COL32(42,53,68,255));
        draw->AddText({x-15,bottom.y+5},IM_COL32(150,164,180,255),text);
        const float y=point(0,v).y;draw->AddLine({top.x,y},{bottom.x,y},IM_COL32(42,53,68,255));
        std::snprintf(text,sizeof text,"%.2f",v);draw->AddText({outer.x+3,y-6},IM_COL32(150,164,180,255),text);
    }
    ImGui::SetCursorScreenPos(top);ImGui::InvisibleButton("##full-curve-graph",{w,h},ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered=ImGui::IsItemHovered(),active=ImGui::IsItemActive();
    const auto& io=ImGui::GetIO(); const ImVec2 mouse=io.MousePos;
    int hit=-1,handleHit=-1,segment=-1; float best=81;
    draw->PushClipRect(top,bottom,true);
    ImVec2 previous=point(graph.start,sampleCurveTrack(keys,graph.start,fallback));
    const int samples=std::clamp(static_cast<int>(w),16,1500);
    for(int i=1;i<=samples;++i) {
        const float t=graph.start+graph.span*i/samples;
        const auto next=point(t,sampleCurveTrack(keys,t,fallback));
        draw->AddLine(previous,next,IM_COL32(95,217,224,255),2);previous=next;
    }
    const float playX=point(playhead,0).x;draw->AddLine({playX,top.y},{playX,bottom.y},IM_COL32(255,112,107,255),1.5f);
    for(int i=0;i<static_cast<int>(keys.size());++i) {
        if(keys[i].atMs<graph.start || keys[i].atMs>graph.start+graph.span) continue;
        const auto p=point(keys[i].atMs,keys[i].value);
        const float distance=(mouse.x-p.x)*(mouse.x-p.x)+(mouse.y-p.y)*(mouse.y-p.y);
        if(distance<best) {hit=i;best=distance;}
        draw->AddCircleFilled(p,selected(keys[i].atMs) ? 5.f : 3.5f,selected(keys[i].atMs) ? IM_COL32(255,210,95,255) : IM_COL32(120,225,230,255));
    }
    // Los tiradores del tramo que ENTRA en la clave elegida (o el que sale
    // de la primera): es el tramo que la curva de arriba edita.
    if(indices.size()==1 && shapedOf(indices[0])>=0 && keys[shapedOf(indices[0])].easing==8) {
        segment=shapedOf(indices[0]);const auto& a=keys[segment];const auto& b=keys[segment+1];
        for(int handle=0;handle<2;++handle) {
            const auto p=point(a.atMs+(b.atMs-a.atMs)*a.curve[handle*2],a.value+(b.value-a.value)*a.curve[handle*2+1]);
            draw->AddLine(handle==0 ? point(a.atMs,a.value) : point(b.atMs,b.value),p,IM_COL32(239,176,92,200));
            draw->AddCircle(p,5,IM_COL32(239,176,92,255),12,2);
            if(std::hypot(mouse.x-p.x,mouse.y-p.y)<8 && std::abs(b.value-a.value)>.000001f) handleHit=handle;
        }
    }
    if(hovered && !locked && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        graph.mouseStart=mouse;graph.before=keys;graph.selectionBefore=m_selectedKeys;graph.handle=-1;graph.dragging=false;graph.marquee=false;
        if(handleHit>=0) {graph.handle=handleHit;graph.segment=segment;}
        else if(hit>=0) {
            if(io.KeyCtrl) {
                const auto chosen=ref(keys[hit].atMs);
                if(selected(chosen.atMs)) m_selectedKeys.erase(std::remove_if(m_selectedKeys.begin(),m_selectedKeys.end(),[&](const auto& k){return k.layerId==owner && k.effectId==effectId && k.property==property && std::abs(k.atMs-chosen.atMs)<.5f;}),m_selectedKeys.end());
                else m_selectedKeys.push_back(chosen);
            } else if(!selected(keys[hit].atMs)) m_selectedKeys={ref(keys[hit].atMs)};
            graph.moving=selectedIndices();graph.dragging=!graph.moving.empty();
        } else if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) add(timeAt(mouse.x),valueAt(mouse.y));
        else {graph.marquee=true;if(!io.KeyCtrl && !io.KeyShift) m_selectedKeys.clear();}
    }
    if(active && ImGui::IsMouseDragging(ImGuiMouseButton_Left,2) && !locked) {
        if(graph.handle>=0 && graph.segment>=0 && graph.segment+1<static_cast<int>(keys.size())) {
            auto& a=keys[graph.segment];const auto& b=keys[graph.segment+1];
            a.curve[graph.handle*2]=std::clamp((timeAt(mouse.x)-a.atMs)/std::max(.001f,b.atMs-a.atMs),0.f,1.f);
            if(std::abs(b.value-a.value)>.000001f) a.curve[graph.handle*2+1]=std::clamp((valueAt(mouse.y)-a.value)/(b.value-a.value),-1.f,2.f);
            commit();
        } else if(graph.dragging && keys.size()==graph.before.size()) {
            float dt=(mouse.x-graph.mouseStart.x)/w*graph.span,dv=-(mouse.y-graph.mouseStart.y)/h*(graph.high-graph.low);
            if(io.KeyShift) {if(std::abs(mouse.x-graph.mouseStart.x)>std::abs(mouse.y-graph.mouseStart.y)) dv=0;else dt=0;}
            auto moved=graph.before;
            viz::moveCurveSelection(moved,graph.moving,dt,dv,0,std::max(static_cast<float>(m_durationMs),keys.back().atMs),valueMin,valueMax);
            bool changed=false;
            for(size_t i=0;i<keys.size();++i) changed|=keys[i].atMs!=moved[i].atMs || keys[i].value!=moved[i].value;
            if(changed) {keys=std::move(moved);m_selectedKeys.clear();for(int i:graph.moving) m_selectedKeys.push_back(ref(keys[i].atMs));commit();}
        } else if(graph.marquee) {
            const ImVec2 a(std::min(graph.mouseStart.x,mouse.x),std::min(graph.mouseStart.y,mouse.y)),b(std::max(graph.mouseStart.x,mouse.x),std::max(graph.mouseStart.y,mouse.y));
            draw->AddRectFilled(a,b,IM_COL32(100,190,235,30));draw->AddRect(a,b,IM_COL32(100,190,235,180));
            m_selectedKeys=(io.KeyCtrl || io.KeyShift) ? graph.selectionBefore : std::vector<KeyRef>{};
            for(const auto& key:keys) {const auto p=point(key.atMs,key.value);if(p.x>=a.x && p.x<=b.x && p.y>=a.y && p.y<=b.y && !selected(key.atMs)) m_selectedKeys.push_back(ref(key.atMs));}
        }
    }
    draw->PopClipRect();
    if(!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {graph.dragging=false;graph.marquee=false;graph.handle=-1;}
    if(hovered && io.MouseWheel!=0) {
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        const float factor=std::pow(.85f,io.MouseWheel);
        if(io.KeyCtrl) {
            const float value=valueAt(mouse.y),ratio=(value-graph.low)/(graph.high-graph.low),span=std::clamp((graph.high-graph.low)*factor,.001f,100000.f);
            graph.low=value-ratio*span;graph.high=graph.low+span;
        } else {
            const float t=timeAt(mouse.x),ratio=(t-graph.start)/graph.span;
            graph.span=std::clamp(graph.span*factor,20.f,std::max(1000.f,static_cast<float>(m_durationMs)*4));
            graph.start=std::max(0.f,t-ratio*graph.span);
        }
    }
    if(active && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        graph.start=std::max(0.f,graph.start-io.MouseDelta.x/w*graph.span);
        const float dv=io.MouseDelta.y/h*(graph.high-graph.low);graph.low+=dv;graph.high+=dv;
    }
    if(hovered && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        ImGui::SetTooltip("%.3f s  /  %.4f\n%s",timeAt(mouse.x)/1000,valueAt(mouse.y),uiText("Wheel: time | Ctrl+wheel: value | Middle: pan. Double-click: create | Shift+drag: one axis."));
    }
    if(hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##curve-actions");
    if(ImGui::BeginPopup("##curve-actions")) {
        if(ImGui::MenuItem(uiText("Fit curve"))) graph.fit=true;
        ImGui::BeginDisabled(locked);
        if(ImGui::MenuItem(uiText("Copy"),"Ctrl+C")) copy();
        if(ImGui::MenuItem(uiText("Paste at playhead"),"Ctrl+V",false,!graph.clipboard.empty())) paste();
        if(ImGui::MenuItem(uiText("Delete selected keyframes"),"Del")) erase();
        ImGui::EndDisabled();ImGui::EndPopup();
    }
    if(m_keyboardArea==viz::VisualKeyArea::Curves && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput && !ImGui::IsAnyItemActive() && !locked) {
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A,false)) {m_selectedKeys.clear();for(const auto& key:keys) m_selectedKeys.push_back(ref(key.atMs));}
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C,false)) copy();
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V,false)) paste();
        if(ImGui::IsKeyPressed(ImGuiKey_Delete,false)) erase();
        if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)) m_selectedKeys.clear();
    }
    ImGui::SetCursorScreenPos({outer.x,outer.y+size.y+3});
    ImGui::TextDisabled("%zu | %s",selectedIndices().size(),uiText("Selected keys / seconds / actual value"));
}
}
