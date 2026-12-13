#include "Visualizer.hpp"
#include "UiText.hpp"
#include "UiPopup.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
namespace fml {
bool VisualizerEditor::retimeSelectedKeys(float offsetMs,float scale) {
    if(m_selectedKeys.empty() || !std::isfinite(offsetMs) || !std::isfinite(scale) || scale<.01f || scale>100) return false;
    const auto reject=[&](const char* reason){m_status=uiText(reason);return false;};
    float pivot=m_selectedKeys.front().atMs;
    for(const auto& ref:m_selectedKeys) pivot=std::min(pivot,ref.atMs);
    using TrackId=std::tuple<int,int,int>;
    std::map<TrackId,std::vector<float*>> tracks;
    std::map<float*,float> changed;
    auto selection=m_selectedKeys;
    for(auto& ref:selection) {
        const int index=layerIndexById(ref.layerId);
        Layer* owner=index>=0 ? &m_layers[index] : nullptr;
        if((ref.layerId>=0 && !owner) || (owner && layerEditingLocked(owner->id))) return reject("Key timing cancelled: a selected owner is locked or missing.");
        float low=owner ? owner->startMs : 0,high=owner ? owner->endMs : float(m_durationMs);
        const TrackId id{ref.layerId,ref.effectId,ref.property};
        if(!tracks.count(id)) {
            auto& track=tracks[id];
            if(ref.effectId>=0) {
                auto& effects=owner ? owner->effects : m_masterEffects;
                const auto found=std::find_if(effects.begin(),effects.end(),[&](const auto& fx){return fx.id==ref.effectId;});
                if(found==effects.end()) return reject("Key timing cancelled: a selected owner is locked or missing.");
                for(auto& key:found->keys) if(int(key.property)==ref.property) track.push_back(&key.atMs);
            } else {
                if(!owner || ref.property<0 || ref.property>=int(LayerProperty::Count)) return false;
                for(auto& key:owner->tracks[ref.property].keys) track.push_back(&key.atMs);
            }
        }
        if(ref.effectId>=0) {
            auto& effects=owner ? owner->effects : m_masterEffects;
            const auto found=std::find_if(effects.begin(),effects.end(),[&](const auto& fx){return fx.id==ref.effectId;});
            low=std::max(low,found->startMs);high=std::min(high,found->endMs);
        }
        const auto& track=tracks[id];
        const auto found=std::find_if(track.begin(),track.end(),[&](const float* at){return std::abs(*at-ref.atMs)<.5f;});
        if(found==track.end()) return reject("Key timing cancelled: selection no longer matches the document.");
        const float next=pivot+(**found-pivot)*scale+offsetMs;
        if(!std::isfinite(next) || next<low || next>high) return reject("Key timing cancelled: a key would leave its clip.");
        changed[*found]=next;ref.atMs=next;
    }
    for(const auto& item:tracks) {
        std::vector<float> times;
        for(float* at:item.second) times.push_back(changed.count(at) ? changed.at(at) : *at);
        std::sort(times.begin(),times.end());
        for(size_t i=1;i<times.size();++i) if(times[i]-times[i-1]<1)
            return reject("Key timing cancelled: keys would overlap on the same property.");
    }
    bool differs=false;for(auto item:changed) differs|=std::abs(*item.first-item.second)>.0001f;
    if(!differs) return false;
    pushUndoSnapshot(uiText("Edit"));
    for(auto item:changed) *item.first=item.second;
    for(const auto& item:tracks) {
        const auto [layerId,effectId,property]=item.first;
        const int index=layerIndexById(layerId);
        if(effectId<0) {
            auto& keys=m_layers[index].tracks[property].keys;
            std::stable_sort(keys.begin(),keys.end(),[](const auto& a,const auto& b){return a.atMs<b.atMs;});
        } else {
            auto& effects=index<0 ? m_masterEffects : m_layers[index].effects;
            auto& keys=std::find_if(effects.begin(),effects.end(),[&](const auto& fx){return fx.id==effectId;})->keys;
            std::stable_sort(keys.begin(),keys.end(),[](const auto& a,const auto& b){return a.atMs<b.atMs;});
        }
    }
    m_selectedKeys=std::move(selection);m_curveGraph.fit=true;
    markDirty();pushUndoSnapshot(uiText("Retime selected keys"));m_changedSinceSnapshot=false;
    return true;
}
void VisualizerEditor::drawKeyTimingDialog() {
    const std::string title=std::string(uiText("Key timing"))+"###viz-key-timing";
    if(m_keyTimingOpen && !ImGui::IsPopupOpen(title.c_str())) ImGui::OpenPopup(title.c_str());
    centerNextModal();
    ImGui::SetNextWindowSize(ImVec2(520,0),ImGuiCond_Appearing);
    if(!ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize)) return;
    if(!m_keyTimingOpen) {ImGui::CloseCurrentPopup();ImGui::EndPopup();return;}
    ImGui::Text("%zu %s",m_selectedKeys.size(),uiText("selected keys"));
    ImGui::DragFloat(uiText("Time offset (ms)"),&m_keyTimingOffset,10,-3600000,3600000,"%.1f");
    ImGui::SliderFloat(uiText("Time scale"),&m_keyTimingScale,.1f,4,"%.2fx");
    ImGui::TextWrapped("%s",uiText("The first selected key is the pivot. Values and curves stay intact. Conflicts cancel the entire operation."));
    if(ImGui::Button(uiText("Apply")) && retimeSelectedKeys(m_keyTimingOffset,m_keyTimingScale)) {
        m_keyTimingOpen=false;ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(ImGui::Button(uiText("Cancel"))) {m_keyTimingOpen=false;ImGui::CloseCurrentPopup();}
    if(!m_status.empty()) ImGui::TextWrapped("%s",m_status.c_str());
    ImGui::EndPopup();
}
}
