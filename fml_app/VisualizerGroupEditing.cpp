#include "Visualizer.hpp"
#include "UiText.hpp"
#include "UiPopup.hpp"
#include "../fml_core/VisualLayerEditing.hpp"
#include <algorithm>
#include <cmath>
namespace fml {
void VisualizerEditor::requestGroupDialog(bool create) {
    m_groupAsCompound=false;
    m_groupPending=m_multiLayers;
    if(m_groupPending.empty() && m_selected>=0) m_groupPending.push_back(m_layers[m_selected].id);
    if(m_groupPending.empty()) return;
    const int first=layerIndexById(m_groupPending.front());if(first<0) return;
    m_groupDestination=m_layers[first].parentGroupId;
    for(int id:m_groupPending) {
        const int i=layerIndexById(id);
        if(i<0 || m_layers[i].parentGroupId!=m_groupDestination) {m_groupDestination=-1;break;}
    }
    m_groupCreate=create;m_groupDialogOpen=true;m_groupNameFocus=true;
    m_groupName.fill(0);m_groupError.clear();
}
bool VisualizerEditor::applyGroupMove(const std::vector<int>& selected,int destination,bool create,const std::string& requested,bool compound) {
    if(compound) if(const auto* error=compoundSelectionError(selected,destination)) {
        m_groupError=m_status=uiText(error);return false;
    }
    std::vector<viz::LayerTreeItem> nodes;
    for(const auto& l:m_layers) nodes.push_back({l.id,l.parentGroupId,l.type==LayerType::Group,l.groupCollapsed,l.locked,l.name,l.type==LayerType::Audio || l.audioGroup});
    const auto problem=viz::validateGroupMove(nodes,selected,destination,create);
    const char* error=nullptr;
    switch(problem) {
        case viz::GroupMoveProblem::Missing:error="The selection or destination no longer exists.";break;
        case viz::GroupMoveProblem::Locked:error="Unlock the selected layers, descendants and parent groups first.";break;
        case viz::GroupMoveProblem::MixedDomain:error="Audio and video layers need separate groups.";break;
        case viz::GroupMoveProblem::Cycle:error="A group cannot contain itself or one of its ancestors.";break;
        case viz::GroupMoveProblem::Depth:error="Maximum nesting: four group levels.";break;
        default:break;
    }
    if(error) {m_groupError=m_status=uiText(error);return false;}
    auto name=viz::validLayerName(requested);
    if(create && !name && requested.find_first_not_of(" \t\r\n")!=std::string::npos) {
        m_groupError=uiText("Use a non-empty name of at most 240 UTF-8 bytes, without control characters.");return false;
    }
    std::vector<int> roots;
    for(int id:selected) if(std::none_of(selected.begin(),selected.end(),[&](int other){return other!=id && descendantOf(id,other);}) &&
        std::find(roots.begin(),roots.end(),id)==roots.end()) roots.push_back(id);
    if(!create && std::all_of(roots.begin(),roots.end(),[&](int id){return m_layers[layerIndexById(id)].parentGroupId==destination;})) return true;
    pushUndoSnapshot(uiText("Edit"));
    int target=destination;
    if(create) {
        Layer group;group.id=m_nextId++;target=group.id;group.type=LayerType::Group;group.parentGroupId=destination;
        group.compound=compound;
        const auto& first=m_layers[layerIndexById(roots.front())];group.audioGroup=first.type==LayerType::Audio || first.audioGroup;
        group.name=name ? *name : std::string(uiText(group.audioGroup ? "Audio group" : "Video group"))+" "+std::to_string(group.id);
        group.x=m_canvasWidth*.5f;group.y=m_canvasHeight*.5f;group.naturalWidth=float(m_canvasWidth);group.naturalHeight=float(m_canvasHeight);
        group.startMs=0;group.endMs=float(m_durationMs);group.autoFit=false;
        if(compound) {
            group.name=name ? *name : std::string(uiText(group.audioGroup ? "Audio compound" : "Video compound"))+" "+std::to_string(group.id);
            group.startMs=m_layers[layerIndexById(roots.front())].startMs;
            group.endMs=m_layers[layerIndexById(roots.front())].endMs;
            for(int id:roots) {const auto& child=m_layers[layerIndexById(id)];group.startMs=std::min(group.startMs,child.startMs);group.endMs=std::max(group.endMs,child.endMs);}
            group.groupCollapsed=true;group.clipColorSet=true;group.clipColor={{.52f,.36f,.78f,1}};
        }
        int insertion=0;for(int id:roots) insertion=std::max(insertion,layerIndexById(id)+1);
        m_layers.insert(m_layers.begin()+insertion,std::move(group));
    }
    for(int id:roots) m_layers[layerIndexById(id)].parentGroupId=target;
    if(target>=0 && !m_layers[layerIndexById(target)].compound) m_layers[layerIndexById(target)].groupCollapsed=false;
    if(create) selectLayer(layerIndexById(target));
    else {m_multiLayers=roots;m_selected=layerIndexById(roots.front());}
    m_orderedEffects=true;markDirty();pushUndoSnapshot(uiText(compound ? "Create compound clip" : create ? "Create group" : "Move to group"));m_changedSinceSnapshot=false;
    return true;
}
void VisualizerEditor::drawGroupDialog() {
    const std::string title=std::string(uiText(m_groupAsCompound ? "Create compound clip" : m_groupCreate ? "Create group" : "Move to group"))+"###viz-group-edit";
    if(m_groupDialogOpen && !ImGui::IsPopupOpen(title.c_str())) ImGui::OpenPopup(title.c_str());
    centerNextModal();ImGui::SetNextWindowSize(ImVec2(520,0),ImGuiCond_Appearing);
    if(!ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::Text("%s: %d",uiText("Selected layers"),int(m_groupPending.size()));
    if(m_groupCreate) {
        if(m_groupNameFocus) {ImGui::SetKeyboardFocusHere();m_groupNameFocus=false;}
        ImGui::InputTextWithHint(uiText("Name"),uiText("Leave empty for an automatic name"),m_groupName.data(),m_groupName.size());
    }
    const int dest=layerIndexById(m_groupDestination);
    ImGui::BeginDisabled(m_groupAsCompound);
    if(ImGui::BeginCombo(uiText("Parent group"),dest>=0 ? m_layers[dest].name.c_str() : uiText("Root (no parent)"))) {
        if(ImGui::Selectable(uiText("Root (no parent)"),m_groupDestination<0)) m_groupDestination=-1;
        for(const auto& l:m_layers) if(l.type==LayerType::Group) {
            ImGui::PushID(l.id);
            if(ImGui::Selectable(l.name.c_str(),l.id==m_groupDestination)) m_groupDestination=l.id;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if(m_groupAsCompound) ImGui::TextWrapped("%s",uiText("One editable clip, without rendering a new video. Select adjacent siblings; blending is evaluated inside the compound."));
    ImGui::TextWrapped("%s",uiText("Moving changes inherited effects, transforms and compositing order. Local keyframes stay intact. Undo restores the entire operation."));
    ImGui::TextWrapped("%s",uiText("Audio and video stay separate. Maximum nesting: four group levels."));
    if(ImGui::Button(uiText("Apply")) && applyGroupMove(m_groupPending,m_groupDestination,m_groupCreate,m_groupName.data(),m_groupAsCompound)) {
        m_groupDialogOpen=false;ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(ImGui::Button(uiText("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {m_groupDialogOpen=false;ImGui::CloseCurrentPopup();}
    if(!m_groupError.empty()) ImGui::TextWrapped("%s",m_groupError.c_str());
    ImGui::EndPopup();
}
void VisualizerEditor::drawMultiLayerContextMenu() {
    ImGui::Text("%s: %d",uiText("Selected layers"),int(m_multiLayers.size()));ImGui::Separator();
    if(ImGui::MenuItem(uiText("Create group..."))) requestGroupDialog(true);
    if(ImGui::MenuItem(uiText("Create compound clip..."))) requestCompoundDialog();
    if(ImGui::MenuItem(uiText("Move to group..."))) requestGroupDialog(false);
    const bool locked=std::any_of(m_multiLayers.begin(),m_multiLayers.end(),[&](int id){return layerEditingLocked(id);});
    ImGui::BeginDisabled(locked);
    if(ImGui::MenuItem(uiText("Paste attributes..."),nullptr,false,m_attributeClipboard && m_attributeDocumentSerial==m_documentSerial))requestPasteAttributes();
    const auto change=[&](bool visible) {
        pushUndoSnapshot(uiText("Edit"));
        for(int id:m_multiLayers) {const int i=layerIndexById(id);if(i>=0) m_layers[i].visible=visible;}
        markDirty();pushUndoSnapshot(uiText("Change selected layer visibility"));m_changedSinceSnapshot=false;
    };
    if(ImGui::MenuItem(uiText("Show selected layers"))) change(true);
    if(ImGui::MenuItem(uiText("Hide selected layers"))) change(false);
    if(ImGui::MenuItem(uiText("Lock selected layers"))) {
        pushUndoSnapshot(uiText("Edit"));
        for(int id:m_multiLayers) {const int i=layerIndexById(id);if(i>=0) m_layers[i].locked=true;}
        markDirty();pushUndoSnapshot(uiText("Lock selected layers"));m_changedSinceSnapshot=false;
    }
    ImGui::EndDisabled();
    if(locked) ImGui::TextWrapped("%s",uiText("Unlock the selected layers, descendants and parent groups first."));
    if(ImGui::MenuItem(uiText("Clear selection"))) {m_multiLayers.clear();selectLayer(-1);}
}
float VisualizerEditor::ancestorAudioGain(const Layer& layer,float atMs) const {
    float gain=1;int id=layer.parentGroupId;
    for(int depth=0;id>=0 && depth<16;++depth) {
        const int i=layerIndexById(id);if(i<0) return 0;
        const auto& parent=m_layers[i];
        if(!parent.visible || atMs<parent.startMs || atMs>=parent.endMs) return 0;
        if(parent.audioGroup) {
            if(parent.audioMuted) return 0;
            float volume=sampleProperty(parent,LayerProperty::Volume,atMs);
            if(!parent.patternLinks.empty()) volume+=patternModulation(parent.patternLinks,int(LayerProperty::Volume),atMs);
            gain*=std::clamp(volume,0.f,2.f)*audioFade(parent,atMs);
        }
        id=parent.parentGroupId;
    }
    return id>=0 ? 0 : gain;
}
int VisualizerEditor::groupEditingSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* name){log+=(ok ? "PASS: " : "FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    resetProject(10000,false);addText();addText();
    const int first=m_layers[0].id,second=m_layers[1].id;
    prepareLayerTree();selectLayerRow(first,false,false);selectLayerRow(second,false,true);
    check(m_multiLayers.size()==2,"Ctrl adds to layer selection");
    selectLayerRow(second,false,true);
    check(m_multiLayers==std::vector<int>({first}) && m_selected==layerIndexById(first),"Ctrl toggles off without leaving a false primary selection");
    resetHistory();const auto before=serializeDocumentText();
    check(applyGroupMove({first,second},-1,true,"  Test group  "),"create named group");
    const int group=m_layers[m_selected].id;
    check(m_layers[m_selected].name=="Test group" && m_layers[layerIndexById(first)].parentGroupId==group,"trimmed group name and stable child identities");
    undo();const auto restored=serializeDocumentText();
    check(restored==before,"group creation is one undo transaction");
    if(restored!=before) {
        size_t diff=0;while(diff<restored.size() && diff<before.size() && restored[diff]==before[diff]) ++diff;
        const size_t begin=diff>60 ? diff-60 : 0;
        log+="Before: "+before.substr(begin,180)+"\nRestored: "+restored.substr(begin,180)+"\n";
    }
    redo();
    check(layerIndexById(group)>=0,"redo restores group identities");
    check(renameLayer(group,"Renamed ## group"),"rename accepts literal user markers");
    check(!renameLayer(group," \t "),"blank rename rejected");
    check(applyGroupMove({first},group,true,"Inner"),"create subgroup under existing parent");
    const int inner=m_layers[m_selected].id;
    const auto valid=serializeDocumentText();
    check(!applyGroupMove({group},inner,false,"") && serializeDocumentText()==valid,"cycle rejected atomically");
    m_layers[layerIndexById(group)].locked=true;
    check(!renameLayer(first,"Should not change") && !createLayerKeys(first),"parent locks rename and key creation");
    m_layers[layerIndexById(group)].locked=false;m_playheadMs=500;
    check(createLayerKeys(inner) && propertyHasKeyAt(m_layers[layerIndexById(inner)],LayerProperty::X,500),"group creates transform keys at playhead");
    check(createMasterKeys() && !m_masterEffects.empty() && m_masterEffects.back().amount==0,"empty MASTER creates neutral keyed control");
    const auto masterCount=m_masterEffects.back().keys.size();createMasterKeys();
    check(m_masterEffects.back().keys.size()==masterCount,"repeated MASTER key creation is idempotent");
    resetProject(10000,false);
    Layer audio;audio.id=m_nextId++;audio.type=LayerType::Audio;audio.audioTrack=0;audio.volume=.8f;audio.startMs=0;audio.endMs=10000;
    const int audioId=audio.id;m_layers.push_back(audio);
    check(applyGroupMove({audioId},-1,true,""),"create automatically named audio group");
    const int audioGroup=m_layers[m_selected].id;
    m_layers[m_selected].volume=.5f;
    check(m_layers[m_selected].audioGroup && std::abs(audioTrackGainAt(0,500)-.4f)<.0001f,"audio group gain affects real mixer");
    m_playheadMs=500;check(createLayerKeys(audioGroup) && propertyHasKeyAt(m_layers[m_selected],LayerProperty::Volume,500),"audio group keys volume rather than visual transforms");
    m_layers[layerIndexById(audioGroup)].audioMuted=true;
    check(audioTrackGainAt(0,500)==0,"audio group mute silences descendants");
    const auto document=serializeDocumentText();
    check(applyDocumentText(document) && m_layers[layerIndexById(audioGroup)].audioGroup,"audio group domain survives save/load");
    addText();const int visual=m_layers[m_selected].id;const auto mixed=serializeDocumentText();
    check(!applyGroupMove({visual},audioGroup,false,"") && serializeDocumentText()==mixed,"cannot move visual layer into audio group");
    resetProject(10000,false);audio.id=m_nextId++;m_layers.push_back(audio);
    const int bakeChild=audio.id;applyGroupMove({bakeChild},-1,true,"Bake audio");
    const int bakeGroup=m_layers[m_selected].id;m_layers[m_selected].volume=.5f;
    const float gainBefore=audioTrackGainAt(0,500);resetHistory();const auto beforeBake=serializeDocumentText();
    ungroupSelected();
    check(layerIndexById(bakeGroup)<0 && std::abs(audioTrackGainAt(0,500)-gainBefore)<.0001f,"static audio group gain bakes without changing mixer output");
    const auto afterBake=serializeDocumentText();undo();check(serializeDocumentText()==beforeBake,"audio bake is one undo transaction");
    redo();check(serializeDocumentText()==afterBake,"redo restores baked audio clips");
    applyDocumentText(beforeBake);selectLayer(layerIndexById(bakeGroup));m_layers[m_selected].volume=2;
    m_layers[layerIndexById(bakeChild)].volume=2;const auto clipping=serializeDocumentText();ungroupSelected();
    check(serializeDocumentText()==clipping,"audio bake refuses gain above child limit atomically");
    m_layers[m_selected].volume=.5f;m_layers[layerIndexById(bakeChild)].tracks[int(LayerProperty::Volume)].keys={{0,.8f,0},{1000,.5f,0}};
    const auto dynamic=serializeDocumentText();ungroupSelected();check(serializeDocumentText()==dynamic,"audio bake refuses animated child gain");
    applyDocumentText(beforeBake);selectLayer(layerIndexById(bakeGroup));m_layers[m_selected].audioMuted=true;ungroupSelected();
    check(layerIndexById(bakeGroup)<0 && audioTrackGainAt(0,500)==0,"static group mute survives audio baking");
    resetProject(10000,false);addText();
    const int child=m_layers[0].id;
    applyGroupMove({child},-1,true,"Inner");const int innerId=m_layers[m_selected].id;
    applyGroupMove({innerId},-1,true,"Outer");const int outerId=m_layers[m_selected].id;
    auto& outer=m_layers[layerIndexById(outerId)];outer.scaleX=.7f;outer.scaleY=.4f;outer.rotation=30;outer.x+=60;
    auto& innerLayer=m_layers[layerIndexById(innerId)];innerLayer.scaleX=1.3f;innerLayer.scaleY=.8f;innerLayer.rotation=-40;
    m_compositionScale=1;m_compositionRotation=0;m_compositionAtMs=-1;
    const auto delta=canvasLayerDelta(child,12,-5,500,true);
    const auto screen=canvasLayerDelta(child,delta[0],delta[1],500,false);
    check(std::abs(screen[0]-12)<.001f && std::abs(screen[1]+5)<.001f,"nested canvas drag converts through every parent");
    selectLayer(layerIndexById(child));const float oldX=m_layers[m_selected].x,oldY=m_layers[m_selected].y;
    nudgeCanvasSelection(12,-5,500);
    const auto actual=canvasLayerDelta(child,m_layers[m_selected].x-oldX,m_layers[m_selected].y-oldY,500,false);
    check(std::abs(actual[0]-12)<.001f && std::abs(actual[1]+5)<.001f,"keyboard nudge follows screen axes inside rotated groups");
    const float childX=m_layers[layerIndexById(child)].x,innerX=m_layers[layerIndexById(innerId)].x;
    selectLayer(layerIndexById(outerId));m_multiLayers={outerId,innerId,child};nudgeCanvasSelection(10,0,500);
    check(m_layers[layerIndexById(child)].x==childX && m_layers[layerIndexById(innerId)].x==innerX,"selected ancestor moves descendants once, not twice");
    m_selected=layerIndexById(child);const float parentX=m_layers[layerIndexById(outerId)].x;
    nudgeCanvasSelection(10,0,500);
    check(m_layers[layerIndexById(child)].x==childX && m_layers[layerIndexById(innerId)].x==innerX &&
        std::abs(m_layers[layerIndexById(outerId)].x-parentX-10)<.001f,"child primary selection still moves its selected ancestor only once");
    m_playheadMs=m_compositionAtMs=500;m_alignToSelection=false;
    m_compositionBounds={{outerId,100,100,500,400},{innerId,120,130,450,350},{child,150,160,300,220}};
    const float beforeAlign=m_layers[layerIndexById(outerId)].x;
    alignComposition(viz::VisualAlign::Left);
    check(std::abs(m_layers[layerIndexById(outerId)].x-beforeAlign+100)<.001f &&
        m_layers[layerIndexById(child)].x==childX && m_layers[layerIndexById(innerId)].x==innerX,
        "align ignores descendants already moved by a selected group");
    m_compositionAtMs=500;
    const float childScale=m_layers[layerIndexById(child)].scaleX,innerScale=m_layers[layerIndexById(innerId)].scaleX;
    frameComposition(true);
    check(m_layers[layerIndexById(child)].scaleX==childScale && m_layers[layerIndexById(innerId)].scaleX==innerScale,
        "frame everything does not scale nested children twice");
    selectLayer(layerIndexById(child));m_multiLayers.clear();m_compositionAtMs=500;
    m_compositionBounds={{child,100,160,300,220}};
    const float alignX=m_layers[m_selected].x,alignY=m_layers[m_selected].y;
    alignComposition(viz::VisualAlign::Left);
    const auto aligned=canvasLayerDelta(child,m_layers[m_selected].x-alignX,m_layers[m_selected].y-alignY,500,false);
    check(std::abs(aligned[0]+100)<.001f && std::abs(aligned[1])<.001f,"align child converts world displacement through rotated parents");
    m_selected=layerIndexById(innerId);CanvasSelection local;std::vector<CanvasHit> hits;
    groupCanvasGeometry(m_selected,{20,30},.5f,500,&hits,&local);
    const auto original=local;
    const auto matrix=viz::Affine2D::around(340,210,30,0,.7f,.4f,.52359878f);
    transformGroupGeometry(matrix,&hits,&local);const auto recovered=localCanvasSelection(local);
    check(recovered.valid && std::abs(recovered.center.x-original.center.x)<.001f &&
        std::abs(recovered.corners[2].y-original.corners[2].y)<.001f,"resize and rotation handles recover their exact local frame");
    #include "../tools/VisualizerGroupBakeModelChecks.inl"
    if(report) *report=log;return failures;
}
} // namespace fml
