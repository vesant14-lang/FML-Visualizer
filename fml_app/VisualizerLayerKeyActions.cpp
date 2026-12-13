#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
#include <cmath>
namespace fml {
bool VisualizerEditor::createLayerKeys(int id,int channels) {
    const int index=layerIndexById(id);if(index<0 || layerEditingLocked(id)) return false;
    auto& layer=m_layers[index];const float at=m_playheadMs;
    if(!std::isfinite(at) || at<layer.startMs || at>=layer.endMs || at<0 || at>=m_durationMs) {
        m_status=uiText("Move the playhead inside the clip before creating a keyframe.");return false;
    }
    std::vector<LayerProperty> properties;
    if(channels==0 || channels==1) {properties.push_back(LayerProperty::X);properties.push_back(LayerProperty::Y);}
    if(channels==0 || channels==2) {properties.push_back(LayerProperty::ScaleX);properties.push_back(LayerProperty::ScaleY);}
    if(channels==0 || channels==3) properties.push_back(LayerProperty::Rotation);
    if(channels==0 || channels==4) properties.push_back(LayerProperty::Opacity);
    if(layer.type==LayerType::Audio || layer.audioGroup) properties={LayerProperty::Volume};
    if(properties.empty()) return false;
    pushUndoSnapshot(uiText("Edit"));bool changed=false;std::vector<KeyRef> selection;
    for(auto p:properties) {
        if(!propertyHasKeyAt(layer,p,at)) {toggleProperty(layer,p,at);changed=true;}
        selection.push_back({id,-1,int(p),at});
    }
    m_selected=index;m_selectedEffectId=-1;m_selectedKeys=std::move(selection);
    m_keyframeProperty=int(properties.front());m_keyframeEditorOpen=true;
    if(changed) {markDirty();pushUndoSnapshot(uiText("Create group or layer keyframe"));m_changedSinceSnapshot=false;}
    return true;
}
bool VisualizerEditor::createMasterKeys() {
    const float at=m_playheadMs;
    if(!std::isfinite(at) || at<0 || at>=m_durationMs) return false;
    pushUndoSnapshot(uiText("Edit"));
    bool changed=false;
    if(std::none_of(m_masterEffects.begin(),m_masterEffects.end(),[&](const auto& fx){return fx.enabled && at>=fx.startMs && at<fx.endMs;})) {
        // An explicit neutral global control: no light/zoom jump on insertion.
        auto zoom=makeEffect(EffectType::CameraZoom,0,float(m_durationMs));
        zoom.name=uiText("MASTER animation");zoom.amount=0;zoom.beatSync=false;
        zoom.audioBand=EffectAudioBand::Off;zoom.patternId=-1;zoom.triggerLaneId=-1;
        zoom.params[2]=0;zoom.params[9]=0;
        m_masterEffects.push_back(std::move(zoom));changed=true;
    }
    std::vector<KeyRef> selection;
    for(auto& effect:m_masterEffects) {
        if(!effect.enabled || at<effect.startMs || at>=effect.endMs) continue;
        std::vector<EffectProperty> properties={EffectProperty::Amount};
        for(const auto& spec:fxOf(effect.type).extra)
            if(spec.label && std::find(properties.begin(),properties.end(),spec.property)==properties.end()) properties.push_back(spec.property);
        for(auto p:properties) {
            const auto found=std::find_if(effect.keys.begin(),effect.keys.end(),[&](const auto& k){return k.property==p && std::abs(k.atMs-at)<=.5f;});
            if(found==effect.keys.end()) {
                EffectKeyframe key;key.property=p;key.atMs=at;key.amount=evaluateEffectPropertyBase(effect,p,at);
                effect.keys.push_back(key);changed=true;
            }
            selection.push_back({-1,effect.id,int(p),at});
        }
        std::stable_sort(effect.keys.begin(),effect.keys.end(),[](const auto& a,const auto& b){return a.atMs!=b.atMs ? a.atMs<b.atMs : int(a.property)<int(b.property);});
        m_selectedEffectId=effect.id;
    }
    m_selected=-1;m_selectedChannel=-1;m_selectedMarker=-1;m_selectedKeys=std::move(selection);
    m_masterTimelineExpanded=true;m_effectDragMaster=true;m_effectKeyframeProperty=int(EffectProperty::Amount);
    if(changed) {markDirty();pushUndoSnapshot(uiText("Create MASTER keyframe"));m_changedSinceSnapshot=false;}
    return true;
}
void VisualizerEditor::drawLayerKeyActions(int id) {
    const int index=layerIndexById(id);if(index<0) return;
    if(ImGui::MenuItem(uiText(m_layers[index].type==LayerType::Group ? "Create group keyframe" : "Create layer keyframe"))) createLayerKeys(id);
    if(m_layers[index].audioGroup || m_layers[index].type==LayerType::Audio) return;
    if(ImGui::BeginMenu(uiText("Keyframe channels"))) {
        if(ImGui::MenuItem(uiText("Position"))) createLayerKeys(id,1);
        if(ImGui::MenuItem(uiText("Scale"))) createLayerKeys(id,2);
        if(ImGui::MenuItem(uiText("Rotation"))) createLayerKeys(id,3);
        if(ImGui::MenuItem(uiText("Opacity"))) createLayerKeys(id,4);
        ImGui::EndMenu();
    }
}
void VisualizerEditor::drawMasterContextMenu() {
    ImGui::Text("%s: %.3f s",uiText("At playhead"),m_playheadMs*.001f);
    if(ImGui::MenuItem(uiText("Create MASTER keyframe"))) createMasterKeys();
    ImGui::TextWrapped("%s",uiText("Keys the active global effects. Without active effects, creates a neutral global zoom control."));
    ImGui::Separator();
    if(ImGui::MenuItem(uiText("Browse effects..."))) requestEffectBrowser(true);
    if(ImGui::MenuItem(uiText("Expand MASTER effects"))) m_masterTimelineExpanded=true;
    if(ImGui::MenuItem(uiText("Collapse MASTER effects"))) m_masterTimelineExpanded=false;
}
} // namespace fml
