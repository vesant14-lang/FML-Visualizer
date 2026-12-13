#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace fml {
namespace { constexpr float kMinimumClipMs=1.f; }
const char* VisualizerEditor::compoundSelectionError(const std::vector<int>& selected,int destination) const {
    if(selected.empty()) return "Select layers to create a compound clip.";
    std::unordered_set<int> roots;
    for(int id:selected) {
        const int i=layerIndexById(id);
        if(i<0) return "The selection or destination no longer exists.";
        if(std::any_of(selected.begin(),selected.end(),[&](int other){return other!=id && descendantOf(id,other);})) continue;
        if(m_layers[i].parentGroupId!=destination) return "A compound needs layers with the same parent. Move them into one group first.";
        roots.insert(id);
    }
    bool started=false,gap=false;
    for(const auto& l:m_layers) if(l.parentGroupId==destination) {
        if(roots.count(l.id)) {
            if(gap) return "Select adjacent layers in the stack so other layers keep their compositing order.";
            started=true;
        } else if(started) gap=true;
    }
    return nullptr;
}
void VisualizerEditor::requestCompoundDialog() {
    requestGroupDialog(true);
    if(m_groupDialogOpen) m_groupAsCompound=true;
}
int VisualizerEditor::compoundScope() const {
    const int i=layerIndexById(m_compoundScope);
    return i>=0 && m_layers[i].compound ? m_compoundScope : -1;
}
bool VisualizerEditor::compoundScopeContains(int id) const {
    const int scope=compoundScope();
    if(id==scope) return false;
    int i=layerIndexById(id);
    if(i<0) return false;
    int parent=m_layers[i].parentGroupId;
    for(int depth=0;depth<16;++depth) {
        if(parent==scope) return true;
        if(parent<0) return false;
        i=layerIndexById(parent);
        if(i<0 || m_layers[i].compound) return false;
        parent=m_layers[i].parentGroupId;
    }
    return false;
}
int VisualizerEditor::compoundViewParent(const Layer& l) const {
    return l.parentGroupId==compoundScope() ? -1 : l.parentGroupId;
}
void VisualizerEditor::openCompound(int id) {
    const int i=layerIndexById(id);if(i<0 || !m_layers[i].compound) return;
    m_compoundScope=id;selectLayer(-1);m_layerDrag=TimeEdit::None;m_rowDragLayer=-1;
    m_layerSearch[0]=0;m_selectedKeys.clear();m_effectCurveDialogOpen=false;
    m_timelineFocusMs=std::max(0.f,m_layers[i].startMs);
    for(int j=int(m_layers.size())-1;j>=0;--j) if(m_layers[j].parentGroupId==id) {selectLayer(j);break;}
    prepareLayerTree();
}
void VisualizerEditor::leaveCompound(bool root) {
    const int old=compoundScope();int parent=-1;
    const int i=layerIndexById(old);
    if(!root && i>=0) {
        int p=m_layers[i].parentGroupId;
        for(int depth=0;p>=0 && depth<16;++depth) {
            const int at=layerIndexById(p);if(at<0) break;
            if(m_layers[at].compound){parent=p;break;}p=m_layers[at].parentGroupId;
        }
    }
    m_compoundScope=parent;m_layerSearch[0]=0;selectLayer(i);
    if(root && i>=0) for(int p=m_layers[i].parentGroupId,depth=0;p>=0 && depth<16;++depth) {
        const int at=layerIndexById(p);if(at<0) break;if(m_layers[at].compound) selectLayer(at);p=m_layers[at].parentGroupId;
    }
    // Reveal ordinary enclosing groups so the clip we left is visible.
    if(i>=0) for(int p=m_layers[i].parentGroupId,depth=0;p>=0 && p!=parent && depth<16;++depth) {
        const int at=layerIndexById(p);if(at<0) break;m_layers[at].groupCollapsed=false;p=m_layers[at].parentGroupId;
    }
    m_layerDrag=TimeEdit::None;m_rowDragLayer=-1;prepareLayerTree();
}
void VisualizerEditor::drawCompoundNavigation() {
    const int scope=compoundScope();
    if(scope<0) {m_compoundScope=-1;return;}
    const bool compact=ImGui::GetContentRegionAvail().x<600;
    ImGui::PushID("compound-navigation");
    if(ImGui::SmallButton(uiText("Main timeline"))) leaveCompound(true);
    ImGui::SameLine();if(ImGui::SmallButton(uiText("Back to parent"))) leaveCompound();
    const int i=layerIndexById(scope);
    if(i>=0) {
        if(!compact) ImGui::SameLine();
        ImGui::TextColored({.76f,.62f,1,1}," / %s",m_layers[i].name.c_str());
        ImGui::TextDisabled("%s: %.3f s",uiText("Position inside compound"),(m_playheadMs-m_layers[i].startMs)*.001f);
        if(!compact) ImGui::SameLine();
        if(ImGui::SmallButton(uiText("Select compound container"))) selectLayer(i);
        ImGui::SameLine();ImGui::TextDisabled("(?)");
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText("Editing compound contents in place. Times and monitor remain relative to the whole document."));
    }
    ImGui::PopID();ImGui::Separator();
}
bool VisualizerEditor::adoptCompoundLayer(Layer& layer) {
    const int scope=compoundScope();if(scope<0) return true;
    const auto& parent=m_layers[layerIndexById(scope)];
    if(layerEditingLocked(scope)) {m_status=uiText("Unlock the compound before adding contents.");return false;}
    if((layer.type==LayerType::Audio || layer.audioGroup)!=parent.audioGroup) {
        m_status=uiText("Audio and video need separate compounds. Return to the main timeline to add this layer.");return false;
    }
    layer.parentGroupId=scope;
    const float start=std::clamp(layer.startMs,parent.startMs,std::max(parent.startMs,parent.endMs-kMinimumClipMs));
    // Move the initial range, then limit it to the current container window.
    const float delta=start-layer.startMs;layer.startMs=start;
    layer.endMs=std::max(start+kMinimumClipMs,std::min(layer.endMs+delta,parent.endMs));
    shiftLayerContent(layer,delta,false);
    return true;
}
void VisualizerEditor::convertCompound(int id,bool compound) {
    const int i=layerIndexById(id);if(i<0 || m_layers[i].type!=LayerType::Group || layerEditingLocked(id)) return;
    pushUndoSnapshot(uiText("Edit"));
    m_layers[i].compound=compound;m_layers[i].groupCollapsed=compound;
    if(!compound && m_compoundScope==id) m_compoundScope=-1;
    markDirty();pushUndoSnapshot(uiText(compound ? "Convert to compound clip" : "Convert to ordinary group"));m_changedSinceSnapshot=false;
}
bool VisualizerEditor::fitCompoundContents(int id) {
    const int i=layerIndexById(id);if(i<0 || !m_layers[i].compound || layerEditingLocked(id)) return false;
    float begin=INFINITY,end=-INFINITY;
    for(const auto& child:m_layers) if(child.parentGroupId==id) {begin=std::min(begin,child.startMs);end=std::max(end,child.endMs);}
    if(!std::isfinite(begin) || !std::isfinite(end) || end<=begin) return false;
    pushUndoSnapshot(uiText("Edit"));
    m_layers[i].startMs=std::max(0.f,begin);m_layers[i].endMs=std::max(m_layers[i].startMs+kMinimumClipMs,end);
    m_durationMs=std::max(m_durationMs,double(m_layers[i].endMs));
    markDirty();pushUndoSnapshot(uiText("Fit compound to contents"));m_changedSinceSnapshot=false;return true;
}
bool VisualizerEditor::drawCompoundActions(int id) {
    const int i=layerIndexById(id);if(i<0) return false;
    if(ImGui::MenuItem(uiText("Create compound clip..."))) requestCompoundDialog();
    if(m_layers[i].type!=LayerType::Group) return false;
    if(m_layers[i].compound) {
        drawBakeControls(id);
        ImGui::TextDisabled("%s",uiText(m_layers[i].audioGroup ? "Audio compound" : "Video compound"));
        if(ImGui::MenuItem(uiText("Edit compound contents"))) {openCompound(id);return true;}
        if(ImGui::MenuItem(uiText("Fit compound to contents"))) {fitCompoundContents(id);return true;}
        if(ImGui::MenuItem(uiText("Convert to ordinary group"))) {convertCompound(id,false);return true;}
    } else if(ImGui::MenuItem(uiText("Convert to compound clip"))) {convertCompound(id,true);return true;}
    return false;
}
} // namespace fml
