#include "Visualizer.hpp"
#include "UiText.hpp"
#include "UiPopup.hpp"
#include "../fml_core/VisualRipplePlan.hpp"
#include <algorithm>
#include <unordered_set>
#include <unordered_map>
#include <limits>
namespace fml {
std::vector<int> VisualizerEditor::editorialLane(int id)const {
    const int at=layerIndexById(id);if(at<0)return {};
    const auto& anchor=m_layers[at];if(anchor.track<0 || (anchor.type==LayerType::Group&&!anchor.compound))return {id};
    std::vector<const Layer*> siblings;for(const auto& l:m_layers)if(l.parentGroupId==anchor.parentGroupId)siblings.push_back(&l);
    size_t found=0;while(found<siblings.size()&&siblings[found]->id!=id)++found;
    const auto compatible=[&](const Layer& l){return l.track==anchor.track && (l.type!=LayerType::Group||l.compound) &&
        (l.type==LayerType::Audio||l.audioGroup)==(anchor.type==LayerType::Audio||anchor.audioGroup);};
    size_t first=found,last=found+1;
    while(first>0&&compatible(*siblings[first-1]))--first;
    while(last<siblings.size()&&compatible(*siblings[last]))++last;
    std::vector<int> ids;for(size_t i=first;i<last;++i)ids.push_back(siblings[i]->id);return ids;
}
void VisualizerEditor::updateEditorSourceBounds(VisualizerHost& host) {
    m_editorSourceBounds.clear();if(!host.trackDurationMs)return;
    for(const auto& l:m_layers)if(l.type==LayerType::Audio&&l.audioTrack>=0) {
        const double duration=host.trackDurationMs(l.audioTrack);
        if(std::isfinite(duration)&&duration>0)m_editorSourceBounds[l.audioTrack]=duration;
    }
}
bool VisualizerEditor::validateMediaWindow(const Layer& l,const Layer* previous)const {
    if(l.type!=LayerType::Video&&l.type!=LayerType::Audio)return true;
    const auto audio=m_editorSourceBounds.find(l.audioTrack);
    const double duration=l.type==LayerType::Video?l.videoDurationMs:(audio==m_editorSourceBounds.end()?0:audio->second);
    if(l.type==LayerType::Video&&l.videoTime.enabled) {
        if(duration<=0)return false;
        const auto& v=l.videoTime;const double low=std::max(0.,v.inMs),high=v.outMs>0?std::min(duration,v.outMs):duration;
        if(high<=low || (v.outMs>duration+.001))return false;
        if(v.mode==1)return true;
        if(v.mode==2)return std::isfinite(v.freezeMs)&&v.freezeMs>=low&&v.freezeMs<high;
        std::vector<double> points{l.startMs,std::max(double(l.startMs),double(l.endMs)-.001)};
        for(const auto& k:v.keys)if(k.atMs>l.startMs&&k.atMs<l.endMs)points.push_back(k.atMs);
        for(const auto& cue:v.cues)if(cue.atMs>l.startMs&&cue.atMs<l.endMs){points.push_back(cue.atMs);points.push_back(std::max(double(l.startMs),cue.atMs-.001));}
        std::sort(points.begin(),points.end());const auto endpoints=points;
        for(size_t i=1;i<endpoints.size();++i){
            double a=endpoints[i-1],b=endpoints[i],va=viz::videoRateAt(v,a),vb=viz::videoRateAt(v,std::max(a,b-.00001));
            if(va*vb<0){for(int n=0;n<40;++n){const double mid=(a+b)*.5;if(viz::videoRateAt(v,mid)*va>0)a=mid;else b=mid;}points.push_back((a+b)*.5);}
        }
        for(double at:points)if(viz::videoTimeAt(v,at,duration)<0)return false;return true;
    }
    const double first=l.audioSourceMs,last=first+double(l.endMs)-l.startMs;
    if(!std::isfinite(first)||first<-.001)return false;
    if(duration>0)return last<=duration+.01;
    return previous && l.audioSourceMs>=previous->audioSourceMs-.001 &&
        last<=previous->audioSourceMs+double(previous->endMs)-previous->startMs+.01;
}
bool VisualizerEditor::commitEditorial(std::vector<Layer>& changes,const std::vector<int>& removed,const char* label,bool history) {
    if(m_export.running)return false;
    std::unordered_set<int> deleting(removed.begin(),removed.end());
    std::unordered_map<int,const Layer*> proposals;for(const auto& l:changes)if(!proposals.emplace(l.id,&l).second)return false;
    const auto next=[&](int id)->const Layer*{
        if(deleting.count(id))return nullptr;const auto p=proposals.find(id);if(p!=proposals.end())return p->second;
        const int at=layerIndexById(id);return at<0?nullptr:&m_layers[at];
    };
    for(const auto& l:m_layers)if(deleting.count(l.id)||proposals.count(l.id)) {
        if(layerEditingLocked(l.id)){m_status=uiText("Unlock affected clips, descendants and parent groups before ripple editing.");return false;}
    }
    for(const auto& l:changes){
        if(!std::isfinite(l.startMs)||!std::isfinite(l.endMs)||l.endMs-l.startMs<1 || std::abs(l.startMs)>viz::PatternProject::maxTimeMs || std::abs(l.endMs)>viz::PatternProject::maxTimeMs)return false;
        bool movedInsideParent=false;
        for(int p=l.parentGroupId,depth=0;p>=0&&depth<16;++depth){if(proposals.count(p)){movedInsideParent=true;break;}const int i=layerIndexById(p);if(i<0)break;p=m_layers[i].parentGroupId;}
        const auto& previous=m_layers[layerIndexById(l.id)];
        if(!movedInsideParent && (l.startMs!=previous.startMs || l.endMs!=previous.endMs)) {
            const auto* parent=next(l.parentGroupId);
            if(l.startMs<0 || (parent&&(l.startMs<parent->startMs-.001 || l.endMs>parent->endMs+.001))){m_status=uiText("The edit would exceed the timeline or parent clip window.");return false;}
        }
    }
    for(const auto& old:m_layers) {
        if(deleting.count(old.id))continue;const auto* l=next(old.id);
        if(l->transition.type && (proposals.count(l->id)||proposals.count(l->transition.sourceId)||deleting.count(l->transition.sourceId))){
            const auto* source=next(l->transition.sourceId);
            if(!source || source->parentGroupId!=l->parentGroupId || source->startMs>l->startMs || source->endMs<=l->startMs) {
                m_status=uiText("The edit would break a transition. Adjust or disable that transition first.");return false;
            }
        }
        if((old.mask.mode==1||old.mask.mode==2)&&deleting.count(old.mask.sourceId)){m_status=uiText("This clip is a mask source. Unlink the mask before deleting it.");return false;}
    }
    if(changes.empty()&&removed.empty())return false;
    if(history)pushUndoSnapshot(uiText("Edit"));
    const int selection=m_selected>=0&&m_selected<int(m_layers.size())?m_layers[m_selected].id:-1;
    for(auto& l:changes){
        const auto& old=m_layers[layerIndexById(l.id)];
        for(auto& key:m_selectedKeys)if(key.layerId==l.id){
            if(key.effectId<0 && key.property>=0 && key.property<int(l.tracks.size())){
                const auto& a=old.tracks[key.property].keys;const auto& b=l.tracks[key.property].keys;
                if(a.size()==b.size())for(size_t j=0;j<a.size();++j)if(std::abs(a[j].atMs-key.atMs)<.001f){key.atMs=b[j].atMs;break;}
            }else{
                const int a=effectIndexById(old.effects,key.effectId),b=effectIndexById(l.effects,key.effectId);
                if(a>=0 && b>=0 && old.effects[a].keys.size()==l.effects[b].keys.size())
                    for(size_t j=0;j<old.effects[a].keys.size();++j)if(int(old.effects[a].keys[j].property)==key.property && std::abs(old.effects[a].keys[j].atMs-key.atMs)<.001f){key.atMs=l.effects[b].keys[j].atMs;break;}
            }
        }
        m_layers[layerIndexById(l.id)]=std::move(l);
    }
    m_layers.erase(std::remove_if(m_layers.begin(),m_layers.end(),[&](const auto& l){return deleting.count(l.id);}),m_layers.end());
    m_selected=layerIndexById(selection);if(m_selected<0&&!m_layers.empty())m_selected=int(m_layers.size())-1;
    m_multiLayers.erase(std::remove_if(m_multiLayers.begin(),m_multiLayers.end(),[&](int id){return deleting.count(id);}),m_multiLayers.end());
    m_multiEffects.erase(std::remove_if(m_multiEffects.begin(),m_multiEffects.end(),[&](const auto& ref){return deleting.count(ref.first);}),m_multiEffects.end());
    m_selectedKeys.erase(std::remove_if(m_selectedKeys.begin(),m_selectedKeys.end(),[&](const auto& k){return deleting.count(k.layerId);}),m_selectedKeys.end());
    if(layerIndexById(m_compoundScope)<0)m_compoundScope=-1;
    m_selectedEffectId=-1;for(const auto& l:m_layers)if(!m_fitDurationToContent)m_durationMs=std::max(m_durationMs,double(l.endMs));
    markDirty();m_pendingLabel=uiText(label);
    if(history){pushUndoSnapshot(uiText(label));m_changedSinceSnapshot=false;}
    return true;
}
bool VisualizerEditor::applyClipWindow(int id,float start,float end,bool history) {
    const int at=layerIndexById(id);if(at<0||m_export.running||!std::isfinite(start)||!std::isfinite(end)||end-start<1)return false;
    const auto& original=m_layers[at];if(start==original.startMs&&end==original.endMs)return false;
    if(original.type==LayerType::Group)for(const auto& l:m_layers)if(descendantOf(l.id,id)&&layerEditingLocked(l.id)){
        m_status=uiText("Unlock affected clips, descendants and parent groups before ripple editing.");return false;
    }
    Layer owner=original;freezeLayerTiming(owner);setLayerStart(owner,start);owner.endMs=end;owner.videoFrameReady=false;
    if(!validateMediaWindow(owner,&original)){m_status=uiText("The edit exceeds the available source. Wait for its duration or choose a shorter range.");return false;}
    std::vector<Layer> changes;changes.push_back(std::move(owner));
    const float delta=end-original.endMs;
    if(m_rippleEditing&&std::abs(delta)>.001f) {
        std::vector<viz::GapClip> lane;
        for(int clip:editorialLane(id)){const auto& l=m_layers[layerIndexById(clip)];bool locked=layerEditingLocked(clip);
            for(const auto& child:m_layers)if(descendantOf(child.id,clip)&&layerEditingLocked(child.id))locked=true;
            lane.push_back({clip,l.startMs,l.endMs,locked});}
        const auto plan=viz::planRipple(lane,id,original.endMs,delta);
        if(!plan.error.empty()){m_status=uiText(plan.error.c_str());return false;}
        std::unordered_map<int,float> moving;
        for(const auto& shift:plan.shifts)for(const auto& l:m_layers)if(l.id==shift.id||descendantOf(l.id,shift.id))moving[l.id]=float(shift.delta);
        for(const auto& l:m_layers)if(moving.count(l.id)){auto moved=l;moved.startMs+=moving[l.id];moved.endMs+=moving[l.id];shiftLayerContent(moved,moving[l.id],false);changes.push_back(std::move(moved));}
    }
    return commitEditorial(changes,{},m_rippleEditing?"Ripple trim":"Trim clip window",history);
}
bool VisualizerEditor::deleteEditorialClip(int id) {
    const int at=layerIndexById(id);if(at<0)return false;const auto& owner=m_layers[at];
    std::vector<int> removed;for(const auto& l:m_layers)if(l.id==id||descendantOf(l.id,id))removed.push_back(l.id);
    std::vector<Layer> changes;
    if(m_rippleEditing){
        std::vector<viz::GapClip> lane;
        for(int clip:editorialLane(id)){const auto& l=m_layers[layerIndexById(clip)];bool locked=layerEditingLocked(clip);
            for(const auto& child:m_layers)if(descendantOf(child.id,clip)&&layerEditingLocked(child.id))locked=true;lane.push_back({clip,l.startMs,l.endMs,locked});}
        const auto plan=viz::planRipple(lane,id,owner.endMs,owner.startMs-owner.endMs);
        if(!plan.error.empty()){m_status=uiText(plan.error.c_str());return false;}
        std::unordered_map<int,float> moving;
        for(const auto& shift:plan.shifts)for(const auto& l:m_layers)if(l.id==shift.id||descendantOf(l.id,shift.id))moving[l.id]=float(shift.delta);
        for(const auto& l:m_layers)if(moving.count(l.id)){auto next=l;next.startMs+=moving[l.id];next.endMs+=moving[l.id];shiftLayerContent(next,moving[l.id],false);changes.push_back(std::move(next));}
    }
    return commitEditorial(changes,removed,m_rippleEditing?"Ripple delete":"Delete clip",true);
}
bool VisualizerEditor::deleteEditorialSelection(){
    if(m_export.running)return false;
    VisualizerEditor staged;if(!staged.applyDocumentText(serializeDocumentText()))return false;
    staged.m_rippleEditing=true;
    std::vector<int> roots;
    for(int id:m_multiLayers)if(layerIndexById(id)>=0 && !std::any_of(m_multiLayers.begin(),m_multiLayers.end(),[&](int p){return p!=id&&descendantOf(id,p);}))roots.push_back(id);
    std::sort(roots.begin(),roots.end(),[&](int a,int b){return m_layers[layerIndexById(a)].startMs>m_layers[layerIndexById(b)].startMs;});
    if(roots.empty())return false;
    for(auto& l:staged.m_layers)if(std::any_of(roots.begin(),roots.end(),[&](int id){return l.id==id || staged.descendantOf(l.id,id);})){
        l.transition.type=0;l.mask.mode=0;
    }
    for(int id:roots)if(!staged.deleteEditorialClip(id)){m_status=staged.m_status;return false;}
    for(const auto& ref:m_multiEffects){
        if(ref.first>=0 && staged.layerIndexById(ref.first)<0)continue;
        if(ref.first>=0 && staged.layerEditingLocked(ref.first)){m_status=uiText("Unlock affected clips, descendants and parent groups before ripple editing.");return false;}
        auto& stack=ref.first<0?staged.m_masterEffects:staged.m_layers[staged.layerIndexById(ref.first)].effects;
        const int i=effectIndexById(stack,ref.second);if(i>=0)stack.erase(stack.begin()+i);
    }
    const auto result=staged.serializeDocumentText();pushUndoSnapshot(uiText("Edit"));
    if(!applyDocumentText(result))return false;
    clearMultiSelection();markDirty();pushUndoSnapshot(uiText("Ripple delete selection"));m_changedSinceSnapshot=false;return true;
}
bool VisualizerEditor::slipMediaClip(int id,float advance,bool history) {
    const int i=layerIndexById(id);if(i<0||!std::isfinite(advance)||std::abs(advance)<.0001f)return false;
    const auto& old=m_layers[i];if(old.type!=LayerType::Video&&old.type!=LayerType::Audio){m_status=uiText("Slip is available for video and audio clips.");return false;}
    auto l=old;l.audioSourceMs+=advance;l.videoFrameReady=false;
    if(l.videoTime.enabled){l.videoTime.sourceMs+=advance;l.videoTime.freezeMs+=advance;for(auto& cue:l.videoTime.cues)cue.sourceMs+=advance;}
    if(!validateMediaWindow(l)){m_status=uiText("The edit exceeds the available source. Wait for its duration or choose a shorter range.");return false;}
    std::vector<Layer> changes;changes.push_back(std::move(l));return commitEditorial(changes,{},"Slip clip contents",history);
}
int VisualizerEditor::rollNeighbor(int id,bool previous)const {
    const int i=layerIndexById(id);if(i<0)return -1;const auto& l=m_layers[i];int match=-1;
    if(l.type!=LayerType::Video&&l.type!=LayerType::Audio)return -1;
    for(int other:editorialLane(id))if(other!=id){const auto& c=m_layers[layerIndexById(other)];
        if(c.type!=LayerType::Video&&c.type!=LayerType::Audio)continue;
        if(std::abs(previous?c.endMs-l.startMs:c.startMs-l.endMs)<.01f){if(match>=0)return -1;match=c.id;}}
    if(match>=0){
        const float cut=previous?l.startMs:l.endMs;
        for(int other:editorialLane(id))if(other!=id && other!=match){const auto& c=m_layers[layerIndexById(other)];
            if(c.startMs<cut-.01f && c.endMs>cut+.01f)return -1;
        }
    }
    return match;
}
bool VisualizerEditor::rollMediaCut(int left,int right,float cut,bool history) {
    const int a=layerIndexById(left),b=layerIndexById(right);
    if(a<0||b<0||left==right||!std::isfinite(cut)||rollNeighbor(left,false)!=right)return false;
    const auto& first=m_layers[a];const auto& second=m_layers[b];
    if(cut-first.startMs<1||second.endMs-cut<1||std::abs(cut-first.endMs)<.0001f)return false;
    Layer l=first,r=second;freezeLayerTiming(l);freezeLayerTiming(r);l.endMs=cut;setLayerStart(r,cut);r.videoFrameReady=false;l.videoFrameReady=false;
    if(!validateMediaWindow(l,&first)||!validateMediaWindow(r,&second)){m_status=uiText("The edit exceeds the available source. Wait for its duration or choose a shorter range.");return false;}
    std::vector<Layer> changes;changes.push_back(std::move(l));changes.push_back(std::move(r));return commitEditorial(changes,{},"Roll shared cut",history);
}
void VisualizerEditor::beginEditorialGesture(int id,Tool tool,TimeEdit edit,float mouse,int neighbor) {
    if(m_editorialGesture.owner>=0)return;
    pushUndoSnapshot(uiText("Edit"));auto& g=m_editorialGesture;g.owner=id;g.tool=tool;g.edit=edit;g.mouseX=mouse;g.neighbor=neighbor;g.before=serializeDocumentText();g.dirty=m_dirty;
    g.selected=m_selected>=0?m_layers[m_selected].id:-1;g.scope=compoundScope();g.selection=m_multiLayers;
    const int i=layerIndexById(id);if(i>=0)g.cutMs=m_layers[i].endMs;
}
void VisualizerEditor::finishEditorialGesture() {
    if(m_editorialGesture.owner<0)return;
    if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)){
        m_editorialEscConsumed=true;
        const auto g=m_editorialGesture;m_editorialGesture={};applyDocumentText(g.before);m_dirty=g.dirty;m_changedSinceSnapshot=false;
        m_compoundScope=g.scope;selectLayer(layerIndexById(g.selected));m_multiLayers=g.selection;m_layerDrag=TimeEdit::None;
    }else if(!ImGui::IsMouseDown(ImGuiMouseButton_Left)){
        pushUndoSnapshot(uiText(m_editorialGesture.tool==Tool::Slip?"Slip clip contents":m_editorialGesture.tool==Tool::Roll?"Roll shared cut":"Trim clip window"));
        m_changedSinceSnapshot=false;m_editorialGesture={};m_layerDrag=TimeEdit::None;
    }
}
void VisualizerEditor::requestSlipDialog(int id){m_preciseDialogOwner=id;m_preciseDialogRoll=false;m_preciseDialogValue=0;m_preciseDialogError.clear();m_preciseDialogOpen=true;}
void VisualizerEditor::requestRollDialog(int id,bool previous){
    const int neighbor=rollNeighbor(id,previous);
    if(neighbor<0){m_status=uiText("Roll needs two adjacent media clips on the same track.");return;}
    m_preciseDialogOwner=previous?neighbor:id;m_preciseDialogNeighbor=previous?id:neighbor;m_preciseDialogRoll=true;
    m_preciseDialogValue=m_layers[layerIndexById(m_preciseDialogOwner)].endMs*.001f;m_preciseDialogError.clear();m_preciseDialogOpen=true;
}
void VisualizerEditor::drawPreciseEditDialog(){
    const std::string title=std::string(uiText(m_preciseDialogRoll?"Roll shared cut":"Slip clip contents"))+"###precise-media-edit";
    if(m_preciseDialogOpen){ImGui::OpenPopup(title.c_str());m_preciseDialogOpen=false;}
    centerNextModal();if(!ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize))return;
    const int i=layerIndexById(m_preciseDialogOwner);if(i<0){ImGui::CloseCurrentPopup();ImGui::EndPopup();return;}
    ImGui::TextWrapped("%s",m_layers[i].name.c_str());
    ImGui::TextWrapped("%s",uiText(m_preciseDialogRoll?"Move only the shared cut. Both outer edges and later clips stay in place.":"Positive values show later source content. The clip window and its effects stay in place."));
    ImGui::SetNextItemWidth(240);ImGui::InputFloat(uiText(m_preciseDialogRoll?"Shared cut (s)":"Source advance (s)"),&m_preciseDialogValue,.01f,.1f,"%.3f");
    if(!m_preciseDialogError.empty())ImGui::TextWrapped("%s",m_preciseDialogError.c_str());
    if(ImGui::Button(uiText("Apply"))){
        const bool ok=m_preciseDialogRoll?rollMediaCut(m_preciseDialogOwner,m_preciseDialogNeighbor,m_preciseDialogValue*1000):slipMediaClip(m_preciseDialogOwner,m_preciseDialogValue*1000);
        if(ok)ImGui::CloseCurrentPopup();else m_preciseDialogError=m_status;
    }
    ImGui::SameLine();if(ImGui::Button(uiText("Cancel"))||ImGui::IsKeyPressed(ImGuiKey_Escape,false))ImGui::CloseCurrentPopup();ImGui::EndPopup();
}
}
