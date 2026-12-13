#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace fml {
std::vector<VisualizerEditor::Layer> VisualizerEditor::cloneCompoundTree(const std::vector<Layer>& tree,float delta) {
    auto result=tree;
    std::unordered_map<int,int> ids,rows;
    for(const auto& l:tree) ids[l.id]=m_nextId++;
    for(auto& l:result) {
        l.id=ids[l.id];
        if(ids.count(l.parentGroupId)) l.parentGroupId=ids[l.parentGroupId];
        if(l.track>=0) {
            if(!rows.count(l.track)) rows[l.track]=l.id;
            l.track=rows[l.track];
        }
        for(auto& source:l.spectrumSourceIds) if(ids.count(source)) source=ids[source];
        if(ids.count(l.mask.sourceId))l.mask.sourceId=ids[l.mask.sourceId];
        if(ids.count(l.transition.sourceId))l.transition.sourceId=ids[l.transition.sourceId];
        const auto remapAudio=[&](auto& links){for(auto& p:links)for(auto& source:p.sourceIds)if(ids.count(source))source=ids[source];};
        remapAudio(l.parameterAudio);for(auto& e:l.effects)remapAudio(e.parameterAudio);
        for(auto& fx:l.effects) fx.id=m_nextId++;
        l.startMs+=delta;l.endMs+=delta;shiftLayerContent(l,delta,false);
        l.videoTexture.clear();l.videoFrameReady=false;l.videoFrameSerial=0;l.videoSync={};
        l.textTexture.clear();l.textSignature.clear();l.animateTexture.clear();
        l.spectrumSmoothed.clear();l.spectrumPeakLevel.clear();l.spectrumLastMs=-1;
    }
    return result;
}

bool VisualizerEditor::splitCompoundAt(int index,float atMs) {
    if(index<0 || index>=int(m_layers.size())) return false;
    const auto before=m_layers[index];
    if(!before.compound || !std::isfinite(atMs) || atMs<=before.startMs+1 || atMs>=before.endMs-1) return false;
    if(!canSplitTransition(index,atMs))return false;
    for(const auto& l:m_layers) if((l.id==before.id || descendantOf(l.id,before.id)) && layerEditingLocked(l.id)) {
        m_status=uiText("Unlock the selected layers, descendants and parent groups first.");return false;
    }
    pushUndoSnapshot(uiText("Edit"));
    std::vector<Layer> tree;
    for(const auto& l:m_layers) if(l.id==before.id || descendantOf(l.id,before.id)) tree.push_back(l);
    auto copies=cloneCompoundTree(tree,0);
    const size_t root=std::find_if(tree.begin(),tree.end(),[&](const auto& l){return l.id==before.id;})-tree.begin();
    auto& head=m_layers[index];auto& tail=copies[root];
    if(tail.transition.type && atMs>=transitionEnd(head))tail.transition.type=0;
    for(auto& linked:m_layers)if(linked.transition.type && linked.transition.sourceId==head.id && linked.startMs>=atMs)linked.transition.sourceId=tail.id;
    viz::freezeMotionEnvelope(head.clipMotion,before.startMs,before.endMs);tail.clipMotion=head.clipMotion;
    head.compoundFixedEnvelope=tail.compoundFixedEnvelope=true;
    head.compoundEnvelopeStartMs=tail.compoundEnvelopeStartMs=before.compoundFixedEnvelope ? before.compoundEnvelopeStartMs : before.startMs;
    head.compoundEnvelopeEndMs=tail.compoundEnvelopeEndMs=before.compoundFixedEnvelope ? before.compoundEnvelopeEndMs : before.endMs;
    if(head.track<0) head.track=head.id;
    tail.track=head.track;head.endMs=atMs;tail.startMs=atMs;
    const int tailId=tail.id;
    // Full curves and effect origins are kept: slicing an easing curve or
    // restarting a time-based effect would alter the image at the edit point.
    m_layers.insert(m_layers.begin()+index+1,copies.begin(),copies.end());
    selectLayer(layerIndexById(tailId));markDirty();
    pushUndoSnapshot(uiText("Split compound clip"));m_changedSinceSnapshot=false;
    return true;
}

