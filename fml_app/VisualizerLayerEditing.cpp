#include "Visualizer.hpp"
#include "UiText.hpp"
#include "UiPopup.hpp"
#include "../fml_core/VisualLayerEditing.hpp"
#include <cstring>
namespace fml {
bool VisualizerEditor::layerEditingLocked(int id) const {
    for(int depth=0;id>=0 && depth<=14;++depth) {
        const int index=layerIndexById(id);if(index<0) return true;
        const auto& layer=m_layers[index];if(layer.locked) return true;
        id=layer.parentGroupId;
    }
    return id>=0;
}
void VisualizerEditor::prepareLayerTree() {
    std::vector<viz::LayerTreeItem> items;items.reserve(m_layers.size());
    for(const auto& l:m_layers) if(compoundScopeContains(l.id))
        items.push_back({l.id,compoundViewParent(l),l.type==LayerType::Group && !l.compound,l.groupCollapsed,l.locked,l.name});
    m_layerTreeVisible=viz::visibleLayerTree(items,m_layerSearch);
}
void VisualizerEditor::selectLayerRow(int id,bool extend,bool toggle) {
    const int index=layerIndexById(id);if(index<0) return;
    if(extend) {
        const auto first=std::find(m_layerTreeVisible.begin(),m_layerTreeVisible.end(),m_layerSelectionAnchor);
        const auto last=std::find(m_layerTreeVisible.begin(),m_layerTreeVisible.end(),id);
        if(first!=m_layerTreeVisible.end() && last!=m_layerTreeVisible.end()) {
            if(!toggle) m_multiLayers.clear();
            for(auto it=std::min(first,last);it!=std::max(first,last)+1;++it)
                if(std::find(m_multiLayers.begin(),m_multiLayers.end(),*it)==m_multiLayers.end()) m_multiLayers.push_back(*it);
            m_selected=index;m_selectedEffectId=-1;m_selectedChannel=-1;m_selectedMarker=-1;
            m_multiEffects.clear();m_selectedKeys.clear();return;
        }
    }
    if(toggle) {
        if(m_multiLayers.empty() && m_selected>=0) m_multiLayers.push_back(m_layers[m_selected].id);
        toggleMultiLayer(id);
        m_selected=isLayerIdMultiSelected(id) ? index : m_multiLayers.empty() ? -1 : layerIndexById(m_multiLayers.back());
        m_selectedEffectId=-1;m_selectedChannel=-1;m_selectedMarker=-1;
        m_multiEffects.clear();m_selectedKeys.clear();
    } else selectLayer(index);
    m_layerSelectionAnchor=id;
}
bool VisualizerEditor::renameLayer(int id,const std::string& requested) {
    const int index=layerIndexById(id);
    if(index<0 || layerEditingLocked(id)) {m_renameError=uiText("Unlock the layer or its parent group before renaming.");return false;}
    const auto name=viz::validLayerName(requested);
    if(!name) {m_renameError=uiText("Use a non-empty name of at most 240 UTF-8 bytes, without control characters.");return false;}
    if(m_layers[index].name==*name) return true;
    pushUndoSnapshot(uiText("Edit"));
    m_layers[index].name=*name;markDirty();
    pushUndoSnapshot(uiText("Rename layer or group"));m_changedSinceSnapshot=false;
    return true;
}
void VisualizerEditor::requestLayerRename(int id) {
    const int index=layerIndexById(id);if(index<0) return;
    if(layerEditingLocked(id)) {m_status=uiText("Unlock the layer or its parent group before renaming.");return;}
    m_renameLayerId=id;m_renameFocus=true;m_renameError.clear();m_renameBuffer.fill(0);
    const auto& name=m_layers[index].name;
    std::memcpy(m_renameBuffer.data(),name.data(),std::min(name.size(),m_renameBuffer.size()-1));
}
void VisualizerEditor::drawLayerRenameDialog() {
    const std::string title=std::string(uiText("Rename layer or group"))+"###viz-rename-layer";
    if(m_renameLayerId>=0 && !ImGui::IsPopupOpen(title.c_str())) ImGui::OpenPopup(title.c_str());
    centerNextModal();ImGui::SetNextWindowSize(ImVec2(480,0),ImGuiCond_Appearing);
    if(!ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize)) return;
    if(m_renameLayerId<0 || layerIndexById(m_renameLayerId)<0) {m_renameLayerId=-1;ImGui::CloseCurrentPopup();ImGui::EndPopup();return;}
    if(m_renameFocus) {ImGui::SetKeyboardFocusHere();m_renameFocus=false;}
    ImGui::SetNextItemWidth(-1);
    const bool enter=ImGui::InputText("##new-layer-name",m_renameBuffer.data(),m_renameBuffer.size(),ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll);
    ImGui::TextWrapped("%s",uiText("Only the name changes. Contents, effects and keyframes stay intact."));
    const bool save=ImGui::Button(uiText("Apply"));
    ImGui::SameLine();
    const bool cancel=ImGui::Button(uiText("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if(cancel || ((enter || save) && renameLayer(m_renameLayerId,m_renameBuffer.data()))) {
        m_renameLayerId=-1;ImGui::CloseCurrentPopup();
    }
    if(!m_renameError.empty()) ImGui::TextWrapped("%s",m_renameError.c_str());
    ImGui::EndPopup();
}
bool VisualizerEditor::reorderLayerRow(int sourceId,int targetId) {
    if(layerEditingLocked(sourceId) || layerEditingLocked(targetId)) return false;
    std::vector<viz::LayerTreeItem> items;items.reserve(m_layers.size());
    for(const auto& l:m_layers) items.push_back({l.id,l.parentGroupId,l.type==LayerType::Group,l.groupCollapsed,l.locked,l.name});
    const auto order=viz::reorderLayerSiblings(items,sourceId,targetId);
    if(!order) {m_status=uiText("Reorder unlocked siblings within the same group.");return false;}
    pushUndoSnapshot(uiText("Edit"));
    std::vector<Layer> moved;moved.reserve(m_layers.size());
    for(int old:*order) moved.push_back(std::move(m_layers[old]));
    m_layers=std::move(moved);m_selected=layerIndexById(sourceId);
    markDirty();pushUndoSnapshot(uiText("Reorder layers"));m_changedSinceSnapshot=false;
    return true;
}
} // namespace fml
