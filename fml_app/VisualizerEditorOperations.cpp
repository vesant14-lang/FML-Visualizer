#include "Visualizer.hpp"
#include "UiText.hpp"
#include "UiPopup.hpp"
#include "../fml_core/VisualEditorOperations.hpp"
#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace fml {
bool VisualizerEditor::closeTrackGaps(int owner,float at,bool all) {
    const int index=layerIndexById(owner);if(index<0 || m_export.running)return false;
    const auto layout=timelineLayout(28,17);
    const auto anchor=std::find_if(layout.rows.begin(),layout.rows.end(),[&](const auto& r){return r.index==index;});
    if(anchor==layout.rows.end()){m_status=uiText("Reveal this track before closing gaps.");return false;}
    const auto& selected=m_layers[index];std::vector<viz::GapClip> clips;
    for(const auto& row:layout.rows) {
        const auto& l=m_layers[row.index];
        if(row.offset!=anchor->offset || l.parentGroupId!=selected.parentGroupId ||
           (l.type==LayerType::Audio || l.audioGroup)!=(selected.type==LayerType::Audio || selected.audioGroup))continue;
        const bool locked=layerEditingLocked(l.id) || std::any_of(m_layers.begin(),m_layers.end(),[&](const auto& child){return descendantOf(child.id,l.id) && layerEditingLocked(child.id);});
        clips.push_back({l.id,l.startMs,l.endMs,locked});
    }
    const auto plan=viz::planCloseGaps(clips,at,all);
    if(!plan.error.empty()){m_status=uiText(plan.error.c_str());return false;}
    if(plan.shifts.empty()){m_status=uiText("There is no gap between clips at this position.");return false;}
    std::unordered_map<int,float> moved;
    for(const auto& s:plan.shifts)for(const auto& l:m_layers)
        if(l.id==s.id || descendantOf(l.id,s.id))moved[l.id]=float(s.delta);
    const auto delta=[&](int id){const auto i=moved.find(id);return i==moved.end()?0.f:i->second;};
    for(const auto& l:m_layers)if(l.transition.type && delta(l.id)!=delta(l.transition.sourceId)) {
        m_status=uiText("Closing this gap would separate linked transition clips. Disable that transition first.");return false;
    }
    // Validate the complete proposed move before touching any clip.
    for(const auto& l:m_layers)if(moved.count(l.id)) {
        if(!std::isfinite(l.startMs+delta(l.id)) || l.startMs+delta(l.id)<0 || layerEditingLocked(l.id))return false;
        const int p=layerIndexById(l.parentGroupId);
        if(p>=0 && l.startMs+delta(l.id)<m_layers[p].startMs+delta(m_layers[p].id)-.001f) {
            m_status=uiText("The move would place a clip before its parent group.");return false;
        }
    }
    pushUndoSnapshot(uiText("Edit"));
    for(const auto& s:plan.shifts) {
        auto& l=m_layers[layerIndexById(s.id)];l.startMs+=float(s.delta);l.endMs+=float(s.delta);
        shiftLayerContent(l,float(s.delta));
    }
    for(auto& key:m_selectedKeys)key.atMs+=delta(key.layerId);
    markDirty();pushUndoSnapshot(uiText(all?"Close track gaps":"Close track gap"));m_changedSinceSnapshot=false;
    m_status=uiText("Track gaps closed. Other tracks and source offsets are unchanged.");return true;
}
void VisualizerEditor::copyLayerAttributes() {
    if(m_selected<0 || m_selected>=int(m_layers.size()))return;
    m_attributeClipboard=std::make_shared<Layer>(m_layers[m_selected]);
    m_attributeDocumentSerial=m_documentSerial;
    m_status=uiText("Clip attributes copied. Use Paste attributes on the target clips.");
}
void VisualizerEditor::requestPasteAttributes() {
    m_attributeError.clear();m_attributeTargets=m_multiLayers;
    if(m_attributeTargets.empty() && m_selected>=0)m_attributeTargets.push_back(m_layers[m_selected].id);
    if(!m_attributeClipboard || m_attributeDocumentSerial!=m_documentSerial || m_attributeTargets.empty()) {
        m_status=uiText("Copy attributes from a clip in this document first.");return;
    }
    const bool audio=m_attributeClipboard->type==LayerType::Audio || m_attributeClipboard->audioGroup;
    m_pasteTransform=!audio;m_pasteAudio=audio;m_pasteEffects=m_pasteAnimation=m_pasteColor=false;
    m_pasteAttributesOpen=true;
}
bool VisualizerEditor::pasteLayerAttributes(const std::vector<int>& targets) {
    if(!m_attributeClipboard || m_attributeDocumentSerial!=m_documentSerial || m_export.running)return false;
    if(!m_pasteTransform&&!m_pasteColor&&!m_pasteEffects&&!m_pasteAnimation&&!m_pasteAudio) {
        m_attributeError=uiText("Choose at least one attribute category.");return false;
    }
    const Layer source=*m_attributeClipboard;
    const bool audio=source.type==LayerType::Audio || source.audioGroup;
    std::vector<Layer> edits;std::unordered_set<int> unique;
    const auto transform=[](int p){return p<=int(LayerProperty::Rotation) || p==int(LayerProperty::Opacity) || (p>=int(LayerProperty::TiltX) && p<=int(LayerProperty::Depth));};
    const auto color=[](int p){return p>=int(LayerProperty::ColorR) && p<=int(LayerProperty::ColorA);};
    for(int id:targets)if(unique.insert(id).second) {
        const int i=layerIndexById(id);
        if(i<0 || layerEditingLocked(id)){m_attributeError=uiText("Unlock the target clips and parent groups first.");return false;}
        const auto& old=m_layers[i];
        if((old.type==LayerType::Audio || old.audioGroup)!=audio || (audio && (m_pasteTransform || m_pasteColor)) || (!audio && m_pasteAudio)) {
            m_attributeError=uiText("Paste attributes into clips of the same audio or video domain.");return false;
        }
        Layer target=old;const float shift=target.startMs-source.startMs;
        if(m_pasteTransform) {
            target.x=source.x;target.y=source.y;target.scaleX=source.scaleX;target.scaleY=source.scaleY;
            target.rotation=source.rotation;target.opacity=source.opacity;target.tiltX=source.tiltX;target.tiltY=source.tiltY;target.depth=source.depth;
            for(int p=0;p<int(LayerProperty::Count);++p)if(transform(p))target.tracks[p].keys.clear();
        }
        if(m_pasteColor) {
            target.color=source.color;target.gradientColor=source.gradientColor;
            for(int p=0;p<int(LayerProperty::Count);++p)if(color(p))target.tracks[p].keys.clear();
        }
        if(m_pasteAudio) {
            target.volume=source.volume;target.audioPan=source.audioPan;target.audioMuted=source.audioMuted;
            target.audioFadeInMs=source.audioFadeInMs;target.audioFadeOutMs=source.audioFadeOutMs;
            target.audioFadeInCurve=source.audioFadeInCurve;target.audioFadeOutCurve=source.audioFadeOutCurve;
            target.audioFadeClock=source.audioFadeClock;target.audioFadeClock.shift(shift);
            target.tracks[int(LayerProperty::Volume)].keys.clear();
        }
        if(m_pasteAnimation) {
            for(int p=0;p<int(LayerProperty::MaskCenterX);++p) {
                const bool common=audio?p==int(LayerProperty::Volume):p!=int(LayerProperty::Volume) &&
                    (p!=int(LayerProperty::FontSize) && !(p>=int(LayerProperty::TextBend) && p<=int(LayerProperty::TextDepth)) ||
                     (source.type==LayerType::Text && target.type==LayerType::Text));
                if(!common)continue;
                target.tracks[p]=source.tracks[p];
                for(auto& key:target.tracks[p].keys)key.atMs+=shift;
            }
            if(!audio) {
            target.fadeInMs=source.fadeInMs;target.fadeOutMs=source.fadeOutMs;
            target.fadeInCurve=source.fadeInCurve;target.fadeOutCurve=source.fadeOutCurve;
            target.videoFadeClock=source.videoFadeClock;target.videoFadeClock.shift(shift);
            target.clipMotion=source.clipMotion;
            if(target.clipMotion.fixedEnvelope){target.clipMotion.startMs+=shift;target.clipMotion.endMs+=shift;}
            }
        }
        if(m_pasteEffects) {
            target.effects=source.effects;
            for(auto& effect:target.effects) {effect.startMs+=shift;effect.endMs+=shift;effect.contentClock.shift(shift);for(auto& key:effect.keys)key.atMs+=shift;}
        }
        for(const auto& track:target.tracks)for(const auto& key:track.keys)if(!std::isfinite(key.atMs)) {
            m_attributeError=uiText("The pasted keys would fall before the document. Move the target clip later.");return false;
        }
        for(const auto& effect:target.effects)if(!std::isfinite(effect.startMs) || effect.startMs<0) {
            m_attributeError=uiText("The pasted effects would fall before the document. Move the target clip later.");return false;
        }
        for(const auto& effect:target.effects)for(const auto& key:effect.keys)if(!std::isfinite(key.atMs)) {
            m_attributeError=uiText("The pasted keys would fall before the document. Move the target clip later.");return false;
        }
        // Source, type, duration, parent, audioSourceMs, masks and transitions are
        // intentionally retained from the target. No decoder is copied from source.
        edits.push_back(std::move(target));
    }
    if(edits.empty())return false;
    pushUndoSnapshot(uiText("Edit"));
    for(auto& target:edits) {
        if(m_pasteEffects)for(auto& effect:target.effects)effect.id=m_nextId++;
        m_layers[layerIndexById(target.id)]=std::move(target);
    }
    markDirty();pushUndoSnapshot(uiText("Paste clip attributes"));m_changedSinceSnapshot=false;
    m_status=uiText("Attributes pasted. Target media, timing and groups are preserved.");return true;
}
void VisualizerEditor::drawPasteAttributesDialog() {
    const std::string title=std::string(uiText("Paste attributes"))+"###viz-paste-attributes";
    if(m_pasteAttributesOpen){ImGui::OpenPopup(title.c_str());m_pasteAttributesOpen=false;}
    centerNextModal();ImGui::SetNextWindowSize({460,0},ImGuiCond_Appearing);
    if(!ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize))return;
    const bool available=m_attributeClipboard && m_attributeDocumentSerial==m_documentSerial;
    if(!available){ImGui::CloseCurrentPopup();ImGui::EndPopup();return;}
    ImGui::TextWrapped("%s: %s",uiText("Source"),m_attributeClipboard->name.c_str());
    ImGui::Text("%s: %d",uiText("Target clips"),int(m_attributeTargets.size()));
    const bool audio=m_attributeClipboard->type==LayerType::Audio || m_attributeClipboard->audioGroup;
    ImGui::BeginDisabled(audio);
    ImGui::Checkbox(uiText("Transform and opacity"),&m_pasteTransform);
    ImGui::Checkbox(uiText("Object colors"),&m_pasteColor);ImGui::EndDisabled();
    ImGui::Checkbox(uiText("Replace effect stack"),&m_pasteEffects);
    ImGui::Checkbox(uiText("Object animation and fades"),&m_pasteAnimation);
    ImGui::BeginDisabled(!audio);ImGui::Checkbox(uiText("Audio gain, pan and fades"),&m_pasteAudio);ImGui::EndDisabled();
    ImGui::TextWrapped("%s",uiText("Keys align to the target start without stretching. Media, duration, masks, transitions and modulation bindings stay on the target."));
    if(!m_attributeError.empty())ImGui::TextWrapped("%s",m_attributeError.c_str());
    if(ImGui::Button(uiText("Apply")) && pasteLayerAttributes(m_attributeTargets))ImGui::CloseCurrentPopup();
    ImGui::SameLine();if(ImGui::Button(uiText("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape,false))ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
void VisualizerEditor::drawEditorClipActions(int id) {
    if(m_export.running)return;
    ImGui::Separator();
    if(ImGui::MenuItem(uiText("Copy attributes")))copyLayerAttributes();
    if(ImGui::MenuItem(uiText("Paste attributes..."),nullptr,false,m_attributeClipboard && m_attributeDocumentSerial==m_documentSerial))requestPasteAttributes();
    const int mediaIndex=layerIndexById(id);const bool media=mediaIndex>=0&&(m_layers[mediaIndex].type==LayerType::Video||m_layers[mediaIndex].type==LayerType::Audio);
    ImGui::BeginDisabled(!media);
    if(ImGui::MenuItem(uiText("Slip clip contents...")))requestSlipDialog(id);
    if(ImGui::MenuItem(uiText("Roll cut with next clip..."),nullptr,false,rollNeighbor(id,false)>=0))requestRollDialog(id);
    if(ImGui::MenuItem(uiText("Roll cut with previous clip..."),nullptr,false,rollNeighbor(id,true)>=0))requestRollDialog(id,true);
    ImGui::EndDisabled();
    if(ImGui::MenuItem(uiText("Close gap before this clip"))) {
        const int i=layerIndexById(id);if(i>=0)closeTrackGaps(id,std::nextafter(m_layers[i].startMs,0.f),false);
    }
    if(ImGui::MenuItem(uiText("Close all gaps in this track")))closeTrackGaps(id,m_playheadMs,true);
}
bool VisualizerEditor::setClipFade(int id,bool audio,bool out,float duration,int curve) {
    const int i=layerIndexById(id);if(i<0 || layerEditingLocked(id) || m_export.running || !std::isfinite(duration))return false;
    auto& layer=m_layers[i];const float span=std::max(0.f,layer.endMs-layer.startMs);
    duration=std::clamp(duration,0.f,span);curve=std::clamp(curve,0,3);
    float& value=audio?(out?layer.audioFadeOutMs:layer.audioFadeInMs):(out?layer.fadeOutMs:layer.fadeInMs);
    int& easing=audio?(out?layer.audioFadeOutCurve:layer.audioFadeInCurve):(out?layer.fadeOutCurve:layer.fadeInCurve);
    auto& clock=audio?layer.audioFadeClock:layer.videoFadeClock;
    if(value==duration && easing==curve && (!clock.fixed || (out?clock.end==layer.endMs:clock.start==layer.startMs)))return false;
    if(clock.fixed){if(out)clock.end=layer.endMs;else clock.start=layer.startMs;}
    value=duration;easing=curve;markDirty();return true;
}
} // namespace fml