void VisualizerEditor::copyCompound(int id) {
    m_compoundClipboard.clear();m_compoundClipboardRoot=id;
    for(const auto& l:m_layers) if(l.id==id || descendantOf(l.id,id)) m_compoundClipboard.push_back(l);
    m_hasClipboardLayer=!m_compoundClipboard.empty();m_hasClipboardEffect=false;
    m_status=uiText("Compound copied with all its contents");
}

bool VisualizerEditor::pasteCompoundAt(float atMs) {
    const auto root=std::find_if(m_compoundClipboard.begin(),m_compoundClipboard.end(),[&](const auto& l){return l.id==m_compoundClipboardRoot;});
    if(root==m_compoundClipboard.end() || !std::isfinite(atMs) || atMs<0) return false;
    const int parent=compoundScope();
    if(parent>=0 && (layerEditingLocked(parent) || m_layers[layerIndexById(parent)].audioGroup!=root->audioGroup)) {
        m_status=uiText("Paste needs an unlocked destination of the same audio/video type.");return false;
    }
    int parentDepth=0;
    for(int p=parent;p>=0;) {const int i=layerIndexById(p);if(i<0)return false;++parentDepth;p=m_layers[i].parentGroupId;}
    std::unordered_map<int,const Layer*> source;
    for(const auto& l:m_compoundClipboard) source[l.id]=&l;
    for(const auto& l:m_compoundClipboard) {
        int depth=l.type==LayerType::Group ? 1 : 0;
        for(int p=l.parentGroupId;source.count(p);p=source[p]->parentGroupId) {if(++depth>4)break;}
        if(depth+parentDepth>4) {m_status=uiText("Pasting would exceed four nesting levels.");return false;}
    }
    const float delta=atMs-root->startMs,end=root->endMs+delta;
    if(end>viz::PatternProject::maxTimeMs || (parent>=0 &&
        (atMs<m_layers[layerIndexById(parent)].startMs || end>m_layers[layerIndexById(parent)].endMs))) {
        m_status=uiText("The compound does not fit in the destination window.");return false;
    }
    pushUndoSnapshot(uiText("Edit"));
    auto copies=cloneCompoundTree(m_compoundClipboard,delta);
    auto& copiedRoot=copies[size_t(root-m_compoundClipboard.begin())];
    copiedRoot.parentGroupId=parent;copiedRoot.name+=" "+std::string(uiText("(copy)"));
    const int id=copiedRoot.id;
    m_layers.insert(m_layers.end(),copies.begin(),copies.end());
    m_durationMs=std::max(m_durationMs,double(end));selectLayer(layerIndexById(id));markDirty();
    pushUndoSnapshot(uiText("Paste compound clip"));m_changedSinceSnapshot=false;
    return true;
}

bool VisualizerEditor::slipCompound(int id,float advanceMs) {
    const int at=layerIndexById(id);
    if(at<0 || !m_layers[at].compound || !std::isfinite(advanceMs) || std::abs(advanceMs)<.001f) return false;
    for(const auto& l:m_layers) if(l.id==id || descendantOf(l.id,id)) {
        if(layerEditingLocked(l.id)) {m_status=uiText("Unlock the selected layers, descendants and parent groups first.");return false;}
        if(std::abs(double(l.startMs)-advanceMs)>viz::PatternProject::maxTimeMs ||
           std::abs(double(l.endMs)-advanceMs)>viz::PatternProject::maxTimeMs) return false;
    }
    pushUndoSnapshot(uiText("Edit"));
    auto& root=m_layers[at];
    if(!root.compoundFixedEnvelope) {
        root.compoundFixedEnvelope=true;root.compoundEnvelopeStartMs=root.startMs;root.compoundEnvelopeEndMs=root.endMs;
    }
    shiftLayerContent(root,-advanceMs);
    markDirty();pushUndoSnapshot(uiText("Slip compound contents"));m_changedSinceSnapshot=false;return true;
}

void VisualizerEditor::drawCompoundTiming(Layer& layer) {
    if(!layer.compound) return;
    ImGui::SeparatorText(uiText("Compound timing"));
    ImGui::TextWrapped("%s",uiText("Advance contents without moving the clip window. Positive values show a later moment; negative values show an earlier moment."));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputFloat(uiText("Content advance (s)"),&m_compoundSlipSeconds,.1f,1.f,"%.3f");
    if(ImGui::Button(uiText("Slip compound contents"))) {
        if(slipCompound(layer.id,m_compoundSlipSeconds*1000)) m_compoundSlipSeconds=0;
    }
}
} // namespace fml
