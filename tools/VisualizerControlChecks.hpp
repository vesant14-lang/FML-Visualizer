#pragma once
#include "../fml_core/VisualControlIO.hpp"
#include "../fml_render/TimelineVideo.hpp"
#include "../fml_core/VisualPreviewResolution.hpp"
namespace fml {
int VisualizerEditor::controlSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* text){log+=(ok?"PASS: ":"FAIL: ")+std::string(text)+"\n";failures+=!ok;};
    const auto close=[](double a,double b){return std::abs(a-b)<.002;};
    viz::VideoTime v;v.enabled=true;v.anchorMs=1000;v.sourceMs=500;v.rate=2;
    check(close(viz::videoTimeAt(v,1750,5000),2000),"video fixed speed maps document to source time");
    v.keys={{1000,1},{2000,3}};
    check(close(viz::videoTimeAt(v,1500,5000),1250),"speed keys integrate instead of multiplying elapsed time");
    check(close(viz::videoTimeAt(v,2500,5000),4000),"speed curve continues at final speed");
    v.mode=1;v.inMs=500;v.outMs=1500;v.keys.clear();v.rate=1;
    check(close(viz::videoTimeAt(v,2000,5000),500),"loop returns to source in at exact boundary");
    check(close(viz::videoTimeAt(v,5500,5000),1000),"loop supports many cycles without cumulative drift");
    v.mode=2;v.freezeMs=750;
    check(close(viz::videoTimeAt(v,1100,5000),750) && close(viz::videoTimeAt(v,9000,5000),750),"freeze is independent of playback position");
    v.mode=0;v.outMs=0;v.cues={{1500,100,"jump"},{2500,1200,"second"}};v.inMs=0;
    check(close(viz::videoTimeAt(v,1500,5000),100) && close(viz::videoTimeAt(v,1600,5000),200),"cue jumps exactly and continues");
    const double before=viz::videoTimeAt(v,2600,5000);viz::shiftVideoTime(v,700);
    check(close(viz::videoTimeAt(v,3300,5000),before),"moving clip shifts anchor, speed keys and cues together");
    v.enabled=false;viz::shiftVideoTime(v,100);v.enabled=true;
    check(close(viz::videoTimeAt(v,3400,5000),before),"disabled remapping keeps its timing configuration attached when moved");
    check(viz::videoTimeAt(v,20000,5000)<0,"out of range has no stale frame");
    v.mode=1;v.inMs=6000;v.outMs=7000;check(viz::videoTimeAt(v,2500,5000)<0,"invalid loop outside media fails closed");
    auto bad=viz::videoTimeJson(v);bad["keys"]={{{"atMs",0},{"rate",-9}},{{"atMs",0},{"rate",99}}};
    auto safe=viz::loadVideoTime(bad);check(safe.keys.size()==1 && safe.keys[0].rate==8,"load clamps rates and merges duplicate timestamps");
    const auto repaired=viz::loadParameterAudio(nlohmann::json::array({{{"minimum",100},{"lowHz",12000}}}));
    check(repaired.size()==1 && repaired[0].maximum>=repaired[0].minimum && repaired[0].highHz>repaired[0].lowHz,"missing control bounds receive valid clamped defaults");
    resetProject(10000,false);Layer video;video.id=m_nextId++;video.type=LayerType::Video;video.audioTrack=0;video.endMs=10000;
    video.videoTime.enabled=true;video.videoTime.keys={{0,1},{10000,3}};m_layers.push_back(video);
    const auto original=videoSourceTime(m_layers[0],6000);
    check(!feedsAudio(m_layers[0]),"retimed video audio is excluded from playback and analysis");
    check(splitLayerAt(0,5000) && close(videoSourceTime(m_layers[1],6000),original),"split keeps original speed integration and source clock");
    m_layers[1].startMs+=1000;m_layers[1].endMs+=1000;shiftLayerContent(m_layers[1],1000);
    check(close(videoSourceTime(m_layers[1],7000),original),"moved split retains correct source frame");
    resetHistory();const auto old=serializeDocumentText();m_layers[1].videoTime.mode=2;markDirty();pushUndoSnapshot("Freeze");
    undo();check(serializeDocumentText()==old,"video controls participate in undo");redo();
    const auto saved=serializeDocumentText();check(nlohmann::json::parse(saved)["version"]==7 && applyDocumentText(saved) && serializeDocumentText()==saved,"v7 timing controls persist exactly");
    resetProject(10000,false);addGradient();auto& l=m_layers[0];
    viz::ParameterAudio p;p.property=int(LayerProperty::ScaleX);p.amount=2;p.minimum=0;p.maximum=10;p.threshold=0;p.gain=1;p.attackMs=p.releaseMs=0;
    l.parameterAudio={p};VisualizerHost host;
    host.spectrumBands=[](double,size_t n){return std::vector<float>(n,.5f);};
    {
        ParameterAudioScope scope(*this,host);
        check(close(evaluateLayer(l,500).scaleX,2),"layer parameter adds master audio to base value");
        check(close(sampleProperty(l,LayerProperty::ScaleX,500),1),"editing base/keyframe does not bake live modulation");
        l.parameterAudio[0].maximum=1.5;
        check(close(evaluateLayer(l,500).scaleX,1.5),"audio parameter output limits apply");
        l.parameterAudio[0].maximum=10;l.parameterAudio[0].enabled=false;
        check(close(evaluateLayer(l,500).scaleX,1),"disabled link preserves original layer");
        l.parameterAudio[0].enabled=true;
        Effect e=makeEffect(EffectType::Exposure,0,10000);e.amount=.2f;p.property=int(EffectProperty::Amount);p.amount=.4f;p.minimum=-10;p.maximum=10;e.parameterAudio={p};
        check(close(evaluateEffectProperty(e,EffectProperty::Amount,500),.4),"effect parameter uses same audio mapping");
        e.keys={{EffectProperty::Amount,0,.1f,0},{EffectProperty::Amount,1000,.5f,0}};
        check(close(evaluateEffectProperty(e,EffectProperty::Amount,500),.5),"audio modulation combines with effect keyframes");
        m_masterEffects.push_back(e);
    }
    check(m_parameterAudioHost==nullptr,"audio context does not escape render scope");
    const auto linked=serializeDocumentText();check(applyDocumentText(linked) && serializeDocumentText()==linked,"layer and MASTER audio links survive roundtrip");
    p.attackMs=30;p.releaseMs=200;p.threshold=0;p.gain=1;
    const auto step=[](double t){return t>=1000 && t<1100?1.f:0.f;};
    const float early=viz::parameterEnvelope(p,1010,step),peak=viz::parameterEnvelope(p,1090,step),tail=viz::parameterEnvelope(p,1200,step);
    check(early>0 && early<peak && tail>0 && tail<peak,"finite envelope has attack and release");
    (void)viz::parameterEnvelope(p,7000,step);
    check(viz::parameterEnvelope(p,1010,step)==early,"audio modulation is independent of seek order and frame rate");
    check(viz::parameterEnvelope(p,-1,step)==0,"negative document times are silent");
    VisualizerEditor pcmEditor;pcmEditor.resetProject(5000,false);pcmEditor.addAudioTrack(0,"220 Hz");pcmEditor.m_audioTrackNames={"220 Hz"};
    VisualizerHost pcmHost;pcmHost.audioSampleRate=[]{return 48000;};pcmHost.audioChannels=[]{return 2;};
    pcmHost.renderAudioMix=[](double ms,size_t n,const auto& gains,const auto&,std::vector<short>& out) {
        out.resize(n*2);for(size_t i=0;i<n;++i)out[i*2]=out[i*2+1]=short(20000*std::sin((ms*.001+i/48000.)*220*6.283185307179586)*gains[0]);return n;
    };
    p.amount=1;p.minimum=0;p.maximum=1;p.attackMs=p.releaseMs=0;p.lowHz=45;p.highHz=250;
    {
        ParameterAudioScope scope(pcmEditor,pcmHost);
        const float bass=pcmEditor.modulateParameter({p},p.property,0,1000);
        p.lowHz=4000;p.highHz=16000;const float treble=pcmEditor.modulateParameter({p},p.property,0,1000);
        check(bass>treble+.05f,"real PCM master distinguishes bass from treble");
        pcmEditor.m_layers[0].audioMuted=true;pcmEditor.m_parameterBandCache.clear();p.lowHz=45;p.highHz=250;
        check(pcmEditor.modulateParameter({p},p.property,0,1000)==0,"parameter PCM analysis respects source mute");
        p.inverted=true;check(pcmEditor.modulateParameter({p},p.property,0,1000)==1,"inversion maps silence to full control signal");
    }
    pcmEditor.m_layers[0].audioMuted=false;pcmEditor.markDirty();
    uint64_t epoch=1;int mixes=0;float pcmScale=1;
    const auto pcmCallback=pcmHost.renderAudioMix;
    pcmHost.renderAudioMix=[&](double ms,size_t n,const auto& g,const auto& pan,std::vector<short>& out){
        ++mixes;const auto result=pcmCallback(ms,n,g,pan,out);for(auto& v:out)v=short(v*pcmScale);return result;
    };
    pcmHost.audioAnalysisRevision=[&]{return epoch;};Layer spectrum;
    const auto cached=[&](double time,size_t count=48){ParameterAudioScope scope(pcmEditor,pcmHost);return pcmEditor.spectrumSourceBands(pcmHost,spectrum,time,count);};
    const auto a=cached(1000);const int firstMixes=mixes;
    check(cached(1000)==a && mixes==firstMixes,"analysis cache reuses exact spectrum between frames");
    (void)cached(2000);const int afterSeek=mixes;
    check(cached(1000)==a && mixes==afterSeek,"analysis cache supports backward seeks without recomputing");
    check(cached(1000,72).size()==72 && mixes>afterSeek,"analysis cache separates band counts");
    pcmScale=.25f;++epoch;const auto changed=cached(1000);
    check(changed!=a && changed==pcmEditor.spectrumSourceBands(pcmHost,spectrum,1000,48),"PCM revision invalidates cache and matches uncached analysis");
    pcmEditor.m_layers[0].audioMuted=true;pcmEditor.markDirty();
    const auto muted=cached(1000);check(std::all_of(muted.begin(),muted.end(),[](float v){return v==0;}),"document mute invalidates cross-frame audio cache");
    pcmEditor.m_layers[0].audioMuted=false;pcmEditor.markDirty();
    spectrum.spectrumSourceMode=1;spectrum.spectrumSourceIds={{pcmEditor.m_layers[0].id,-1}};
    check(cached(1000)==changed,"cache preserves explicit single-source routing");
    spectrum.spectrumSourceGains[0]=0;const auto weighted=cached(1000);
    check(std::all_of(weighted.begin(),weighted.end(),[](float v){return v==0;}),"analysis weight is part of spectrum cache key");
    spectrum.spectrumSourceMode=0;pcmHost.audioAnalysisRevision={};(void)cached(1000);const int beforeUnversioned=mixes;pcmScale=1;
    check(cached(1000)!=changed && mixes>beforeUnversioned,"unversioned hosts never reuse analysis across frames");
    viz::SpectrumAnalysisCache bounded;
    for(int i=0;i<4200;++i)bounded.remember({double(i),32,0,-1,-1,1,1},{.5f});
    check(bounded.values.size()==4096,"spectrum cache has a fixed memory entry limit");
    check(close(viz::previewRenderFit(4,true,1,1920,1080)*1920,640) && close(viz::previewRenderFit(4,false,1,1920,1080)*1920,1280),"automatic preview restores detail when paused");
    check(close(viz::previewRenderFit(4,true,.2f,1920,1080),.2f) && close(viz::previewRenderFit(4,true,1,1080,1920)*1920,640),"automatic preview respects small monitors and portrait canvases");
    if(report)*report=log;return failures;
}

