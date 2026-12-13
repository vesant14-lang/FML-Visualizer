#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../fml_core/VisualAudioGroupBake.hpp"
#include "../fml_core/VisualGroupTranslationBake.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include "VisualizerCompoundCache.inl"
namespace fml {
bool VisualizerEditor::descendantOf(int id,int ancestor) const {
    for(int depth=0;depth<16;++depth) {
        const int i=layerIndexById(id);if(i<0) return false;
        id=m_layers[i].parentGroupId;
        if(id==ancestor) return true;if(id<0) break;
    }
    return false;
}
void VisualizerEditor::groupSelection() {
    auto ids=m_multiLayers;
    if(ids.empty() && m_selected>=0) ids.push_back(m_layers[m_selected].id);
    if(ids.empty()) return;
    const int first=layerIndexById(ids.front());if(first<0) return;
    applyGroupMove(ids,m_layers[first].parentGroupId,true,"");
}
void VisualizerEditor::ungroupSelected() {
    if(m_selected<0 || m_layers[m_selected].type!=LayerType::Group) return;
    if(m_layers[m_selected].compound) {m_status=uiText("Convert the compound to an ordinary group before ungrouping. Its trims and effects are preserved.");return;}
    const Layer group=m_layers[m_selected];
    const bool bakeTranslation=!group.audioGroup && (group.x!=m_canvasWidth*.5f || group.y!=m_canvasHeight*.5f);
    if(std::any_of(m_layers.begin(),m_layers.end(),[&](const auto& l){return l.transition.type && l.transition.sourceId==group.id;})) {
        m_status=uiText("This group is a transition source. Keep it grouped or unlink the transition first.");return;
    }
    if(std::any_of(m_layers.begin(),m_layers.end(),[&](const auto& l){return descendantOf(l.id,group.id) && l.locked;})) {
        m_status=uiText("Unlock the selected layers, descendants and parent groups first.");return;
    }
    // A source-layer reference or an audio binding must never disappear as a
    // side effect of flattening, even when the base transform is neutral.
    if(!group.parameterAudio.empty() || std::any_of(m_layers.begin(),m_layers.end(),[&](const auto& l){return (l.mask.mode==1 || l.mask.mode==2) && l.mask.sourceId==group.id;})) {
        m_status=uiText("This group has audio modulation or is a mask source. Keep it grouped to preserve the result.");return;
    }
    if(layerEditingLocked(group.id) || (group.audioGroup && (group.audioFadeInMs>0 || group.audioFadeOutMs>0 || std::abs(group.audioPan)>.001f)) || !group.keys.empty() || !group.effects.empty() || !group.patternLinks.empty() ||
       std::any_of(group.tracks.begin(),group.tracks.end(),[](const auto& t){return !t.keys.empty();}) ||
       (group.audioGroup && (std::abs(group.x-m_canvasWidth*.5f)>.001f || std::abs(group.y-m_canvasHeight*.5f)>.001f)) ||
       std::abs(group.scaleX-1)>.001f || std::abs(group.scaleY-1)>.001f || std::abs(group.rotation)>.001f ||
       std::abs(group.opacity-1)>.001f || group.startMs>0 || group.endMs<float(m_durationMs) ||
       !group.visible || group.blend!=BlendMode::Normal || group.fadeInMs>0 || group.fadeOutMs>0 || group.compoundFixedEnvelope || group.mask.mode || group.maskOnly || group.clipMotion.active() || group.transition.type) {
        m_status=uiText("Reset group transforms, keys and effects before ungrouping");return;
    }
    // Children belong at the current group position, not at their old storage
    // positions (which can differ after reordering the group).
    std::vector<Layer> children;
    for(const auto& layer:m_layers) if(layer.parentGroupId==group.id) {children.push_back(layer);children.back().parentGroupId=group.parentGroupId;}
    // Even an identity group isolates blends from the surrounding backdrop.
    // Removing it must not make a child's Screen/Multiply see other siblings.
    if(group.channel<0 || group.channel>=int(m_channels.size()) || !m_channels[group.channel].enabled ||
       (!group.audioGroup && std::any_of(children.begin(),children.end(),[](const auto& l){return l.blend!=BlendMode::Normal;}))) {
        m_status=uiText("Keep this group: its channel or child blend modes need the isolated composition.");return;
    }
    if(bakeTranslation && (!m_orderedEffects ||
       std::any_of(m_masterEffects.begin(),m_masterEffects.end(),[](const auto& e){return e.enabled && e.type==EffectType::Camera3D;}) ||
       !viz::bakeStaticGroupTranslation(group,children,m_canvasWidth,m_canvasHeight))) {
        m_status=uiText("Translation baking needs static images inside the canvas, whole-pixel movement, no 3D camera, child effects, masks or animation. Keep complex groups intact.");return;
    }
    const bool bakeAudio=group.audioGroup && (group.audioMuted || group.volume!=1.f);
    if(bakeAudio && !viz::bakeStaticAudioGroup(group,children,int(LayerProperty::Volume))) {
        m_status=uiText("Audio baking requires direct audio clips with static gain and no clipping. Animated gains, nested buses and modulation remain grouped.");return;
    }
    pushUndoSnapshot(uiText("Edit"));
    std::vector<Layer> flattened;flattened.reserve(m_layers.size()-1);
    for(auto& layer:m_layers) {
        if(layer.id==group.id) for(auto& child:children) flattened.push_back(std::move(child));
        else if(layer.parentGroupId!=group.id) flattened.push_back(std::move(layer));
    }
    m_layers=std::move(flattened);m_selected=-1;m_multiLayers.clear();markDirty();
    pushUndoSnapshot(uiText("Ungroup"));m_changedSinceSnapshot=false;
    if(bakeAudio)m_status=uiText("Group gain and mute baked into audio clips. Undo restores the original group.");
    else if(bakeTranslation)m_status=uiText("Group translation baked into its images. Undo restores the group. Reduced preview quality may change edge filtering.");
}
void VisualizerEditor::removeGroup(int id) {
    std::unordered_set<int> removed{id};
    for(const auto& layer:m_layers) if(descendantOf(layer.id,id)) removed.insert(layer.id);
    for(const auto& layer:m_layers) if(removed.count(layer.id) && layer.locked) {m_status=uiText("Unlock group contents before deleting");return;}
    m_layers.erase(std::remove_if(m_layers.begin(),m_layers.end(),[&](const auto& layer){return removed.count(layer.id)!=0;}),m_layers.end());
    m_selected=-1;m_multiLayers.clear();markDirty();
}
void VisualizerEditor::duplicateGroup(int id) {
    std::vector<Layer> tree;
    for(const auto& l:m_layers) if(l.id==id || descendantOf(l.id,id)) tree.push_back(l);
    const auto root=std::find_if(tree.begin(),tree.end(),[&](const auto& l){return l.id==id;});
    if(root==tree.end()) return;
    auto copies=cloneCompoundTree(tree,0);
    auto& copiedRoot=copies[size_t(root-tree.begin())];
    copiedRoot.name+=" "+std::string(uiText("(copy)"));const int newId=copiedRoot.id;
    m_layers.insert(m_layers.end(),copies.begin(),copies.end());
    selectLayer(layerIndexById(newId));markDirty();
}
void VisualizerEditor::shiftGroupChildren(int id,float delta) {
    for(auto& child:m_layers) if(child.parentGroupId==id) {
        child.startMs+=delta;child.endMs+=delta;shiftLayerContent(child,delta);
    }
}
void VisualizerEditor::composeGroup(VisualizerHost& host,ImDrawList* draw,int index,const ImVec2& origin,float fit,float atMs,
        std::vector<CanvasHit>* hits,CanvasSelection* selection,int outputWidth,int outputHeight) {
    if(drawBakedCompound(host,draw,m_layers[index].id,origin,fit,atMs)){groupCanvasGeometry(index,origin,fit,atMs,hits,selection);return;}
    const auto& layer=m_layers[index];const auto evaluated=evaluateCanvasLayer(layer,atMs);
    m_layerPostContexts.emplace_back();auto& isolated=m_layerPostContexts.back();
    configurePostContext(host,isolated,origin,fit,outputWidth,outputHeight);isolated.blendMode=int(layer.blend);
    draw->AddCallback(beginLayerPostCallback,&isolated);draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
    beginCompoundCache(draw,isolated,m_orderedEffects && !m_phasePreviewRendering && !m_curvePreviewRendering);
    const int parent=m_renderParent;m_renderParent=layer.id;
    std::vector<CanvasHit> childHits;CanvasSelection childSelection;
    composeLayers(host,draw,origin,fit,atMs,hits ? &childHits : nullptr,selection ? &childSelection : nullptr,outputWidth,outputHeight);m_renderParent=parent;
    finishCompoundCache(draw,isolated);
    fx::CreativePass transform;transform.type=fx::CreativeType::Affine;transform.mix=1;
    transform.params={{evaluated.x-m_canvasWidth*.5f,evaluated.y-m_canvasHeight*.5f,evaluated.scaleX,
        evaluated.rotation*.01745329252f,.5f,.5f}};
    transform.detail[0]=evaluated.scaleY;transform.detail[1]=1;transform.color[0]=evaluated.opacity;
    m_layerPostContexts.emplace_back();auto& ctx=m_layerPostContexts.back();
    ctx.state.active=true;ctx.state.creative.push_back(transform);
    configurePostContext(host,ctx,origin,fit,outputWidth,outputHeight);
    draw->AddCallback(postProcessDrawCallback,&ctx);draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
    const auto matrix=viz::Affine2D::around(origin.x+m_canvasWidth*fit*.5f,origin.y+m_canvasHeight*fit*.5f,
        (evaluated.x-m_canvasWidth*.5f)*fit,(evaluated.y-m_canvasHeight*.5f)*fit,evaluated.scaleX,evaluated.scaleY,evaluated.rotation*.01745329252f);
    transformGroupGeometry(matrix,hits ? &childHits : nullptr,selection ? &childSelection : nullptr);
    if(hits) hits->insert(hits->end(),childHits.begin(),childHits.end());
    if(selection && childSelection.valid) *selection=childSelection;
    groupCanvasGeometry(index,origin,fit,atMs,hits,selection);
    appendOrderedEffects(host,draw,origin,fit,atMs,layer.effects,layer.id,{evaluated.x,evaluated.y},outputWidth,outputHeight,hits,selection);
    appendClipMotion(host,draw,layer,origin,fit,atMs,outputWidth,outputHeight,hits,selection);
    draw->AddCallback(endLayerPostCallback,&isolated);draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
}
void VisualizerEditor::drawSceneTree(VisualizerHost& host,int parent,int depth) {
    if(depth>14) return;
    if(depth==0) {
        parent=compoundScope();
        drawCompoundNavigation();
        ImGui::SetNextItemWidth(-1);ImGui::InputTextWithHint("##layer-search",uiText("Find a layer..."),m_layerSearch,sizeof(m_layerSearch));
        if(ImGui::Button(uiText("Group selection"))) requestGroupDialog(true);
        ImGui::SameLine();if(ImGui::Button(uiText("Ungroup"))) ungroupSelected();
        if(ImGui::Button(uiText("Create compound clip..."))) requestCompoundDialog();
        ImGui::TextDisabled("%s: %d",uiText("Layers"),int(m_layers.size()));ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText("Ctrl: toggle selection / Shift: range / F2: rename"));
        prepareLayerTree();
    }
    // Snapshot IDs: context actions can erase/reorder the underlying vector.
    std::vector<int> ids;
    for(auto it=m_layers.rbegin();it!=m_layers.rend();++it) if(it->parentGroupId==parent) ids.push_back(it->id);
    for(int id:ids) {
        int index=layerIndexById(id);if(index<0) continue;
        const bool group=m_layers[index].type==LayerType::Group && !m_layers[index].compound;
        if(std::find(m_layerTreeVisible.begin(),m_layerTreeVisible.end(),id)==m_layerTreeVisible.end()) continue;
        ImGui::PushID(id);
        auto flags=ImGuiTreeNodeFlags_OpenOnArrow|ImGuiTreeNodeFlags_SpanAvailWidth;
        if(index==m_selected || std::find(m_multiLayers.begin(),m_multiLayers.end(),id)!=m_multiLayers.end()) flags|=ImGuiTreeNodeFlags_Selected;
        if(!group && m_layers[index].effects.empty()) flags|=ImGuiTreeNodeFlags_Leaf;
        ImGui::BeginDisabled(layerEditingLocked(m_layers[index].parentGroupId));
        if(ImGui::Checkbox("##visible",&m_layers[index].visible)) markDirty();ImGui::SameLine();
        if(ImGui::SmallButton(m_layers[index].locked ? "L" : "-")) {m_layers[index].locked=!m_layers[index].locked;markDirty();}
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText(m_layers[index].locked ? "Locked" : "Unlocked"));
        ImGui::EndDisabled();
        ImGui::SameLine();
        const std::string label=(m_layers[index].compound ? "[C] " : "")+m_layers[index].name;
        if(group) ImGui::SetNextItemOpen(m_layerSearch[0] || !m_layers[index].groupCollapsed,ImGuiCond_Always);
        const bool open=ImGui::TreeNodeEx("##scene-node",flags,"%s",label.c_str());
        if(ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();ImGui::TextUnformatted(label.c_str());
            if(group) ImGui::TextDisabled("%s",uiText(m_layers[index].audioGroup ? "Audio group" : "Video group"));
            if(m_layers[index].compound) ImGui::TextWrapped("%s",uiText("Compound clip: double-click to edit its contents; F2 to rename."));
            ImGui::TextWrapped("%s",uiText("Alt+click on the canvas selects inside a group. Select a child here to edit it directly."));
            ImGui::EndTooltip();
        }
        if(group && ImGui::IsItemToggledOpen()) {m_layers[index].groupCollapsed=!open;markDirty();}
        if(ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
            selectLayerRow(id,ImGui::GetIO().KeyShift,ImGui::GetIO().KeyCtrl);
            if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if(m_layers[index].compound) openCompound(id);else requestLayerRename(id);
            }
        }
        if(ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("FML_VIS_LAYER_ROW",&id,sizeof(id));
            ImGui::TextUnformatted(m_layers[index].name.c_str());ImGui::EndDragDropSource();
        }
        if(ImGui::BeginDragDropTarget()) {
            if(const auto* payload=ImGui::AcceptDragDropPayload("FML_VIS_LAYER_ROW")) {
                if(payload->IsDelivery() && payload->Data && payload->DataSize==sizeof(int)) {
                    reorderLayerRow(*static_cast<const int*>(payload->Data),id);
                    index=layerIndexById(id);
                }
            }
            if(const auto* payload=ImGui::AcceptDragDropPayload("FML_VIS_EFFECT")) {
                if(payload->IsDelivery() && payload->Data && payload->DataSize==sizeof(int) && !layerEditingLocked(id) && !m_layers[index].audioGroup && m_layers[index].type!=LayerType::Audio) {
                    const auto type=static_cast<EffectType>(std::clamp(*static_cast<const int*>(payload->Data),0,fxLastType()));
                    const float start=std::clamp(insertAtMs(),m_layers[index].startMs,std::max(m_layers[index].startMs,m_layers[index].endMs-1));
                    if(effectMasterOnly(type)) addEffectTo(m_masterEffects,type,start,std::min(float(m_durationMs),start+10000));
                    else addEffectTo(m_layers[index].effects,type,start,std::min(m_layers[index].endMs,start+10000));
                }
            }
            ImGui::EndDragDropTarget();
        }
        if(ImGui::BeginPopupContextItem("##layer-actions")) {drawLayerContextMenu(index);ImGui::EndPopup();}
        index=layerIndexById(id);
        if(open) {
            if(index>=0) for(auto& effect:m_layers[index].effects) {
                ImGui::BeginDisabled(layerEditingLocked(id));
                ImGui::PushID(effect.id);if(ImGui::Checkbox("##enabled",&effect.enabled)) markDirty();ImGui::SameLine();
                if(ImGui::Selectable(effect.name.c_str(),m_selected==index && m_selectedEffectId==effect.id)) {selectLayer(index);m_selectedEffectId=effect.id;}
                ImGui::PopID();
                ImGui::EndDisabled();
            }
            if(group && index>=0) drawSceneTree(host,id,depth+1);
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
}
}
