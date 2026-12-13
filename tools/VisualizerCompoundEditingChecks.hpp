#pragma once
namespace fml {
int VisualizerEditor::compoundEditingSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* name){log+=(ok ? "PASS: " : "FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    resetProject(10000,false);addText();const int child=m_layers[0].id;
    m_layers[0].startMs=1000;m_layers[0].endMs=9000;
    m_layers[0].tracks[int(LayerProperty::X)].keys={{1000,10,8,{{.2f,.1f,.7f,.8f}}},{9000,600,0}};
    applyGroupMove({child},-1,true,"Cut test",true);int group=m_layers[m_selected].id;
    m_layers[m_selected].fadeInMs=6000;m_layers[m_selected].fadeOutMs=1000;
    m_layers[m_selected].effects={makeEffect(EffectType::Pulse,1000,9000)};
    const auto original=serializeDocumentText();resetHistory();
    check(!splitLayerAt(m_selected,1000) && !splitLayerAt(m_selected,8999),"reject zero-length compound cuts");
    check(splitLayerAt(m_selected,5000),"split whole compound");const int tail=m_layers[m_selected].id;
    check(m_layers.size()==4 && tail!=group,"both halves own independent full subtrees");
    check(m_layers[layerIndexById(group)].endMs==5000 && m_layers[layerIndexById(tail)].startMs==5000,"compound split windows are adjacent");
    check(std::abs(clipFade(m_layers[layerIndexById(tail)],5500)-.75f)<.0001f,"cut does not restart a long fade-in");
    const auto layout=timelineLayout(40,18);
    check(layout.rows.size()==2 && layout.rows[0].offset==layout.rows[1].offset,"two compound halves share a timeline row");
    int copyChild=-1;for(const auto& l:m_layers) if(l.parentGroupId==tail)copyChild=l.id;
    check(copyChild>=0 && sampleProperty(m_layers[layerIndexById(copyChild)],LayerProperty::X,5500)==sampleProperty(m_layers[layerIndexById(child)],LayerProperty::X,5500),"split preserves non-linear curves without approximation");
    check(m_layers[layerIndexById(tail)].effects[0].startMs==1000,"split keeps temporal effect origin");
    const auto sliced=serializeDocumentText();check(nlohmann::json::parse(sliced)["version"]==5,"new compound timing uses guarded v5 format");
    undo();check(serializeDocumentText()==original,"split is one undo step");redo();check(serializeDocumentText()==sliced,"split redo restores both subtrees");
    selectLayer(layerIndexById(tail));copySelected();m_playheadMs=0;pasteCopiedAt(0);const int pasted=m_layers[m_selected].id;
    check(pasted!=tail && m_layers.size()==6 && m_layers[m_selected].startMs==0,"clipboard pastes full trimmed compound at playhead");
    check(m_layers[m_selected].compoundEnvelopeStartMs==-4000,"paste shifts original envelope including hidden negative time");
    const auto pastedDoc=serializeDocumentText();undo();check(m_layers.size()==4,"one undo removes whole pasted subtree");redo();check(serializeDocumentText()==pastedDoc,"clipboard paste redo");
    check(applyDocumentText(pastedDoc) && serializeDocumentText()==pastedDoc,"split and pasted compound roundtrip");
    selectLayer(layerIndexById(pasted));const float rootStart=m_layers[m_selected].startMs,rootEnd=m_layers[m_selected].endMs;
    check(slipCompound(pasted,250),"advance compound contents");
    check(m_layers[layerIndexById(pasted)].startMs==rootStart && m_layers[layerIndexById(pasted)].endMs==rootEnd,"slip preserves container window");
    check(m_layers[layerIndexById(pasted)].compoundEnvelopeStartMs==-4250,"slip carries temporal effects and envelope");
    undo();check(serializeDocumentText()==pastedDoc,"slip is one undo transaction");
    int locked=-1;for(const auto& l:m_layers) if(l.parentGroupId==pasted)locked=l.id;
    m_layers[layerIndexById(locked)].locked=true;const auto beforeLock=serializeDocumentText();
    check(!splitCompoundAt(layerIndexById(pasted),2000) && !slipCompound(pasted,100) && serializeDocumentText()==beforeLock,"locked descendant blocks split and slip atomically");
    m_layers[layerIndexById(locked)].locked=false;selectLayer(layerIndexById(pasted));resetHistory();const auto beforeCut=serializeDocumentText();cutSelected();
    check(layerIndexById(pasted)<0 && m_layers.size()==4,"cut removes entire copied subtree");pasteCopiedAt(0);check(m_layers.size()==6,"cut clipboard can restore subtree");
    undo();undo();check(serializeDocumentText()==beforeCut,"cut and paste each have separate undo steps");
    // Cutting without selection operates only on visible compound containers.
    resetProject(10000,false);addText();applyGroupMove({m_layers[0].id},-1,true,"Outer",true);group=m_layers[m_selected].id;
    selectLayer(-1);m_playheadMs=4000;check(cutAtPlayhead()==1 && m_layers.size()==4,"global scissors do not also split hidden compound children");
    // Audio source maps must be clipped to ancestors, or moving the second
    // half replays hidden PCM from its duplicated children.
    resetProject(10000,false);addAudioTrack(0,"Audio");const int audioId=m_layers[0].id;
    applyGroupMove({audioId},-1,true,"Audio compound",true);group=m_layers[m_selected].id;
    m_layers[m_selected].audioFadeInMs=8000;
    check(splitCompoundAt(m_selected,4000),"split audio compound");const int audioTail=m_layers[m_selected].id;
    check(std::abs(audioTrackGainAt(0,5000)-.625f)<.0001f,"audio fade remains continuous across compound cut");
    VisualizerHost h;std::vector<VisualizerHost::AudioClip> published;
    h.setAudioClips=[&](const auto& clips){published=clips;};publishAudioClips(h);
    check(published.size()==2 && published[0].endMs<=4000 && published[1].startMs>=4000 && published[1].sourceStartMs==4000,"published audio windows include ancestor trims and source offsets");
    auto& moved=m_layers[layerIndexById(audioTail)];moved.startMs+=1000;moved.endMs+=1000;shiftLayerContent(moved,1000);publishAudioClips(h);
    check(published[1].startMs==5000 && published[1].sourceStartMs==4000,"moved second half carries its source audio");
    check(slipCompound(audioTail,500),"slip audio compound");publishAudioClips(h);
    check(published[1].startMs==5000 && published[1].sourceStartMs==4500,"audio slip changes source offset but not output window");
    // Destination domain and nesting are validated before allocating IDs.
    selectLayer(layerIndexById(audioTail));copySelected();leaveCompound(true);addText();const int visual=m_layers[m_selected].id;
    applyGroupMove({visual},-1,true,"Video",true);openCompound(m_layers[m_selected].id);const auto domainBefore=serializeDocumentText();
    check(!pasteCompoundAt(0) && serializeDocumentText()==domainBefore,"paste rejects audio into video compound");
    if(report)*report=log;return failures;
}
}
