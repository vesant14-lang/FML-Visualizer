#pragma once
namespace fml {
int VisualizerEditor::compoundSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* name){log+=(ok ? "PASS: " : "FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    resetProject(10000,false);addText();addText();
    const int a=m_layers[0].id,b=m_layers[1].id;
    m_layers[0].startMs=1000;m_layers[0].endMs=7000;
    m_layers[1].startMs=2000;m_layers[1].endMs=8000;
    m_layers[0].tracks[int(LayerProperty::X)].keys={{1000,100,0},{7000,500,1}};
    m_layers[0].effects={makeEffect(EffectType::Bloom,1000,7000)};
    m_layers[0].effects[0].keys={{EffectProperty::Amount,1000,0,0},{EffectProperty::Amount,7000,1,0}};
    resetHistory();const auto before=serializeDocumentText();
    check(applyGroupMove({a,b},-1,true,"  Title composition  ",true),"create compound from adjacent siblings");
    int group=m_layers[m_selected].id;
    check(m_layers[m_selected].compound && m_layers[m_selected].name=="Title composition" &&
        m_layers[m_selected].startMs==1000 && m_layers[m_selected].endMs==8000,"compound name and exact content range");
    check(timelineLayout(40,18).rows.size()==1,"closed compound is one timeline row");
    check(!compoundScopeContains(a) && compoundScopeContains(group),"closed contents cannot leak into timeline or layer search");
    undo();check(serializeDocumentText()==before,"creation is one undo transaction");redo();
    check(layerIndexById(group)>=0 && m_layers[layerIndexById(group)].compound,"redo restores compound identity");
    const auto packed=serializeDocumentText();
    check(nlohmann::json::parse(packed)["version"]==4,"compound files use v4 to prevent downgrade loss");
    check(applyDocumentText(packed) && serializeDocumentText()==packed,"nested composition saves and reloads without loss");
    openCompound(group);
    check(compoundScope()==group && timelineLayout(40,18).rows.size()==2 && compoundScopeContains(a) && !compoundScopeContains(group),"editing isolates content rows while keeping document timing");
    const std::vector<CanvasHit> hitTest={{layerIndexById(a),{0,0},{10,10},{5,5}},{layerIndexById(group),{0,0},{10,10},{5,5}}};
    check(pickCanvasLayer(hitTest,{5,5},false)==layerIndexById(a),"canvas picks internal objects in compound editing scope");
    resetHistory();renameLayer(a,"Edited inside");undo();check(compoundScope()==group,"undo inside compound retains editing scope");redo();
    leaveCompound();check(compoundScope()<0 && m_layers[m_selected].id==group,"back selects the parent container");
    auto& parent=m_layers[layerIndexById(group)];parent.startMs+=500;parent.endMs+=500;shiftLayerContent(parent,500);
    check(m_layers[layerIndexById(a)].startMs==1500 && m_layers[layerIndexById(a)].tracks[int(LayerProperty::X)].keys[0].atMs==1500 &&
        m_layers[layerIndexById(a)].effects[0].startMs==1500 && m_layers[layerIndexById(a)].effects[0].keys[0].atMs==1500,"move carries clips, property keys and effects once");
    selectLayer(layerIndexById(group));trimSelectedTo(3000,true);trimSelectedTo(6500,false);
    check(m_layers[layerIndexById(a)].startMs==1500 && m_layers[layerIndexById(a)].endMs==7500,"container trim keeps hidden source content");
    check(fitCompoundContents(group) && m_layers[layerIndexById(group)].startMs==1500 && m_layers[layerIndexById(group)].endMs==8500,"fit restores full content window without moving media");
    m_layers[layerIndexById(group)].endMs=4000;check(contentEndMs()==4000,"hidden child tails do not lengthen the document");fitCompoundContents(group);
    duplicateGroup(group);const int duplicate=m_layers[m_selected].id;
    check(duplicate!=group && m_layers[m_selected].compound && m_layers.size()==6,"duplicate copies complete independent subtree");
    m_rippleEditing=true;m_layers[layerIndexById(duplicate)].startMs=9000;m_layers[layerIndexById(duplicate)].endMs=10000;
    const float childBefore=m_layers[layerIndexById(a)].startMs;
    m_layers[layerIndexById(group)].track=m_layers[layerIndexById(duplicate)].track=200;
    const float originalEnd=m_layers[layerIndexById(group)].endMs;
    check(applyClipWindow(group,m_layers[layerIndexById(group)].startMs,originalEnd+100),"compound ripple uses the shared editorial track");m_rippleEditing=false;
    check(m_layers[layerIndexById(a)].startMs==childBefore && m_layers[layerIndexById(duplicate)].startMs==9100,"ripple moves sibling containers without touching the trimmed container contents");
    applyClipWindow(group,m_layers[layerIndexById(group)].startMs,originalEnd);
    int copied=-1;for(const auto& l:m_layers) if(l.parentGroupId==duplicate && !l.effects.empty()) copied=l.id;
    check(copied>=0 && m_layers[layerIndexById(copied)].effects[0].id!=m_layers[layerIndexById(a)].effects[0].id,"duplicate has independent effect identities");
    openCompound(group);m_playheadMs=4000;addText();const int added=m_layers[m_selected].id;
    check(m_layers[m_selected].parentGroupId==group && m_layers[m_selected].endMs<=8500,"new visual layer enters open compound");
    const size_t size=m_layers.size();addAudioTrack(0,"wrong domain");check(m_layers.size()==size,"video compound rejects audio insertion");
    check(applyGroupMove({added},group,true,"Inner",true),"compound supports nested compounds");const int inner=m_layers[m_selected].id;
    openCompound(inner);leaveCompound();check(compoundScope()==group && m_layers[m_selected].id==inner,"back traverses nested compound scope");
    openCompound(inner);leaveCompound(true);check(compoundScope()<0 && m_layers[m_selected].id==group,"main timeline returns to visible outermost compound");
    openCompound(inner);removeGroup(group);check(compoundScope()<0,"deleted editing scope cannot leave stale hidden view");
    resetProject(10000,false);addText();addText();addText();const int x=m_layers[0].id,y=m_layers[1].id,z=m_layers[2].id;
    auto unchanged=serializeDocumentText();
    check(!applyGroupMove({x,z},-1,true,"",true) && serializeDocumentText()==unchanged,"nonadjacent layers rejected without changing compositing order");
    m_layers[1].locked=true;unchanged=serializeDocumentText();
    check(!applyGroupMove({x,y},-1,true,"",true) && serializeDocumentText()==unchanged,"locked source rejects creation atomically");
    m_layers[1].locked=false;applyGroupMove({x},-1,true,"Existing group");const int other=m_layers[m_selected].id;
    unchanged=serializeDocumentText();check(!applyGroupMove({x,y},-1,true,"",true) && serializeDocumentText()==unchanged,"different parents rejected atomically");
    convertCompound(other,true);check(m_layers[layerIndexById(other)].compound,"existing group converts to compound");
    convertCompound(other,false);check(!m_layers[layerIndexById(other)].compound && m_layers[layerIndexById(x)].parentGroupId==other,"conversion back preserves container and children");
    resetProject(10000,false);addAudioTrack(0,"Audio A");addAudioTrack(1,"Audio B");
    const int audioA=m_layers[0].id,audioB=m_layers[1].id;m_layers[0].volume=.8f;
    check(applyGroupMove({audioA,audioB},-1,true,"",true),"create independent audio compound");group=m_layers[m_selected].id;
    m_layers[m_selected].volume=.5f;
    check(m_layers[m_selected].audioGroup && std::abs(audioTrackGainAt(0,500)-.4f)<.0001f,"compound volume reaches real audio gain");
    m_layers[m_selected].startMs=1000;check(audioTrackGainAt(0,500)==0,"audio compound trim gates child audio");
    m_layers[m_selected].startMs=0;openCompound(group);const auto audioCount=m_layers.size();addText();
    check(m_layers.size()==audioCount,"audio compound rejects visual insertion");
    leaveCompound();addText();const int visual=m_layers[m_selected].id;unchanged=serializeDocumentText();
    check(!applyGroupMove({group,visual},-1,true,"",true) && serializeDocumentText()==unchanged,"mixed audio/video compound is rejected");
    resetProject(10000,false);addText();int deepest=m_layers[0].id;
    for(int d=0;d<4;++d){check(applyGroupMove({deepest},-1,true,"Nested",true),"nesting level within limit");deepest=m_layers[m_selected].id;}
    unchanged=serializeDocumentText();check(!applyGroupMove({deepest},-1,true,"Too deep",true) && serializeDocumentText()==unchanged,"fifth level is rejected atomically");
    resetProject(10000,false);Layer video;video.id=m_nextId++;video.type=LayerType::Video;video.startMs=1000;video.endMs=8000;video.audioSourceMs=300;
    const int media=video.id;m_layers.push_back(video);applyGroupMove({media},-1,true,"Video timing",true);group=m_layers[m_selected].id;
    trimSelectedTo(2000,true);auto& moved=m_layers[layerIndexById(group)];moved.startMs-=2000;moved.endMs-=2000;shiftLayerContent(moved,-2000);
    const auto& source=m_layers[layerIndexById(media)];check(source.startMs==-1000 && source.audioSourceMs==300 && 100-source.startMs+source.audioSourceMs==1400,"moving a trimmed compound retains video/audio source offsets, including hidden negative times");
    const auto negative=serializeDocumentText();check(applyDocumentText(negative) && serializeDocumentText()==negative,"hidden source times survive save/reload");
    if(report)*report=log;return failures;
}

int VisualizerEditor::compoundRenderCheck(VisualizerHost& host,GlRenderer& renderer,const std::filesystem::path& dir) {
    int failures=0;
    const auto check=[&](bool ok,const char* name){std::printf("%s: %s\n",ok ? "OK" : "FAIL",name);failures+=!ok;};
    const auto close=[](const auto& a,const auto& b){if(a.empty() || a.size()!=b.size())return false;for(size_t i=0;i<a.size();++i)if(std::abs(int(a[i])-int(b[i]))>2)return false;return true;};
    VisualizerEditor demo;demo.resetProject(10000,false);demo.m_canvasWidth=640;demo.m_canvasHeight=360;demo.m_orderedEffects=true;
    demo.m_defaultFont="C:/Windows/Fonts/segoeui.ttf";demo.addGradient();demo.addText();demo.addText();
    demo.m_layers[0].name="Background";demo.m_layers[0].color={{.025f,.035f,.09f,1}};demo.m_layers[0].gradientColor={{.16f,.04f,.2f,1}};
    demo.m_layers[1].text="COMPOUND";demo.m_layers[1].name="Main title";demo.m_layers[1].fontSize=54;demo.m_layers[1].x=320;demo.m_layers[1].y=155;
    demo.m_layers[2].text="EDITABLE / NESTED";demo.m_layers[2].name="Subtitle";demo.m_layers[2].fontSize=22;demo.m_layers[2].x=320;demo.m_layers[2].y=215;
    for(auto& l:demo.m_layers){l.startMs=1000;l.endMs=9000;}
    demo.m_layers[0].startMs=0;demo.m_layers[0].endMs=10000;
    std::vector<unsigned char> baseline,packed,hidden,restored,shifted,lit;
    check(demo.renderFrameRgba(host,2500,640,360,baseline),"compound baseline render");
    check(demo.applyGroupMove({demo.m_layers[1].id,demo.m_layers[2].id},-1,true,"Title composition",true),"GPU scene compound creation");
    const int group=demo.m_layers[demo.m_selected].id;
    check(demo.renderFrameRgba(host,2500,640,360,packed) && close(baseline,packed),"neutral compound preserves composited pixels");
    demo.trimSelectedTo(3000,true);
    check(demo.renderFrameRgba(host,2500,640,360,hidden) && hidden!=packed,"compound trim hides content at render time");
    demo.fitCompoundContents(group);
    check(demo.renderFrameRgba(host,2500,640,360,restored) && close(packed,restored),"untrim restores exact source composition");
    auto& container=demo.m_layers[demo.layerIndexById(group)];container.startMs+=500;container.endMs+=500;demo.shiftLayerContent(container,500);
    check(demo.renderFrameRgba(host,3000,640,360,shifted) && close(packed,shifted),"moved compound renders the same relative frame");
    auto bloom=demo.makeEffect(EffectType::Bloom,1500,9500);bloom.audioBand=EffectAudioBand::Off;bloom.beatSync=false;
    demo.m_layers[demo.layerIndexById(group)].effects={bloom};
    check(demo.renderFrameRgba(host,3000,640,360,lit) && lit!=shifted,"effects on compound process nested content");
    const auto saved=demo.serializeDocumentText();check(demo.applyDocumentText(saved) && demo.renderFrameRgba(host,3000,640,360,restored) && close(lit,restored),"compound save/reload retains GPU result");
    demo.openCompound(group);check(demo.renderFrameRgba(host,3000,640,360,restored) && close(lit,restored),"editing scope does not change export composition");demo.leaveCompound();
    std::ofstream(dir/"compound-example.fmlviz")<<demo.serializeDocumentText();
    auto source=host;source.positionMs=[] {return 3000.;};source.durationMs=[] {return 10000.;};source.playing=[] {return false;};
    demo.m_open=demo.m_loaded=demo.m_hasActiveDocument=true;demo.m_welcomeVisible=false;demo.m_resourceReviewOpen=false;
    demo.m_audioAttempted=true;demo.m_advancedIntroSeen=true;demo.m_transportRestart=false;demo.m_playheadMs=3000;demo.m_fitDurationToContent=false;
    demo.m_documentName="Compound clips / demo";demo.m_timelineZoom=1;demo.selectLayer(demo.layerIndexById(group));
    for(int state=0;state<2;++state) {
        if(state)demo.openCompound(group);
        for(int frame=0;frame<4;++frame) {
            auto& io=ImGui::GetIO();io.DisplaySize={1600,1000};io.DeltaTime=1.f/60;io.AddMousePosEvent(-100,-100);
            ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();demo.draw(source);ImGui::Render();
            renderer.beginFrame(1600,1000,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if(frame==3) check(renderer.screenshot((dir/(state ? "compound-contents.png" : "compound-timeline.png")).u8string(),1600,1000),"compound UI screenshot");
        }
    }
    // Exact pixels at, before and after a cut, including a nonlinear curve,
    // a long fade and a temporal effect on the container.
    auto& animated=demo.m_layers[demo.layerIndexById(group)];
    animated.fadeInMs=6000;animated.fadeOutMs=1800;
    animated.tracks[int(LayerProperty::Rotation)].keys={{1500,-4,8,{{.2f,.1f,.8f,.9f}}},{9500,7,0}};
    auto pulse=demo.makeEffect(EffectType::Pulse,1500,9500);pulse.audioBand=EffectAudioBand::Off;pulse.amount=.04f;
    animated.effects.push_back(pulse);
    const float cutTimes[]={2000,4999,5000,5001,8000};std::vector<std::vector<unsigned char>> cutBefore(5);
    for(int i=0;i<5;++i)check(demo.renderFrameRgba(host,cutTimes[i],640,360,cutBefore[i]),"pre-cut compound frame");
    check(demo.splitCompoundAt(demo.layerIndexById(group),5000),"GPU split whole compound");
    for(int i=0;i<5;++i)check(demo.renderFrameRgba(host,cutTimes[i],640,360,restored) && close(restored,cutBefore[i]),"compound split preserves exact rendered curve/fade/effect frame");
    std::ofstream(dir/"compound-split-example.fmlviz")<<demo.serializeDocumentText();
    demo.releaseLayerResources(&renderer);
    {
        VisualizerEditor routed;routed.resetProject(10000,false);routed.m_canvasWidth=640;routed.m_canvasHeight=360;
        routed.addAudioTrack(0,"Low / Bajo.wav");const int a=routed.m_layers.back().id;
        routed.addAudioTrack(1,"High / Agudo.wav");const int b=routed.m_layers.back().id;
        routed.addGradient();routed.addSpectrum(1);const int spec=routed.m_layers.back().id;
        auto& spectrum=routed.m_layers.back();spectrum.x=320;spectrum.y=180;spectrum.spectrumSourceIds={{a,b}};
        spectrum.spectrumTilt=0;spectrum.spectrumSensitivity=4;spectrum.spectrumSmoothing=.5f;
        spectrum.spectrumSourceMode=2;spectrum.spectrumStyle=SpectrumStyle::Radial;
        for(auto& l:routed.m_layers){l.startMs=0;l.endMs=10000;}
        auto music=host;music.positionMs=[]{return 2500.;};music.durationMs=[]{return 10000.;};music.playing=[]{return false;};
        music.audioTracks=[]{return std::vector<std::string>{"Low / Bajo.wav","High / Agudo.wav"};};
        music.audioSampleRate=[]{return 48000;};music.audioChannels=[]{return 2;};
        music.renderAudioMix=[](double ms,size_t n,const auto& gains,const auto&,std::vector<short>& out) {
            out.resize(n*2);for(size_t i=0;i<n;++i) {
                const double t=ms*.001+double(i)/48000;
                const double value=.35*std::sin(t*220*6.283185307179586)*gains[0]+.25*std::sin(t*2000*6.283185307179586)*gains[1];
                out[i*2]=out[i*2+1]=short(std::clamp(value,-1.,1.)*32767);
            }return n;
        };
        routed.m_audioTrackNames=music.audioTracks();std::vector<unsigned char> one,two,master,again;
        auto& s=routed.m_layers[routed.layerIndexById(spec)];s.spectrumSourceMode=1;
        check(routed.renderFrameRgba(music,2500,640,360,one),"GPU single-source radial spectrum");s.spectrumSourceMode=2;
        check(routed.renderFrameRgba(music,2500,640,360,two) && two!=one,"GPU second source changes radial spectrum");s.spectrumSourceMode=0;
        check(routed.renderFrameRgba(music,2500,640,360,master) && close(master,two),"GPU two-source spectrum equals the same master PCM");
        s.spectrumSourceMode=2;const auto routingDoc=routed.serializeDocumentText();
        check(routed.applyDocumentText(routingDoc),"GPU routing document reload");routed.m_audioTrackNames=music.audioTracks();
        check(routed.renderFrameRgba(music,2500,640,360,again) && close(again,two),"GPU routing is independent of reload/playback state");
        routed.m_open=routed.m_loaded=routed.m_hasActiveDocument=true;routed.m_welcomeVisible=false;
        routed.m_resourceReviewOpen=false;routed.m_audioAttempted=true;routed.m_advancedIntroSeen=true;
        routed.m_transportRestart=false;routed.m_playheadMs=2500;routed.m_fitDurationToContent=false;
        routed.m_documentName="Audio sources / fuentes de audio";routed.m_timelineZoom=1;routed.selectLayer(routed.layerIndexById(spec));routed.m_inspectorTab=5;
        for(int mode=1;mode<=2;++mode) {
            routed.m_layers[routed.layerIndexById(spec)].spectrumSourceMode=mode;
            for(int frame=0;frame<4;++frame) {
                auto& io=ImGui::GetIO();io.DisplaySize={1600,1000};io.DeltaTime=1.f/60;io.AddMousePosEvent(-100,-100);
                ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();routed.draw(music);ImGui::Render();
                renderer.beginFrame(1600,1000,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
                if(frame==3)check(renderer.screenshot((dir/(mode==1 ? "spectrum-one-source.png" : "spectrum-two-sources.png")).u8string(),1600,1000),"audio source UI screenshot");
            }
        }
        routed.releaseLayerResources(&renderer);
    }
    return failures;
}
}