int VisualizerEditor::controlRenderCheck(VisualizerHost& host,GlRenderer& renderer,const std::filesystem::path& dir) {
    int failures=0;const auto check=[&](bool ok,const char* text){std::printf("%s: %s\n",ok?"OK":"FAIL",text);failures+=!ok;};
    VisualizerEditor e;e.resetProject(10000,false);e.m_canvasWidth=e.m_canvasHeight=64;e.addGradient();
    auto& l=e.m_layers[0];l.color=l.gradientColor={{1,1,1,1}};l.opacity=.2f;l.gradientFog=l.gradientDriftHz=0;
    viz::ParameterAudio p;p.property=int(LayerProperty::Opacity);p.amount=.6f;p.minimum=0;p.maximum=1;p.threshold=0;p.gain=1;p.attackMs=p.releaseMs=0;
    l.parameterAudio={p};auto audio=host;audio.renderAudioMix={};audio.spectrumBands=[](double t,size_t n){return std::vector<float>(n,t<1000?0.f:1.f);};
    std::vector<unsigned char> dark,bright,again;
    check(e.renderFrameRgba(audio,500,64,64,dark) && e.renderFrameRgba(audio,1500,64,64,bright) && bright[32*64*4+32*4]>dark[32*64*4+32*4]+100,"GPU audio linked opacity responds while paused");
    check(e.renderFrameRgba(audio,500,64,64,again) && again==dark,"GPU audio parameter seek is deterministic");
    const auto doc=e.serializeDocumentText();check(e.applyDocumentText(doc) && e.renderFrameRgba(audio,1500,64,64,again) && again==bright,"GPU parameter audio matches after save/reload");
    e.releaseLayerResources(&renderer);

    Mp4Writer writer;Mp4Settings settings;settings.width=96;settings.height=64;settings.fps=30;std::string error;
    const auto source=std::filesystem::absolute(dir/"retime-source.mp4");
    if(!writer.open(source,settings,error)){check(false,"create retiming video fixture");return failures;}
    std::vector<unsigned char> rgba(96*64*4,255);
    for(int n=0;n<60;++n) {for(size_t i=0;i<rgba.size();i+=4){rgba[i]=20+n*3;rgba[i+1]=40;rgba[i+2]=60;}
        if(!writer.writeFrameRgba(rgba.data(),error)){check(false,"write source video frame");return failures;}}
    check(writer.finish(error),"finish retiming fixture");
    VisualizerEditor video;video.resetProject(6000,false);video.m_canvasWidth=96;video.m_canvasHeight=64;
    Layer clip;clip.id=video.m_nextId++;clip.type=LayerType::Video;clip.source=source.u8string();clip.name="Video / loop + speed + cue";
    clip.startMs=0;clip.endMs=6000;clip.x=48;clip.y=32;clip.autoFit=true;clip.videoTime.enabled=true;
    clip.videoTime.mode=1;clip.videoTime.inMs=500;clip.videoTime.outMs=1500;clip.videoTime.sourceMs=500;
    clip.videoTime.rate=1.5f;video.m_layers.push_back(clip);
    const auto frame=[&](double at) {
        if(!video.syncVideoLayersAt(host,at,false,true) || !video.renderFrameRgba(host,float(at),96,64,again))return false;
        const double mapped=video.videoSourceTime(video.m_layers[0],at);
        const int expected=20+int(std::floor(mapped*30/1000.+.0001))*3;
        return again.size()==96*64*4 && std::abs(int(again[(32*96+48)*4])-expected)<7;
    };
    video.m_layers[0].videoTime.outMs=0;
    for(int tick=0;tick<200 && !video.m_layers[0].videoFrameReady;++tick) {
        video.syncVideoLayersAt(host,3500,false,false);SDL_Delay(5);
    }
    check(video.m_layers[0].videoFrameReady,"asynchronous paused cold-open keeps its decoder alive and becomes ready");
    check(frame(3500),"cold-open late loop discovers duration before selecting frame");
    video.m_layers[0].videoTime.outMs=1500;
    video.m_layers[0].videoTime.rate=-1;video.m_layers[0].videoTime.sourceMs=1400;
    for(double t:{0.,250.,800.,100.,1500.})check(frame(t),"native reverse video selects exact source intervals");
    video.m_layers[0].videoTime.rate=1;video.m_layers[0].videoTime.sourceMs=500;
    for(double t:{0.,250.,1000.,3500.,650.,0.,5000.})check(frame(t),"native video loop/speed selects exact source frame");
    video.m_layers[0].videoTime.mode=2;video.m_layers[0].videoTime.freezeMs=750;
    check(frame(100) && frame(4500),"native frozen frame stays fixed across seeks");
    auto& v=video.m_layers[0].videoTime;v.mode=1;v.keys={{0,.5f},{4000,2.f}};v.cues={{2000,900,"Jump"}};
    for(double t:{1900.,2000.,2100.,3999.,0.})check(frame(t),"native speed ramp and cue render requested interval");
    const auto saved=video.serializeDocumentText();
    check(video.applyDocumentText(saved) && frame(2100),"native remapping survives document reopen");
    std::ofstream(dir/"video-time-example.fmlviz")<<video.serializeDocumentText();
    video.m_export.format=ExportFormat::Mp4;video.m_export.folder=dir;video.m_export.baseName="retimed-export";
    video.m_export.width=96;video.m_export.height=64;video.m_export.fps=60;video.m_export.fromMs=1900;video.m_export.toMs=2300;
    video.beginExport(host);check(video.m_export.running,"retimed export starts");
    for(int tick=0;tick<60 && video.m_export.running;++tick)video.stepExport(host);
    check(!video.m_export.running && video.m_exportResult.ok,"retimed 60fps MP4 completes");
    TimelineVideoReader reader;
    if(reader.open(dir/"retimed-export.mp4",error)) {
        for(double at:{0.,100.,200.,300.}) {
            TimelineVideoFrame f;const double mapped=video.videoSourceTime(video.m_layers[0],1900+at);
            const int expected=20+int(std::floor(mapped*30/1000.+.0001))*3;
            check(reader.frameAt(at,f,error) && std::abs(int(f.bgra[(32*96+48)*4+2])-expected)<10,"decoded export matches mapped source including cue boundary");
        }
    }else check(false,"open retimed export");
    // Capture the actual inspector functions in two native diagnostic windows.
    // No mocked controls, injected pixels or screenshot retouching.
    auto ui=host;ui.positionMs=[]{return 2100.;};
    video.m_parameterAudioProperty=int(LayerProperty::Opacity);
    video.m_layers[0].parameterAudio={p};
    for(int frameIndex=0;frameIndex<3;++frameIndex) {
        auto& io=ImGui::GetIO();io.DisplaySize={1200,900};io.DeltaTime=1.f/60;io.AddMousePosEvent(-100,-100);
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
        ImGui::SetNextWindowPos({10,10},ImGuiCond_Always);ImGui::SetNextWindowSize({575,880},ImGuiCond_Always);
        ImGui::Begin("Audio / RC7",nullptr,ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize);
        video.drawParameterAudio(video.m_layers[0].parameterAudio,&video.m_layers[0],nullptr);ImGui::End();
        ImGui::SetNextWindowPos({600,10},ImGuiCond_Always);ImGui::SetNextWindowSize({590,880},ImGuiCond_Always);
        ImGui::Begin("Video / RC7",nullptr,ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize);
        video.drawVideoTimeInspector(video.m_layers[0],ui);ImGui::End();ImGui::Render();
        renderer.beginFrame(1200,900,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if(frameIndex==2)check(renderer.screenshot((dir/"audio-video-controls.png").u8string(),1200,900),"native audio/video inspector screenshot");
    }
    video.releaseLayerResources(&renderer);return failures;
}
}
