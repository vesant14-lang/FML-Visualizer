// Additional real-GPU parity checks, run inside compoundCacheCheck.
{
    VisualizerEditor scene;scene.resetProject(10000,false);scene.m_canvasWidth=320;scene.m_canvasHeight=180;
    scene.m_orderedEffects=true;scene.addGradient();const int child=scene.m_layers.back().id;
    scene.m_layers.back().x=160;scene.m_layers.back().y=90;
    scene.m_layers.back().color={{.9f,.2f,.08f,.7f}};scene.m_layers.back().gradientColor={{.1f,.65f,.9f,.3f}};
    check(scene.applyGroupMove({child},-1,true,"Ordinary cached group",false),"ordinary group cache fixture creation");
    const int root=scene.m_layers[scene.m_selected].id;
    std::vector<unsigned char> pixels,expected;
    int effects=0,staticReuses=0;
    for(const auto& spec:fxCatalog()) {
        if(spec.type==EffectType::Feedback || scene.effectMasterOnly(spec.type))continue; // History tested separately; 3D camera belongs to Master.
        auto effect=scene.makeEffect(spec.type,0,10000);effect.audioBand=EffectAudioBand::Off;effect.beatSync=false;
        scene.m_layers[scene.layerIndexById(child)].effects={effect};renderer.enableCompoundCache(true);renderer.invalidateCompoundCache();
        bool ok=true;for(int i=0;i<3;++i)ok=scene.renderFrameRgba(host,1000,320,180,pixels)&&ok;
        const auto hits=renderer.compoundCacheStats().hits;
        ok=scene.renderFrameRgba(host,1375,320,180,pixels)&&ok;
        const bool reused=renderer.compoundCacheStats().hits>hits;
        renderer.enableCompoundCache(false);ok=scene.renderFrameRgba(host,1375,320,180,expected)&&ok;
        const auto label=std::string("group cache matches live rendering across time: ")+spec.id;
        check(ok && pixels==expected,label.c_str());++effects;
        const bool staticExpected=(spec.type>=EffectType::Bloom && spec.type!=EffectType::Liquid && spec.type!=EffectType::TubeTV) ||
            spec.type==EffectType::Blur || spec.type==EffectType::ColorFilter || spec.type==EffectType::Vignette ||
            spec.type==EffectType::ChromaticAberration || spec.type==EffectType::CrtScanlines ||
            spec.type==EffectType::Pixelate || spec.type==EffectType::Mirror;
        if(staticExpected){const auto label=std::string("static effect reuses pixels while transport advances: ")+spec.id;check(reused,label.c_str());staticReuses+=reused;}
    }
    check(effects==48 && staticReuses>=30,"cache parity covers 48 layer effects plus separately guarded Feedback");
    auto hsv=scene.makeEffect(EffectType::HSV,0,10000);hsv.audioBand=EffectAudioBand::Off;hsv.beatSync=false;
    scene.m_layers[scene.layerIndexById(child)].effects={hsv};
    const auto unchanged=scene.serializeDocumentText();
    renderer.enableCompoundCache(true);
    for(int i=0;i<3;++i)scene.renderFrameRgba(host,1000,320,180,pixels);
    const auto groupHits=renderer.compoundCacheStats().hits;
    scene.renderFrameRgba(host,1500,320,180,pixels);
    check(renderer.compoundCacheStats().hits>groupHits && scene.serializeDocumentText()==unchanged,
        "ordinary groups reuse content without rewriting editable project state");
    // A keyframed shader with no built-in clock must still invalidate on evaluated values.
    scene.m_layers[scene.layerIndexById(child)].effects[0].keys={{EffectProperty::ParameterA,0,0,0},{EffectProperty::ParameterA,3000,220,0}};
    scene.renderFrameRgba(host,1000,320,180,pixels);scene.renderFrameRgba(host,1800,320,180,pixels);
    renderer.enableCompoundCache(false);scene.renderFrameRgba(host,1800,320,180,expected);
    check(pixels==expected,"colour curves stay live inside newly cacheable effects");
    auto audioHost=host;audioHost.spectrumBands=[](double at,size_t count){return std::vector<float>(count,at<1400 ? .2f:.9f);};
    auto driven=hsv;driven.audioBand=EffectAudioBand::Full;driven.audioWeight=1;driven.audioThreshold=0;
    scene.m_layers[scene.layerIndexById(child)].effects={driven};renderer.enableCompoundCache(true);
    for(int i=0;i<4;++i)scene.renderFrameRgba(audioHost,1100,320,180,pixels);
    const auto quiet=pixels;scene.renderFrameRgba(audioHost,1600,320,180,pixels);
    renderer.enableCompoundCache(false);scene.renderFrameRgba(audioHost,1600,320,180,expected);
    check(pixels==expected && pixels!=quiet,"audio-driven intensity changes invalidate static shader content");
    scene.m_layers[scene.layerIndexById(child)].effects={hsv};
    renderer.enableCompoundCache(true);
    check(scene.applyGroupMove({root},-1,true,"Outer compound",true),"nested group cache fixture creation");
    const int outer=scene.m_layers[scene.m_selected].id;
    renderer.invalidateCompoundCache();for(int i=0;i<5;++i)scene.renderFrameRgba(host,1000,320,180,pixels);
    const auto entries=renderer.compoundCacheStats().entries,hits=renderer.compoundCacheStats().hits;
    scene.renderFrameRgba(host,1500,320,180,pixels);
    check(entries>=2 && renderer.compoundCacheStats().hits==hits+1,"outer cached group skips nested GPU work as one reusable composition");
    renderer.enableCompoundCache(false);scene.renderFrameRgba(host,1500,320,180,expected);
    check(pixels==expected,"nested cached composition preserves exact RGBA");
    renderer.enableCompoundCache(true);
    scene.m_layers[scene.layerIndexById(child)].effects[0].params[0]=170;
    scene.renderFrameRgba(host,1500,320,180,pixels);renderer.enableCompoundCache(false);scene.renderFrameRgba(host,1500,320,180,expected);
    check(pixels==expected,"editing an inner effect invalidates every cached ancestor");
    renderer.enableCompoundCache(true);for(int i=0;i<4;++i)scene.renderFrameRgba(host,1500,320,180,pixels);
    const auto parentHits=renderer.compoundCacheStats().hits;
    scene.m_layers[scene.layerIndexById(outer)].rotation=17;
    scene.renderFrameRgba(host,1500,320,180,pixels);
    check(renderer.compoundCacheStats().hits>parentHits,"outer animation remains outside reusable nested content");
    renderer.enableCompoundCache(false);scene.renderFrameRgba(host,1500,320,180,expected);
    check(pixels==expected,"transformed outer composition matches uncached pixels");
    // Narrow render-time measurement, not UI FPS or a sustained export benchmark.
    auto shadow=scene.makeEffect(EffectType::DropShadow,0,10000),star=scene.makeEffect(EffectType::Starburst,0,10000);
    shadow.audioBand=star.audioBand=EffectAudioBand::Off;shadow.beatSync=star.beatSync=false;
    scene.m_layers[scene.layerIndexById(child)].effects={hsv,shadow,star};
    std::vector<double> liveTimes,cacheTimes;bool measured=true;
    for(int round=0;round<5;++round)for(int mode=0;mode<2;++mode) {
        const bool cached=(round+mode)%2!=0;renderer.enableCompoundCache(cached);
        for(int i=0;i<4;++i)measured=scene.renderFrameRgba(host,2300,640,360,pixels)&&measured;
        const auto start=std::chrono::steady_clock::now();
        for(int i=0;i<8;++i)measured=scene.renderFrameRgba(host,2300,640,360,pixels)&&measured;
        const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/8;
        (cached ? cacheTimes:liveTimes).push_back(ms);
    }
    std::sort(liveTimes.begin(),liveTimes.end());std::sort(cacheTimes.begin(),cacheTimes.end());
    renderer.enableCompoundCache(false);scene.renderFrameRgba(host,2300,640,360,expected);
    renderer.enableCompoundCache(true);for(int i=0;i<4;++i)scene.renderFrameRgba(host,2300,640,360,pixels);
    check(measured && pixels==expected,"nested HSV shadow starburst benchmark retains exact pixels");
    check(stbi_write_png((dir/"group-cache-live.png").u8string().c_str(),640,360,4,expected.data(),640*4) &&
        stbi_write_png((dir/"group-cache-reused.png").u8string().c_str(),640,360,4,pixels.data(),640*4),"live and reused group pixel captures saved");
    std::ofstream(dir/"group-cache-phase-metrics.json")<<nlohmann::json{{"effectsCompared",effects},{"staticEffectsReused",staticReuses},
        {"uncachedMs",liveTimes[2]},{"cachedMs",cacheTimes[2]},
        {"scope","640x360 nested HSV/shadow/starburst, alternating five medians of eight renders with readback; not editor FPS"}}.dump(2);
    renderer.enableCompoundCache(true);renderer.invalidateCompoundCache();
    auto feedback=scene.makeEffect(EffectType::Feedback,0,10000);feedback.amount=.5f;feedback.audioBand=EffectAudioBand::Off;
    scene.m_layers[scene.layerIndexById(child)].effects={feedback};
    const auto feedbackHits=renderer.compoundCacheStats().hits;
    for(int i=0;i<4;++i)scene.renderFrameRgba(host,1700,320,180,pixels);
    check(renderer.compoundCacheStats().hits==feedbackHits && !renderer.compoundCacheStats().entries,
        "nested Feedback bypass propagates through all ancestors even while paused");
    scene.m_layers[scene.layerIndexById(child)].effects={hsv};
    scene.m_layers[scene.layerIndexById(child)].mask.mode=3;
    const auto maskedHits=renderer.compoundCacheStats().hits;
    for(int i=0;i<4;++i)scene.renderFrameRgba(host,1700,320,180,pixels);
    check(renderer.compoundCacheStats().hits==maskedHits,"unsupported mask callback prevents ancestor memoization");
    scene.m_layers[scene.layerIndexById(child)].mask.mode=0;
    scene.m_phasePreviewRendering=true;const auto auditionHits=renderer.compoundCacheStats().hits;
    for(int i=0;i<4;++i)scene.renderFrameRgba(host,1700,320,180,pixels);
    check(renderer.compoundCacheStats().hits==auditionHits,"temporary effect auditions bypass every group cache");
    scene.m_phasePreviewRendering=false;scene.m_curvePreviewRendering=true;
    for(int i=0;i<4;++i)scene.renderFrameRgba(host,1700,320,180,pixels);
    check(renderer.compoundCacheStats().hits==auditionHits,"temporary curve auditions bypass every group cache");
    scene.m_curvePreviewRendering=false;
    const auto oldDisplay=ImGui::GetIO().DisplaySize;
    for(const auto language:{UiLanguage::Spanish,UiLanguage::English}) {
        setUiLanguage(language);ImGui::GetIO().DisplaySize={1000,700};
        for(int frame=0;frame<3;++frame) {
            ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
            ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({1000,700});ImGui::Begin("GPU cache / RC9.12");
            if(!frame)ImGui::OpenPopup("##previewDiagnostics");
            ImGui::SetNextWindowPos({530,75});ImGui::SetNextWindowSize({455,585});scene.drawPreviewTools(&renderer);
            scene.composeMonitorPreview(host,ImGui::GetWindowDrawList(),{25,150},1.5f,2300,nullptr,nullptr);
            ImGui::End();ImGui::Render();renderer.beginFrame(1000,700,.02f,.02f,.03f);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());scene.m_layerPostContexts.clear();
        }
        check(renderer.screenshot((dir/(language==UiLanguage::Spanish ? "group-cache-es.png":"group-cache-en.png")).u8string(),1000,700),
            "group cache diagnostics capture renders in ES and EN");
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
        ImGui::Begin("GPU cache / RC9.12");
        if(ImGui::BeginPopup("##previewDiagnostics")){ImGui::CloseCurrentPopup();ImGui::EndPopup();}
        ImGui::End();ImGui::Render();
    }
    ImGui::GetIO().DisplaySize=oldDisplay;setUiLanguage(UiLanguage::Spanish);
    scene.releaseLayerResources(&renderer);renderer.invalidateCompoundCache();
}
