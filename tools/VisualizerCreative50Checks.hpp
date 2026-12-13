#pragma once
#include "../fml_app/VisualizerVideoRuntime.hpp"
namespace fml {
int VisualizerEditor::creative50RenderCheck(VisualizerHost& host,GlRenderer& renderer,const std::filesystem::path& dir) {
    int failures=0;const auto check=[&](bool ok,const char* text){std::printf("%s: %s\n",ok?"OK":"FAIL",text);failures+=!ok;};
    VisualizerEditor e;e.resetProject(5000,false);e.m_canvasWidth=256;e.m_canvasHeight=144;e.m_background={{0,0,0,0}};
    std::vector<unsigned char> cutout(64*64*4,0);
    for(int y=16;y<48;++y)for(int x=16;x<48;++x){const int at=(y*64+x)*4;cutout[at]=255;cutout[at+1]=x<32?40:255;cutout[at+2]=x<32?40:255;cutout[at+3]=230;}
    const auto png=std::filesystem::absolute(dir/"alpha-fixture.png");
    check(stbi_write_png(png.u8string().c_str(),64,64,4,cutout.data(),256)!=0,"RC9 alpha fixture saved");
    Layer layer;layer.id=e.m_nextId++;layer.type=LayerType::Image;layer.source=png.u8string();layer.startMs=0;layer.endMs=5000;
    layer.naturalWidth=layer.naturalHeight=64;layer.autoFit=false;layer.x=128;layer.y=72;e.m_layers={layer};e.m_selected=0;
    std::vector<unsigned char> baseline,on,again,zero;
    check(e.renderFrameRgba(host,500,256,144,baseline),"RC9 transparent fixture renders");
    const EffectType types[]={EffectType::DropShadow,EffectType::HSV,EffectType::Smudge,EffectType::Starburst};
    const char* names[]={"shadow","hsv","smudge","starburst"};
    for(int i=0;i<4;++i) {
        auto fx=e.makeEffect(types[i],0,5000);e.m_layers[0].effects={fx};
        check(e.renderFrameRgba(host,500,256,144,on) && on!=baseline,"new effect changes transparent layer pixels");
        check(e.renderFrameRgba(host,500,256,144,again) && again==on,"new effect has deterministic replay");
        if(i==0){int oldAlpha=0,newAlpha=0;for(size_t p=3;p<on.size();p+=4){oldAlpha+=baseline[p]>5;newAlpha+=on[p]>5;}check(newAlpha>oldAlpha+100,"shadow extends alpha outside the original silhouette");}
        check(stbi_write_png((dir/(std::string("fx50-")+names[i]+".png")).u8string().c_str(),256,144,4,on.data(),1024)!=0,"new effect pixel capture");
        const auto saved=e.serializeDocumentText();check(nlohmann::json::parse(saved)["version"]==9 && e.applyDocumentText(saved) && e.renderFrameRgba(host,500,256,144,again) && again==on,"new effect saves v9 and roundtrips pixels");
        e.m_layers[0].effects[0].amount=0;check(e.renderFrameRgba(host,500,256,144,zero) && zero==baseline,"new effect zero mix is identity");
        for(int p=0;p<6;++p)if(const auto* spec=fxSpecFor(types[i],paramProperty(p))) {
            fx.keys={{paramProperty(p),0,spec->min,0},{paramProperty(p),1000,spec->max,0}};
            check(std::abs(e.evaluateEffectProperty(fx,paramProperty(p),250)-(spec->min+(spec->max-spec->min)*.25f))<.02f,"new effect parameter curve evaluates");
        }
    }
    e.m_layers[0].effects={e.makeEffect(EffectType::DropShadow,0,5000)};e.m_background={{.08f,.09f,.12f,1}};
    e.m_selected=0;std::vector<CanvasHit> referenceHits;CanvasSelection referenceSelection;
    const auto originalDocument=e.serializeDocumentText();
    for(int quality=0;quality<5;++quality) {
        auto& io=ImGui::GetIO();io.DisplaySize={1000,700};io.DeltaTime=1.f/60;
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
        ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({1000,700});ImGui::Begin("Preview quality / RC9");
        e.m_previewQuality=quality;
        if(quality==4)ImGui::OpenPopup("##previewDiagnostics");
        e.drawPreviewTools(&renderer);std::vector<CanvasHit> hits;CanvasSelection selection;
        e.composeMonitorPreview(host,ImGui::GetWindowDrawList(),{100,100},2,500,&hits,&selection);
        if(!quality){referenceHits=hits;referenceSelection=selection;}
        else {
            check(hits.size()==referenceHits.size() && !hits.empty() && std::abs(hits[0].minimum.x-referenceHits[0].minimum.x)<1 && std::abs(hits[0].maximum.y-referenceHits[0].maximum.y)<1,"quality keeps hit-test bounds aligned");
            check(selection.valid && std::abs(selection.unitW-referenceSelection.unitW)<1 && std::abs(selection.position.x-referenceSelection.position.x)<1,"quality keeps selection size and position");
            check(e.m_previewPassCount>0,"quality diagnostics retain render-stage count");
        }
        ImGui::End();ImGui::Render();renderer.beginFrame(1000,700,.02f,.02f,.03f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        check(renderer.screenshot((dir/("preview-quality-"+std::to_string(quality)+".png")).u8string(),1000,700),"quality screenshot");e.m_layerPostContexts.clear();
    }
    check(e.serializeDocumentText()==originalDocument,"quality does not mutate the saved document");
    const auto telemetry=renderer.previewTelemetry();
    const auto decodeBudget=renderer.vramBudget();renderer.setImageResidencyBudget(128u*1024*1024);
    check(renderer.vramBudget()==decodeBudget && renderer.previewTelemetry().textureBudget==128u*1024*1024,"live cache budget changes eviction only, not decoder resolution or worker configuration");
    renderer.setImageResidencyBudget(768u*1024*1024);
    std::printf("GPU monitor: %s / %s / timer=%d / sample=%llu / %.3f ms\n",telemetry.renderer.c_str(),telemetry.version.c_str(),int(telemetry.timerSupported),(unsigned long long)telemetry.sample,telemetry.gpuMs);
    check(!telemetry.renderer.empty(),"monitor diagnostics report the actual OpenGL renderer");
    check(!telemetry.timerSupported || (telemetry.sample>0 && telemetry.gpuMs>=0 && telemetry.width>0),"asynchronous GPU query publishes available samples without blocking");
    e.m_previewQuality=0;check(e.renderFrameRgba(host,500,256,144,baseline),"export baseline");
    e.m_previewQuality=3;check(e.renderFrameRgba(host,500,256,144,again) && again==baseline,"export ignores preview quality");
    e.m_previewQuality=4;check(e.renderFrameRgba(host,500,256,144,again) && again==baseline,"export ignores automatic preview quality");
    e.releaseLayerResources(&renderer);
    const auto stage=std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
    const auto ffmpeg=stage/"releases/FML-Visualizer-0.1-RC8/tools/ffmpeg.exe";
    const auto source=std::filesystem::absolute(dir/"retime-source.mp4").u8string();
    VisualizerProxyCache cache;check(cache.start(source,ffmpeg.u8string()),"proxy encoder starts without shell");
    for(int tick=0;tick<1500 && cache.busy();++tick){cache.poll();SDL_Delay(10);}
    check(!cache.busy() && cache.find(source),"proxy generated and timing validated");
    if(cache.find(source)) {
        check(cache.sourceFor(source,false)!=source && cache.sourceFor(source,true)==source,"proxy preview route and original export route are separate");
        cache.enabled=false;check(cache.sourceFor(source,false)==source,"proxy toggle restores original");cache.enabled=true;
        const auto stamp=cache.records[source].fingerprint;cache.records[source].fingerprint="changed";
        check(cache.sourceFor(source,false)==source,"changed source invalidates proxy");cache.records[source].fingerprint=stamp;
        VisualizerEditor video;video.resetProject(3000,false);video.m_canvasWidth=96;video.m_canvasHeight=64;
        Layer l;l.id=video.m_nextId++;l.type=LayerType::Video;l.source=source;l.startMs=0;l.endMs=2000;l.x=48;l.y=32;l.autoFit=false;
        video.m_layers={l};video.m_video->proxies.records=cache.records;
        for(int tick=0;tick<250 && !video.m_layers[0].videoFrameReady;++tick){video.syncVideoLayersAt(host,750,false,false);SDL_Delay(5);}
        check(video.m_layers[0].videoFrameReady && video.m_video->native[l.id].source!=source,"native preview decoder uses validated proxy");
        check(video.syncVideoLayersAt(host,750,false,true) && video.m_video->native[l.id].source==source,"exact frame/export switches back to original decoder");
        check(video.m_layers[0].source==source && video.m_layers[0].naturalWidth==96,"proxy preserves original source and geometry");
        video.releaseLayerResources(&renderer);
    } else std::printf("Proxy diagnostic: %s\n",cache.status.c_str());
    check(cache.start(source,ffmpeg.u8string()),"second proxy job starts");cache.cancel();check(!cache.busy(),"proxy cancellation stops child process");
    const auto fixture=stage/"releases/FML-Visualizer-0.1-RC8/examples/REJECTED-animations.fmlviz";
    VisualizerEditor demo;demo.m_projectPath=fixture;std::ifstream file(fixture);std::string document((std::istreambuf_iterator<char>(file)),{});
    if(demo.applyDocumentText(document)) {
        const int selected=demo.layerIndexById(5);
        check(selected>=0,"REJECTED compound exists for RC9 demo");
        if(selected>=0) {
            auto shadow=demo.makeEffect(EffectType::DropShadow,0,float(demo.m_durationMs));
            auto hsv=demo.makeEffect(EffectType::HSV,0,float(demo.m_durationMs));hsv.params[0]=8;hsv.params[1]=1.03f;
            auto smudge=demo.makeEffect(EffectType::Smudge,0,float(demo.m_durationMs));smudge.amount=.08f;smudge.params[0]=12;
            auto star=demo.makeEffect(EffectType::Starburst,0,float(demo.m_durationMs));star.params[0]=.45f;star.params[1]=38;star.params[2]=.75f;
            star.params[9]=1;star.params[10]=.6f;star.params[11]=.25f;
            for(const auto& fx:{shadow,hsv,smudge,star})demo.m_layers[selected].effects.push_back(fx);
            demo.m_selected=selected;demo.m_playheadMs=30000;
            std::ofstream(dir/"REJECTED-50-effects.fmlviz")<<demo.serializeDocumentText();
            check(demo.renderFrameRgba(host,30000,960,540,again) && stbi_write_png((dir/"rejected-rc9.png").u8string().c_str(),960,540,4,again.data(),960*4),"REJECTED with four new effects renders real pixels");
            const auto adaptiveDocument=demo.serializeDocumentText();
            auto live=host;bool playing=true;live.playing=[&]{return playing;};
            demo.m_previewQuality=4;demo.m_adaptivePreview.targetFps=60;
            nlohmann::json sequence=nlohmann::json::array();bool valid=true;int firstWidth=0;
            for(int frame=0;frame<92;++frame) {
                playing=frame<90;auto& io=ImGui::GetIO();io.DisplaySize={1200,800};io.DeltaTime=1.f/60;io.MousePos={-100,-100};
                ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
                ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({1200,800});ImGui::Begin("Adaptive monitor / RC9.5");
                if(frame==89)ImGui::OpenPopup("##previewDiagnostics");
                demo.drawPreviewTools(&renderer);
                demo.composeMonitorPreview(live,ImGui::GetWindowDrawList(),{20,120},.45f,30000+float(frame)*1000/60,nullptr,nullptr);
                if(!frame)firstWidth=demo.m_previewWidth;
                valid=valid && !demo.m_postprocessFailed && demo.m_previewWidth>=320 && demo.m_previewWidth<=864;
                sequence.push_back({{"frame",frame},{"playing",playing},{"width",demo.m_previewWidth},{"cpuMs",demo.m_previewPrepareMs},
                    {"gpuMs",demo.m_previewTelemetry.gpuMs},{"gpuWidth",demo.m_previewTelemetry.width},{"gpuSample",demo.m_previewTelemetry.sample}});
                ImGui::End();ImGui::Render();renderer.beginFrame(1200,800,.02f,.02f,.03f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
                if(frame==91)check(renderer.screenshot((dir/"adaptive-diagnostics.png").u8string(),1200,800),"adaptive diagnostics panel captured after popup layout");
                demo.m_layerPostContexts.clear();
            }
            std::ofstream(dir/"adaptive-sequence.json")<<sequence.dump(2);
            check(valid && firstWidth==640,"92 real monitor frames respect adaptive bounds and initial resolution");
            check(demo.m_previewWidth==864,"pause restores detail up to the physical monitor size");
            check(demo.serializeDocumentText()==adaptiveDocument,"adaptive playback and diagnostics leave the project unchanged");
            demo.releaseLayerResources(&renderer);
        }
    }else check(false,"REJECTED RC8 fixture opens");
    return failures;
}
}
