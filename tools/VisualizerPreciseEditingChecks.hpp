#pragma once
#include "../fml_core/VisualRipplePlan.hpp"
#include "../fml_core/VisualSourceRange.hpp"
#include <limits>
namespace fml {
int VisualizerEditor::preciseEditingSelfCheck(std::string* report){
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* name){log+=(ok?"PASS: ":"FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    VisualizerEditor e;
    const auto reset=[&]{e.resetProject(12000,false);e.m_fitDurationToContent=false;e.m_rippleEditing=true;};
    const auto add=[&](LayerType type,float start,float end,int track,int parent=-1){
        Layer l;l.id=e.m_nextId++;l.type=type;l.name="Clip "+std::to_string(l.id);l.startMs=start;l.endMs=end;l.track=track;l.parentGroupId=parent;
        l.videoDurationMs=20000;l.audioTrack=type==LayerType::Audio?0:-1;l.audioSourceMs=1000;l.x=48;l.y=32;
        e.m_layers.push_back(l);return l.id;
    };
    const auto at=[&](int id)->Layer&{return e.m_layers[e.layerIndexById(id)];};
    check(viz::SourceRange{250,1000,2000}.valid() && !viz::SourceRange{1000,1000,2000}.valid() &&
          !viz::SourceRange{-1,1000,2000}.valid() && !viz::SourceRange{0,3000,2000}.valid(),"source selection validates positive finite exclusive ranges");
    check(!viz::SourceRange{0,std::numeric_limits<double>::infinity(),2000}.valid(),"source selection rejects non-finite times");
    viz::SourceRange marks{0,2000,2000};
    check(marks.markIn(500)&&marks.markOut(1000)&&marks.length()==500,"source marks preserve exact exclusive frame endpoints");
    check(marks.markIn(1500)&&marks.outMs==2000&&marks.markOut(500)&&marks.inMs==0,"crossing source marks adjusts the opposite edge to keep a valid selection");
    check(!marks.markOut(0)&&!marks.markIn(2000)&&marks.valid(),"invalid endpoint marks leave the previous source selection valid");
    const auto blocked=viz::planRipple({{1,0,1000},{2,900,2000}},1,1000,200);
    check(!blocked.error.empty() && blocked.shifts.empty(),"overlapping ripple suffix is rejected without partial shifts");
    reset();const int owner=add(LayerType::Video,1000,2000,1),next=add(LayerType::Video,2000,3000,1),other=add(LayerType::Video,2000,3000,2);
    at(next).tracks[int(LayerProperty::Y)].keys={{2200,20,1}};
    auto fx=e.makeEffect(EffectType::Pulse,2000,3000);fx.keys={{EffectProperty::Amount,2200,.2f,1}};at(next).effects={fx};
    e.selectLayer(e.layerIndexById(owner));
    e.m_selectedKeys={{next,-1,int(LayerProperty::Y),2200},{next,fx.id,int(EffectProperty::Amount),2200}};
    e.resetHistory();const auto before=e.serializeDocumentText();
    check(e.applyClipWindow(owner,1000,2500),"ripple trim commits the owner and its physical-track suffix");
    check(at(next).startMs==2500 && at(other).startMs==2000 && at(next).audioSourceMs==1000,"ripple preserves source offset and leaves another track on the same bus untouched");
    check(at(next).tracks[int(LayerProperty::Y)].keys[0].atMs==2700 && at(next).effects[0].keys[0].atMs==2700 &&
          e.m_selectedKeys[0].atMs==2700 && e.m_selectedKeys[1].atMs==2700,"ripple moves layer/effect keys and their selected references exactly once");
    const auto after=e.serializeDocumentText();e.undo();check(e.serializeDocumentText()==before,"ripple trim has one complete undo");
    e.redo();check(e.serializeDocumentText()==after,"ripple trim redoes the complete suffix");
    at(next).locked=true;const auto locked=e.serializeDocumentText();const auto depth=e.m_undoStack.size();
    check(!e.applyClipWindow(owner,1000,2700) && e.serializeDocumentText()==locked && e.m_undoStack.size()==depth,"locked ripple follower rejects trim without document/history changes");
    check(!e.deleteEditorialClip(owner) && e.serializeDocumentText()==locked,"locked ripple follower rejects deletion before deleting owner");
    at(next).locked=false;e.m_rippleEditing=false;
    check(e.applyClipWindow(owner,1000,2600) && at(next).startMs==2500,"turning ripple off keeps later clips fixed");
    reset();const int v=add(LayerType::Video,0,1000,7),a=add(LayerType::Audio,1000,2000,7),v2=add(LayerType::Video,1000,2000,7);
    check(e.editorialLane(v)==std::vector<int>{v} && e.applyClipWindow(v,0,1200) && at(a).startMs==1000 && at(v2).startMs==1000,"audio/video domains and separated track blocks never share ripple edits");
    const auto layout=e.timelineLayout(28,17);bool separate=true;
    for(size_t i=1;i<layout.rows.size();++i)separate=separate&&layout.rows[i].offset!=layout.rows[i-1].offset;
    check(separate,"timeline rows also separate audio/video with the same stored track number");
    reset();const int p=add(LayerType::Group,0,10000,-1);at(p).groupCollapsed=true;
    const int c1=add(LayerType::Video,1000,2000,1,p),c2=add(LayerType::Video,2000,3000,1,p);
    check(e.applyClipWindow(c1,1000,2300) && at(c2).startMs==2300,"collapsed parent does not change physical ripple lane membership");
    at(p).locked=true;const auto parentLocked=e.serializeDocumentText();
    check(!e.applyClipWindow(c1,1000,2500) && e.serializeDocumentText()==parentLocked,"parent lock protects ripple children");
    at(p).locked=false;at(p).endMs=3200;const auto bounded=e.serializeDocumentText();
    check(!e.applyClipWindow(c1,1000,2700) && e.serializeDocumentText()==bounded,"suffix overflow beyond its parent window cancels the entire trim");
    reset();const int head=add(LayerType::Video,0,1000,1),group=add(LayerType::Group,1000,3000,1);
    at(group).compound=true;const int child=add(LayerType::Video,1200,2800,-1,group);at(child).locked=true;
    const auto groupLocked=e.serializeDocumentText();
    check(!e.applyClipWindow(head,0,1300) && e.serializeDocumentText()==groupLocked,"locked compound descendant protects a ripple suffix");
    at(child).locked=false;
    check(e.applyClipWindow(head,0,1300) && at(group).startMs==1300 && at(child).startMs==1500,"ripple moves compound and descendants by the same delta once");
    at(group).startMs=2000;at(group).endMs=2500;
    check(e.slipMediaClip(child,100) && at(child).startMs==1500 && at(child).endMs==3100,"slip preserves hidden child windows when the parent compound is trimmed");
    reset();const int source=add(LayerType::Video,0,2000,1),target=add(LayerType::Video,1500,3000,2);
    at(target).transition.type=1;at(target).transition.sourceId=source;e.m_rippleEditing=false;
    const auto transition=e.serializeDocumentText();
    check(!e.applyClipWindow(source,0,1400) && e.serializeDocumentText()==transition,"trim cannot silently break a transition on another track");
    at(target).transition.type=0;at(target).mask.mode=1;at(target).mask.sourceId=source;const auto mask=e.serializeDocumentText();
    check(!e.deleteEditorialClip(source) && e.serializeDocumentText()==mask,"deleting a mask source requires unlinking the remaining target");
    reset();const int left=add(LayerType::Video,1000,2000,3),right=add(LayerType::Video,2000,4000,3),later=add(LayerType::Video,5000,6000,3);
    at(left).fadeOutMs=300;at(right).fadeInMs=200;at(right).tracks[int(LayerProperty::X)].keys={{2000,1,1},{4000,4,0}};
    e.resetHistory();const auto cut=e.serializeDocumentText();
    check(e.rollNeighbor(left,false)==right && e.rollNeighbor(right,true)==left,"roll finds a unique touching neighbor on the physical track");
    check(e.rollMediaCut(left,right,2300) && at(left).startMs==1000 && at(right).endMs==4000 && at(later).startMs==5000,"roll changes only the shared cut and preserves all outer/suffix edges");
    check(at(left).endMs==2300 && at(right).startMs==2300 && at(right).audioSourceMs==1300 && at(right).tracks[int(LayerProperty::X)].keys[0].atMs==2000,"roll preserves source alignment and complete hidden curves");
    const auto rolled=e.serializeDocumentText();e.undo();check(e.serializeDocumentText()==cut,"roll undoes both neighbors together");e.redo();check(e.serializeDocumentText()==rolled,"roll redoes both neighbors together");
    at(right).locked=true;const auto lockRoll=e.serializeDocumentText();
    check(!e.rollMediaCut(left,right,2200) && e.serializeDocumentText()==lockRoll,"roll cancels atomically when either neighbor is locked");
    at(right).locked=false;at(left).videoDurationMs=2300;at(left).audioSourceMs=1000;const auto exhausted=e.serializeDocumentText();
    check(!e.rollMediaCut(left,right,2800) && e.serializeDocumentText()==exhausted,"roll validates source headroom before either boundary changes");
    at(right).startMs=2400;check(e.rollNeighbor(left,false)<0,"roll does not jump across a timeline gap");
    reset();const int slip=add(LayerType::Video,1000,3000,0);at(slip).videoDurationMs=5000;
    at(slip).tracks[int(LayerProperty::Opacity)].keys={{1000,.5f,1},{3000,1,0}};at(slip).effects={e.makeEffect(EffectType::Bloom,1000,3000)};
    e.resetHistory();const auto slipBefore=e.serializeDocumentText();
    check(e.slipMediaClip(slip,500) && at(slip).audioSourceMs==1500 && at(slip).startMs==1000 && at(slip).endMs==3000 &&
          at(slip).effects[0].startMs==1000 && at(slip).tracks[int(LayerProperty::Opacity)].keys[0].atMs==1000,"slip changes source and embedded-audio offset without moving clip, effects or keys");
    e.undo();check(e.serializeDocumentText()==slipBefore,"slip has an exact undo");e.redo();const auto slipped=e.serializeDocumentText();
    check(!e.slipMediaClip(slip,9000) && !e.slipMediaClip(slip,-9000) && e.serializeDocumentText()==slipped,"slip refuses both ends of unavailable source atomically");
    at(slip).locked=true;check(!e.slipMediaClip(slip,100),"slip respects the clip lock");at(slip).locked=false;
    at(slip).videoTime.enabled=true;at(slip).videoTime.anchorMs=1000;at(slip).videoTime.sourceMs=1000;
    at(slip).videoTime.cues={{2000,1400,"cue"}};const double mapped=e.videoSourceTime(at(slip),2100);
    check(e.slipMediaClip(slip,100) && e.videoSourceTime(at(slip),2100)==mapped+100 && at(slip).videoTime.cues[0].atMs==2000,"retimed slip shifts source cues while preserving document timing");
    reset();const int sound=add(LayerType::Audio,1000,2000,0);e.m_editorSourceBounds[0]=4000;
    check(e.slipMediaClip(sound,500) && at(sound).audioSourceMs==1500,"normal audio clips support source slip");
    e.m_editorSourceBounds.clear();const auto unknown=e.serializeDocumentText();
    check(!e.slipMediaClip(sound,100) && e.serializeDocumentText()==unknown,"unknown media duration cannot extend source coverage");
    reset();const int d1=add(LayerType::Video,0,1000,1),d2=add(LayerType::Video,1000,2000,1),d3=add(LayerType::Video,2000,3000,1);
    e.m_multiLayers={d1,d2};e.resetHistory();const auto multiBefore=e.serializeDocumentText();
    check(e.deleteEditorialSelection() && e.m_layers.size()==1 && at(d3).startMs==0,"multi-clip ripple deletion closes selected spans as one transaction");
    e.undo();check(e.serializeDocumentText()==multiBefore,"multi-clip ripple deletion has a single undo");
    e.m_multiLayers={d1,d2};at(d3).locked=true;const auto multiLocked=e.serializeDocumentText();
    check(!e.deleteEditorialSelection() && e.serializeDocumentText()==multiLocked,"failed multi-clip ripple deletion leaves every selected clip intact");
    reset();e.m_audioTrackNames={"Test audio"};VisualizerHost host;host.trackDurationMs=[](int){return 5000.;};
    e.m_playheadMs=11900;e.resetHistory();const auto empty=e.serializeDocumentText();
    check(e.placeSourceRange(host,"audio-bank://0/Test",false,0,{1000,2500,5000}) && e.m_layers[0].startMs==11900 && e.m_layers[0].endMs==13400 && e.m_layers[0].audioSourceMs==1000 && e.m_durationMs>=13400,"source In/Out inserts exact duration at the cursor and extends the document");
    e.undo();check(e.serializeDocumentText()==empty,"source range placement undoes completely");e.redo();
    const auto placed=e.serializeDocumentText();
    check(!e.placeSourceRange(host,"",false,0,{2000,1000,5000}) && !e.placeSourceRange(host,"",false,7,{0,1000,5000}) && e.serializeDocumentText()==placed,"invalid source range or missing bank entry creates no partial clip");
    e.m_export.running=true;check(!e.placeSourceRange(host,"",false,0,{0,1000,5000}) && e.serializeDocumentText()==placed,"source insertion is disabled during export");e.m_export.running=false;
    reset();const int compound=add(LayerType::Group,0,5000,-1);at(compound).compound=true;at(compound).audioGroup=false;e.m_compoundScope=compound;e.m_audioTrackNames={"Test audio"};
    const auto wrongDomain=e.serializeDocumentText();
    check(!e.placeSourceRange(host,"",false,0,{0,1000,5000}) && e.serializeDocumentText()==wrongDomain,"source insertion cannot mix audio into a video compound");
    at(compound).audioGroup=true;e.m_playheadMs=4500;const auto shortParent=e.serializeDocumentText();
    check(!e.placeSourceRange(host,"",false,0,{0,1000,5000}) && e.serializeDocumentText()==shortParent,"source range that exceeds compound bounds is rejected without truncation");
    if(report)*report=log;return failures;
}

int VisualizerEditor::preciseEditingRenderCheck(VisualizerHost& host,GlRenderer& renderer,const std::filesystem::path& dir){
    int failures=0;const auto check=[&](bool ok,const char* name){std::printf("%s: %s\n",ok?"OK":"FAIL",name);failures+=!ok;};
    const auto source=std::filesystem::absolute(dir/"retime-source.mp4");
    VisualizerEditor e;e.resetProject(4000,false);e.m_fitDurationToContent=false;e.m_canvasWidth=96;e.m_canvasHeight=64;
    e.m_playheadMs=500;e.resetHistory();
    check(e.placeSourceRange(host,source.u8string(),true,-1,{500,1500,2000}),"native video source selection places only its In/Out interval");
    if(e.m_layers.empty())return failures+1;
    const int id=e.m_layers[0].id;
    check(e.m_layers[0].videoDurationMs==2000 && e.m_layers[0].audioSourceMs==500,"source insertion stores complete physical duration and matching embedded audio offset");
    const auto frame=[&](float time,std::vector<unsigned char>& pixels){return e.syncVideoLayersAt(host,time,false,true)&&e.renderFrameRgba(host,time,96,64,pixels);};
    std::vector<unsigned char> first,slipped,restored;
    check(frame(600,first),"native inserted source decodes at its selected offset");
    const int oldRed=first.empty()?0:first[(32*96+48)*4];
    check(e.slipMediaClip(id,200)&&frame(600,slipped)&&!slipped.empty()&&slipped[(32*96+48)*4]>oldRed+8,"native slip changes the decoded source frame while paused");
    e.undo();check(frame(600,restored)&&restored==first,"undo restores the exact source frame after slip");
    const auto doc=e.serializeDocumentText();VisualizerEditor reopened;
    check(reopened.applyDocumentText(doc)&&reopened.m_layers[0].audioSourceMs==500,"source In/Out persists through project reopening");
    reopened.m_export.format=ExportFormat::Mp4;reopened.m_export.folder=dir;reopened.m_export.baseName="source-range-export";
    reopened.m_export.width=96;reopened.m_export.height=64;reopened.m_export.fps=60;reopened.m_export.fromMs=500;reopened.m_export.toMs=900;
    reopened.beginExport(host);check(reopened.m_export.running,"selected source range export starts at 60 fps");
    for(int tick=0;tick<3000 && reopened.m_export.running;++tick){reopened.stepExport(host);SDL_Delay(1);}
    check(!reopened.m_export.running && reopened.m_exportResult.ok,"selected source range export completes");
    TimelineVideoReader exported;std::string exportError;
    if(exported.open(dir/"source-range-export.mp4",exportError)){
        for(double time:{0.,200.,383.333}){TimelineVideoFrame f;const int expected=20+int(std::floor((500+time)*30/1000.+.001))*3;
            check(exported.frameAt(time,f,exportError)&&std::abs(int(f.bgra[(32*96+48)*4+2])-expected)<9,"decoded selected-range export matches source offset at beginning, middle and final frame");}
    }else check(false,"selected source export opens for decoded verification");
    reopened.releaseLayerResources(&renderer);
    // The real source monitor must leave the main document, playhead and mixer alone.
    int transport=0;auto isolated=host;isolated.seek=[&](double){++transport;};isolated.togglePlay=[&]{++transport;};isolated.setTrackGain=[&](int,float){++transport;};
    e.m_mediaPreviewSource=source.u8string();e.m_mediaPreviewVideo=true;
    for(int mode=0;mode<2;++mode){
        setUiLanguage(mode?UiLanguage::English:UiLanguage::Spanish);
        for(int tick=0;tick<30;++tick){
            auto& io=ImGui::GetIO();io.DisplaySize={1200,900};io.DeltaTime=1.f/60;io.AddMousePosEvent(-100,-100);
            ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::SetNextWindowPos({10,10},ImGuiCond_Always);ImGui::SetNextWindowSize({800,860},ImGuiCond_Always);
            e.drawMediaSourcePreview(isolated);ImGui::Render();renderer.beginFrame(1200,900,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if(tick==29)check(renderer.screenshot((dir/(mode?"source-range-english.png":"monitor-origen-rango.png")).u8string(),1200,900),"native source In/Out controls captured in both languages");
            SDL_Delay(3);
        }
    }
    check(transport==0 && e.m_playheadMs==500 && e.serializeDocumentText()==doc,"paused source monitor has independent clock and never changes main transport or document");
    e.releaseMediaBrowser(&renderer);
    // Exercise commit and Escape through actual ImGui input frames.
    e.selectLayer(e.layerIndexById(id));e.resetHistory();const auto gestureBefore=e.serializeDocumentText();
    for(int tick=0;tick<4;++tick){
        auto& io=ImGui::GetIO();io.DisplaySize={1200,900};io.DeltaTime=1.f/60;
        if(tick==0)io.AddMouseButtonEvent(0,true);if(tick==2)io.AddKeyEvent(ImGuiKey_Escape,true);if(tick==3){io.AddMouseButtonEvent(0,false);io.AddKeyEvent(ImGuiKey_Escape,false);}
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
        if(tick==0){e.beginEditorialGesture(id,Tool::Slip,TimeEdit::None,100);e.slipMediaClip(id,100,false);}else e.finishEditorialGesture();
        ImGui::EndFrame();
    }
    check(e.serializeDocumentText()==gestureBefore && e.m_editorialGesture.owner<0 && e.m_undoStack.empty(),"Escape cancels an entire source slip gesture without adding history");
    VisualizerEditor timeline;timeline.resetProject(8000,false);timeline.m_fitDurationToContent=false;
    timeline.m_timelineZoom=1;timeline.m_snapToGrid=false;timeline.m_rippleEditing=true;
    for(int n=0;n<2;++n){Layer l;l.id=timeline.m_nextId++;l.type=LayerType::Video;l.name=n?"B / Source range":"A / Source range";
        l.source=source.u8string();l.track=0;l.startMs=n?2000:1000;l.endMs=n?4000:2000;l.audioSourceMs=1000;l.videoDurationMs=10000;timeline.m_layers.push_back(l);}
    timeline.selectLayer(0);timeline.resetHistory();ImVec2 grid{};
    const auto timelineFrame=[&](float x,float y,bool down,bool escape=false){
        auto& io=ImGui::GetIO();io.DisplaySize={1200,900};io.DeltaTime=1.f/60;io.AddMousePosEvent(x,y);io.AddMouseButtonEvent(0,down);io.AddKeyEvent(ImGuiKey_Escape,escape);
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::SetNextWindowPos({10,10},ImGuiCond_Always);ImGui::SetNextWindowSize({1180,650},ImGuiCond_Always);
        ImGui::Begin("Precise editing / timeline",nullptr,ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize);
        timeline.drawTimeline(isolated);ImGui::End();
        for(auto* w:ImGui::GetCurrentContext()->Windows)if(w->ParentWindow && std::strstr(w->Name,"##visualizer-timeline-scroll") && std::strstr(w->ParentWindow->Name,"Precise editing / timeline"))grid=w->DC.CursorStartPos;
        ImGui::Render();renderer.beginFrame(1200,900,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    };
    timelineFrame(-100,-100,false);timelineFrame(-100,-100,false);
    const float y=grid.y+26+4*28+17,slipX=grid.x+170+127.5f;
    timeline.m_tool=Tool::Slip;const auto beforeTimelineSlip=timeline.serializeDocumentText();
    timelineFrame(slipX,y,false);timelineFrame(slipX,y,true);timelineFrame(slipX+17,y,true);timelineFrame(slipX+17,y,false);
    check(std::abs(timeline.m_layers[0].audioSourceMs-1200)<1 && timeline.m_layers[0].startMs==1000 && timeline.m_undoStack.size()==1,"actual timeline Slip drag changes source by pointer delta and records one undo");
    timeline.undo();check(timeline.serializeDocumentText()==beforeTimelineSlip,"actual timeline Slip undo restores the document");
    timeline.m_tool=Tool::Roll;const float cutX=grid.x+170+170;
    timelineFrame(cutX-2,y,false);timelineFrame(cutX-2,y,true);timelineFrame(cutX+15,y,true);timelineFrame(cutX+15,y,false);
    check(std::abs(timeline.m_layers[0].endMs-2200)<1 && std::abs(timeline.m_layers[1].startMs-2200)<1 && timeline.m_layers[1].endMs==4000 && timeline.m_undoStack.size()==1,"actual timeline Roll drag edits both touching boundaries as one step");
    timeline.undo();timeline.m_tool=Tool::Select;
    // Pick just inside the first clip edge, avoiding the adjacent clip body.
    timelineFrame(cutX-2,y,false);timelineFrame(cutX-2,y,true);timelineFrame(cutX+15,y,true);timelineFrame(cutX+15,y,false);
    check(std::abs(timeline.m_layers[0].endMs-2176.47f)<2 && std::abs(timeline.m_layers[1].startMs-timeline.m_layers[0].endMs)<1 && timeline.m_undoStack.size()==1,"actual edge trim invokes ripple while preserving a single complete undo");
    timeline.undo();timeline.m_tool=Tool::Slip;const auto beforeCancel=timeline.serializeDocumentText();
    timelineFrame(slipX,y,false);timelineFrame(slipX,y,true);timelineFrame(slipX+17,y,true);timelineFrame(slipX+17,y,true,true);timelineFrame(slipX+17,y,false);
    check(timeline.serializeDocumentText()==beforeCancel && timeline.m_editorialGesture.owner<0 && timeline.m_undoStack.empty(),"actual timeline drag Escape restores all edits and creates no undo step");
    for(int mode=0;mode<2;++mode){
        if(mode)timeline.requestRollDialog(timeline.m_layers[0].id);else timeline.requestSlipDialog(timeline.m_layers[0].id);
        for(int tick=0;tick<3;++tick){
            auto& io=ImGui::GetIO();io.DisplaySize={1200,900};io.DeltaTime=1.f/60;io.AddMousePosEvent(-100,-100);
            ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::SetNextWindowPos({10,10},ImGuiCond_Always);ImGui::SetNextWindowSize({1180,650},ImGuiCond_Always);
            ImGui::Begin("Precise editing / timeline");timeline.drawTimeline(isolated);timeline.drawPreciseEditDialog();ImGui::End();ImGui::Render();
            renderer.beginFrame(1200,900,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if(tick==2)check(renderer.screenshot((dir/(mode?"roll-controls.png":"slip-controls.png")).u8string(),1200,900),"native precise editing dialog captured");
        }
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::ClosePopupToLevel(0,true);ImGui::EndFrame();
    }
    timeline.releaseLayerResources(&renderer);
    e.m_audioTrackNames={"Test / Audio source"};e.m_mediaPreviewSource="audio-bank://0/Test";e.m_mediaPreviewAudio=0;e.m_mediaPreviewVideo=false;
    isolated.trackDurationMs=[](int){return 5000.;};isolated.trackWaveformPeaks=[](size_t n,int){std::vector<float> p(n);for(size_t i=0;i<n;++i)p[i]=float(.2+.6*std::abs(std::sin(i*.13)));return p;};
    setUiLanguage(UiLanguage::Spanish);
    for(int tick=0;tick<3;++tick){
        auto& io=ImGui::GetIO();io.DisplaySize={1200,900};io.DeltaTime=1.f/60;
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::SetNextWindowPos({10,10},ImGuiCond_Always);ImGui::SetNextWindowSize({800,650},ImGuiCond_Always);
        e.drawMediaSourcePreview(isolated);ImGui::Render();renderer.beginFrame(1200,900,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if(tick==2)check(renderer.screenshot((dir/"monitor-origen-audio.png").u8string(),1200,900),"native audio source range and waveform captured");
    }
    e.releaseLayerResources(&renderer);return failures;
}
}
