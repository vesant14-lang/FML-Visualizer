#pragma once
#include "../fml_core/VisualClipMotionIO.hpp"
namespace fml {
int VisualizerEditor::clipMotionSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* label){log+=(ok?"PASS: ":"FAIL: ")+std::string(label)+"\n";failures+=!ok;};
    const auto close=[](float a,float b){return std::abs(a-b)<.002f;};
    viz::ClipMotion c;c.phases[0]=viz::motionPreset(4,0);c.phases[0].durationMs=1000;c.phases[0].delayMs=200;
    c.phases[2]=viz::motionPreset(1,2);c.phases[2].durationMs=800;c.phases[2].delayMs=200;
    check(viz::motionWeights(c,1000,6000,1000)[0]==1,"entrance starts at its offset pose");
    check(close(viz::motionWeights(c,1000,6000,1700)[0],.5f),"entrance delay and easing are independent");
    check(viz::motionWeights(c,1000,6000,2200)[0]==0,"entrance returns to existing keyed pose");
    check(close(viz::motionWeights(c,1000,6000,5400)[2],.5f),"exit is anchored to the right edge");
    check(viz::motionWeights(c,1000,6000,5900)[2]==1,"exit has a final-pose hold");
    auto shortWindow=viz::motionWindow(c,0,300);
    check(close(shortWindow.inEnd,shortWindow.outStart) && shortWindow.scale<1,"short clips scale entrance and exit without overlap");
    c.phases[1]=viz::motionPreset(3,1);c.phases[1].durationMs=300;c.phases[1].holdMs=200;c.phases[1].restMs=300;
    check(viz::motionWeights(c,1000,6000,2600)[1]==1,"middle motion holds its peak");
    check(viz::motionWeights(c,1000,6000,3100)[1]==0,"middle motion has real dead time");
    check(viz::motionWeights(c,1000,6000,3450)[1]>0,"middle motion repeats deterministically");
    c.phases[1].repeat=false;check(viz::motionWeights(c,1000,6000,3450)[1]==0,"middle one-shot does not repeat");
    for(int curve=0;curve<5;++curve)check(viz::motionEase(0,curve)==0 && close(viz::motionEase(1,curve),1),"every phase curve preserves endpoints");
    auto malformed=viz::clipMotionJson(c);malformed["phases"][0]["durationMs"]=-50;malformed["phases"][0]["scale"]=nullptr;
    check(viz::loadClipMotion(malformed).phases[0].durationMs==1 && viz::loadClipMotion(malformed).phases[0].scale==1,"malformed motion numbers get finite bounds");
    resetProject(10000,false);addGradient();m_layers[0].clipMotion=c;
    const auto original=serializeDocumentText();check(nlohmann::json::parse(original)["version"]==8,"motion documents use version 8");
    check(applyDocumentText(original) && serializeDocumentText()==original,"all phases and independent FX survive roundtrip");
    const auto before=viz::motionWeights(m_layers[0].clipMotion,0,10000,3000);
    check(splitLayerAt(0,2500),"animated clip can be split");
    check(viz::motionWeights(m_layers[1].clipMotion,2500,10000,3000)==before,"split preserves the original motion envelope");
    shiftLayerContent(m_layers[1],2000);m_layers[1].startMs+=2000;m_layers[1].endMs+=2000;
    check(viz::motionWeights(m_layers[1].clipMotion,4500,12000,5000)==before,"moving a cut clip carries its frozen phase envelope");
    resetProject(10000,false);addGradient();addGradient();
    m_layers[0].endMs=4000;m_layers[1].startMs=4000;m_layers[1].endMs=8000;
    m_layers[1].transition.type=1;m_layers[1].transition.sourceId=m_layers[0].id;
    check(transitionError(m_layers[1])!=nullptr,"a butt edit is not silently treated as a dissolve");
    resetHistory();check(createTransitionOverlap(m_layers[1].id),"overlap action moves incoming clip");
    check(close(m_layers[1].startMs,3200) && transitionError(m_layers[1])==nullptr,"overlap is valid and bounded");
    undo();check(close(m_layers[1].startMs,4000),"overlap can be undone in one step");redo();
    check(!splitLayerAt(1,3500),"split within a linked overlap is explicitly rejected");
    check(splitLayerAt(1,4500) && !m_layers[2].transition.type,"split after transition does not repeat it");
    const auto saved=serializeDocumentText();check(applyDocumentText(saved),"transition document reopens");
    m_layers.erase(m_layers.begin());m_export.fromMs=0;m_export.toMs=10000;check(!exportSourceWarning(VisualizerHost{}).empty(),"missing transition source is caught before export");
    viz::VideoTime video;video.enabled=true;video.sourceMs=4000;video.rate=-1;
    check(close(float(viz::videoTimeAt(video,1000,5000)),3000),"negative speed seeks earlier source frames");
    video.keys={{0,0,2},{1000,4,0}};
    check(close(float(viz::videoRateIntegral(video,0,500)),62.5f),"cubic speed easing integrates analytically");
    check(close(float(viz::videoRateIntegral(video,0,1000)),1000),"nonlinear speed ramp has correct travel");
    video.keys[0].easing=4;check(viz::videoRateIntegral(video,0,1000)==0,"hold speed curve does not leak a triangular ramp");
    video.keys={{0,1,1},{1000,-1,0}};
    check(close(float(viz::videoRateIntegral(video,0,1000)),0),"smooth forward-to-reverse ramp returns to its origin");
    // Two deliberately different sources catch cache collisions between routes.
    VisualizerEditor audio;audio.resetProject(10000,false);audio.addAudioTrack(0,"Bass");audio.addAudioTrack(1,"High");audio.m_audioTrackNames={"Bass","High"};
    VisualizerHost h;h.audioSampleRate=[]{return 48000;};h.audioChannels=[]{return 2;};
    h.renderAudioMix=[](double ms,size_t n,const auto& gains,const auto&,std::vector<short>& out) {
        out.resize(n*2);for(size_t i=0;i<n;++i){double t=ms*.001+i/48000.;out[i*2]=out[i*2+1]=short(12000*(std::sin(t*220*6.2831853)*gains[0]+std::sin(t*6000*6.2831853)*gains[1]));}return n;
    };
    viz::ParameterAudio p;p.amount=1;p.attackMs=p.releaseMs=p.threshold=0;p.gain=2;p.sourceMode=1;p.sourceIds[0]=audio.m_layers[0].id;
    {ParameterAudioScope scope(audio,h);
        const float bass=audio.modulateParameter({p},0,0,2000);p.sourceIds[0]=audio.m_layers[1].id;
        const float high=audio.modulateParameter({p},0,0,2000);
        check(bass>high+.05f,"audio parameter cache distinguishes separate file routes");
        p.sourceMode=2;p.sourceIds={{audio.m_layers[0].id,audio.m_layers[1].id}};
        check(audio.modulateParameter({p},0,0,2000)>high+.05f,"two-file modulation mixes the chosen sources");
        p.sourceMode=1;p.sourceIds[0]=123456;check(audio.modulateParameter({p},0,0,2000)==0,"missing parameter source is silent rather than Master");
    }
    audio.m_layers[0].parameterAudio={p};check(nlohmann::json::parse(audio.serializeDocumentText())["version"]==8,"routed parameter audio requires version 8");
    viz::ParticleSettings particles;particles.design.enabled=true;auto plain=viz::particlesAt(1,particles);
    particles.design.turbulence=40;particles.design.turbulenceHz=1.5f;auto flow=viz::particlesAt(1,particles);
    (void)viz::particlesAt(9,particles);auto replay=viz::particlesAt(1,particles);
    check(!flow.empty() && flow.size()==plain.size() && flow.back().x!=plain.back().x,"turbulence changes particle motion without changing births");
    bool deterministic=flow.size()==replay.size();for(size_t i=0;i<flow.size() && deterministic;++i)deterministic=flow[i].x==replay[i].x && flow[i].velocityY==replay[i].velocityY;
    check(deterministic,"particle flow is deterministic after seeking");
    if(report)*report=log;return failures;
}
int VisualizerEditor::clipMotionRenderCheck(VisualizerHost& host,GlRenderer& renderer,const std::filesystem::path& dir) {
    int failures=0;const auto check=[&](bool ok,const char* label){std::printf("%s: %s\n",ok?"OK":"FAIL",label);failures+=!ok;};
    VisualizerEditor e;e.resetProject(6000,false);e.m_canvasWidth=320;e.m_canvasHeight=180;e.addGradient();e.addGradient();
    e.m_layers[0].name="A / Ember";e.m_layers[1].name="B / Ocean";
    e.m_layers[0].color=e.m_layers[0].gradientColor={{1,0,0,1}};e.m_layers[0].endMs=3000;
    e.m_layers[1].color=e.m_layers[1].gradientColor={{0,0,1,1}};e.m_layers[1].startMs=2000;e.m_layers[1].endMs=6000;
    for(auto& l:e.m_layers){l.gradientFog=l.gradientDriftHz=0;}
    e.m_layers[1].transition.type=1;e.m_layers[1].transition.sourceId=e.m_layers[0].id;e.m_layers[1].transition.durationMs=1000;e.m_layers[1].transition.easing=0;
    std::vector<unsigned char> first,middle,last,again;
    check(e.renderFrameRgba(host,2000,320,180,first) && e.renderFrameRgba(host,2500,320,180,middle) && e.renderFrameRgba(host,3000,320,180,last),"real GPU renders transition start, midpoint and end");
    const size_t pixel=(90*320+160)*4;
    if(first.size()>pixel+3 && middle.size()>pixel+3 && last.size()>pixel+3) {
        check(first[pixel]>240 && first[pixel+2]<10,"transition begins with outgoing image");
        check(std::abs(int(middle[pixel])-128)<5 && std::abs(int(middle[pixel+2])-128)<5,"cross dissolve has no double-fade darkening");
        check(last[pixel]<10 && last[pixel+2]>240,"transition ends with incoming image");
        stbi_write_png((dir/"transition-midpoint.png").u8string().c_str(),320,180,4,middle.data(),1280);
    }
    check(e.renderFrameRgba(host,2500,320,180,again) && again==middle,"transition is independent of seek order");
    for(int type=2;type<=4;++type){e.m_layers[1].transition.type=type;check(e.renderFrameRgba(host,2500,320,180,again),"slide and zoom transitions render");}
    e.m_layers[1].transition.type=1;
    e.m_layers[1].transition.look.blur=8;e.m_layers[1].transition.look.bloom=.3f;e.m_layers[1].transition.look.flash=.15f;e.m_layers[1].transition.look.chromatic=2;
    check(e.renderFrameRgba(host,2500,320,180,again) && again!=middle,"transition effects have their own visible render stage");
    e.m_layers[1].clipMotion.phases[1]=viz::motionPreset(6,1);e.m_layers[1].clipMotion.phases[2]=viz::motionPreset(7,2);
    std::ofstream(dir/"transitions-and-motion.fmlviz")<<e.serializeDocumentText();
    e.m_selected=1;e.m_playheadMs=2500;e.m_motionInspectorPart=3;
    e.m_layers[1].effects.push_back(e.makeEffect(EffectType::Feedback,0,6000));
    const auto stable=e.serializeDocumentText();int seekCalls=0;std::vector<unsigned char> previewFirst,previewLast;
    auto previewHost=host;previewHost.seek=[&](double){++seekCalls;};previewHost.playing=[]{return false;};
    previewHost.positionMs=[]{return 2500.;};
    for(int frame=0;frame<4;++frame) {
        auto& io=ImGui::GetIO();io.DisplaySize={1200,900};io.DeltaTime=.15f;io.AddMousePosEvent(-100,-100);
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
        ImGui::SetNextWindowPos({10,10},ImGuiCond_Always);ImGui::SetNextWindowSize({420,875},ImGuiCond_Always);
        ImGui::Begin("Motion / RC8",nullptr,ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize);e.drawClipMotionInspector(e.m_layers[1],previewHost);ImGui::End();
        ImGui::SetNextWindowPos({450,10},ImGuiCond_Always);ImGui::SetNextWindowSize({730,875},ImGuiCond_Always);
        ImGui::Begin("Preview / RC8",nullptr,ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize);
        e.drawClipMotionPreview(previewHost,e.m_layers[1],3,nullptr,1,false);
        if(frame==3)check(std::any_of(e.m_layerPostContexts.begin(),e.m_layerPostContexts.end(),[](const auto& ctx){return (ctx.state.feedbackKey&(uint64_t{1}<<62))!=0;}),"animation previews isolate effect history from normal playback");
        ImGui::End();ImGui::Render();renderer.beginFrame(1200,900,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if(frame==1)renderer.readFramebuffer(previewFirst,1200,900);
        if(frame==3)renderer.readFramebuffer(previewLast,1200,900);
        if(frame==3)check(renderer.screenshot((dir/"motion-transition-preview.png").u8string(),1200,900),"native paused transition preview screenshot");
        e.m_layerPostContexts.clear();
    }
    check(stable==e.serializeDocumentText() && seekCalls==0 && !e.m_phasePreviewRendering,"preview restores state without document changes or seeking");
    check(!previewFirst.empty() && previewFirst!=previewLast,"paused transition preview actually advances its pixels");
    Effect effect;e.m_previewEffectMode=1;e.m_monitorRendering=true;
    check(!e.previewAllowsEffect(effect),"before comparison bypasses preview FX");
    e.m_export.running=true;check(e.previewAllowsEffect(effect),"export ignores preview bypass");e.m_export.running=false;
    e.m_previewEffectMode=2;e.m_selectedEffectId=42;effect.id=42;check(e.previewAllowsEffect(effect),"solo preview keeps chosen effect");
    effect.id=43;check(!e.previewAllowsEffect(effect),"solo preview excludes other effects");e.m_monitorRendering=false;
    e.m_export.format=ExportFormat::Mp4;e.m_export.folder=dir;e.m_export.baseName="transition-export";
    e.m_export.width=320;e.m_export.height=180;e.m_export.fps=60;e.m_export.fromMs=2000;e.m_export.toMs=3000;
    e.beginExport(host);check(e.m_export.running,"transition 60fps MP4 starts");
    for(int tick=0;tick<150 && e.m_export.running;++tick)e.stepExport(host);
    check(e.m_exportResult.ok && !e.m_export.running,"transition 60fps MP4 finishes");
    e.releaseLayerResources(&renderer);
    // A real supplied composition, not a mockup: selected group contains the
    // user's icon and title, and goes through the normal group/FX renderer.
    const auto fixture=std::filesystem::path(__FILE__).parent_path().parent_path().parent_path()/"releases/FML-Visualizer-0.1-RC7/examples/REJECTED-audio-controls.fmlviz";
    VisualizerEditor demo;demo.m_projectPath=fixture;std::ifstream file(fixture);std::string source((std::istreambuf_iterator<char>(file)),{});
    if(demo.applyDocumentText(source)) {
        const int selected=demo.layerIndexById(5);demo.m_selected=selected;demo.m_playheadMs=30000;
        if(selected>=0) {
            auto& l=demo.m_layers[selected];l.clipMotion.phases[0]=viz::motionPreset(4,0);l.clipMotion.phases[0].look.bloom=.25f;
            l.clipMotion.phases[1]=viz::motionPreset(5,1);l.clipMotion.phases[1].scale=1.035f;
            l.clipMotion.phases[2]=viz::motionPreset(7,2);demo.m_motionInspectorPart=0;
            demo.syncTextLayers(host);
            std::ofstream(dir/"REJECTED-animations.fmlviz")<<demo.serializeDocumentText();
            for(int frame=0;frame<5;++frame) {
                auto& io=ImGui::GetIO();io.DisplaySize={1200,900};io.DeltaTime=.12f;io.AddMousePosEvent(-100,-100);
                ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
                ImGui::SetNextWindowPos({10,10},ImGuiCond_Always);ImGui::SetNextWindowSize({360,875},ImGuiCond_Always);
                ImGui::Begin("Animation / RC8",nullptr,ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize);demo.drawClipMotionInspector(l,host);ImGui::End();
                ImGui::SetNextWindowPos({390,10},ImGuiCond_Always);ImGui::SetNextWindowSize({795,875},ImGuiCond_Always);
                ImGui::Begin("REJECTED / paused animation",nullptr,ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize);
                demo.drawClipMotionPreview(host,l,0,&l.clipMotion.phases[0],0,false);ImGui::End();
                ImGui::Render();renderer.beginFrame(1200,900,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
                if(frame==2 || frame==4)check(renderer.screenshot((dir/(frame==2?"animation-preview-a.png":"animation-preview-b.png")).u8string(),1200,900),"native animation preview on REJECTED icon and title");
                demo.m_layerPostContexts.clear();
            }
            demo.releaseLayerResources(&renderer);
        }else check(false,"REJECTED fixture selected group exists");
    }else check(false,"REJECTED fixture opens for real animation preview");
    return failures;
}
}
