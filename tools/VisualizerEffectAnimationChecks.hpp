#pragma once
namespace fml {
int VisualizerEditor::effectAnimationSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const std::string& name){log+=(ok ? "PASS: " : "FAIL: ")+name+"\n";failures+=!ok;};
    const auto near=[](float a,float b){return std::abs(a-b)<.001f;};
    resetProject(5000,false);
    check(int(paramProperty(11))==13 && int(EffectProperty::ColorR)==14 && int(EffectProperty::ParticleDuration)==38 && int(EffectProperty::Count)==41,"append-only properties preserve original and RC7 IDs");
    for(const auto& fx:fxCatalog()) {
        check(continuousEffectProperty(fx.type,EffectProperty::Amount),std::string("intensity curve available: ")+fx.id);
        for(const auto& spec:extraEffectSpecs(fx.type)) {
            Effect e=makeEffect(fx.type,0,5000);
            const float initial=staticEffectProperty(e,spec.property);
            check(near(evaluateEffectProperty(e,spec.property,500),initial),std::string("unkeyed fallback: ")+fx.id+" / "+spec.label);
            const float a=spec.min+(spec.max-spec.min)*.2f,b=spec.min+(spec.max-spec.min)*.8f;
            e.keys={{spec.property,0,a,0},{spec.property,1000,b,0}};
            check(near(evaluateEffectProperty(e,spec.property,250),a+(b-a)*.25f),std::string("curve interpolates: ")+fx.id+" / "+spec.label);
            const float preview=evaluateEffectProperty(e,spec.property,350);
            (void)evaluateEffectProperty(e,spec.property,4000);
            check(near(evaluateEffectProperty(e,spec.property,350),preview),"extended property seek is deterministic");
            setStaticEffectProperty(e,spec.property,a);
            check(near(staticEffectProperty(e,spec.property),a),"extended static setter targets its field, not effect amount");
        }
    }
    check(!continuousEffectProperty(EffectType::Mirror,paramProperty(0)) && !continuousEffectProperty(EffectType::Pulse,paramProperty(2)) &&
        !continuousEffectProperty(EffectType::Blur,paramProperty(5)),"mode selectors are excluded from continuous curve choices");
    Effect particles=makeEffect(EffectType::BeatParticles,0,5000);particles.particleEngine=true;particles.particleDesign.enabled=true;
    for(const auto& p:extraEffectSpecs(particles.type)) particles.keys.push_back({p.property,0,p.min,0});
    for(const auto& p:extraEffectSpecs(particles.type)) particles.keys.push_back({p.property,1000,p.max,0});
    m_masterEffects={particles};const auto document=serializeDocumentText();
    check(nlohmann::json::parse(document)["version"]==8,"new turbulence property IDs save as v8 so old readers cannot reinterpret them");
    VisualizerEditor loaded;
    check(loaded.applyDocumentText(document) && loaded.serializeDocumentText()==document,"all extended property curves roundtrip without loss");
    for(const auto& p:extraEffectSpecs(particles.type)) check(near(loaded.evaluateEffectProperty(loaded.m_masterEffects[0],p.property,250),
        evaluateEffectProperty(particles,p.property,250)),"loaded new curve retains interpolation");
    const auto design=particleDesignAt(particles,500);
    check(near(design.wind,0) && near(design.spin,0) && near(design.endColor[2],.5f),"particle design consumes motion and end colour curves");
    resetHistory();setEffectPropertyAt(m_masterEffects[0],EffectProperty::ParticleRadius,500,80);pushUndoSnapshot("Emitter radius curve");
    undo();check(serializeDocumentText()==document,"undo restores extended curves and field values");
    check(splitEffectAt(-1,0,500) && m_masterEffects.size()==2 && near(evaluateEffectPropertyBase(m_masterEffects[0],EffectProperty::ParticleRadius,500),
        evaluateEffectPropertyBase(m_masterEffects[1],EffectProperty::ParticleRadius,500)),"splitting retains the new property value at the cut");
    resetProject(5000,false);m_masterEffects={makeEffect(EffectType::Bloom,0,5000)};
    check(nlohmann::json::parse(serializeDocumentText())["version"]==2,"documents using only legacy properties remain v2");
    auto& bloom=m_masterEffects[0];bloom.animateColor=false;bloom.color={{.7f,.2f,.9f,1}};
    check(createEffectTransition(bloom,paramProperty(9),-1) && bloom.animateColor && near(bloom.params[9],.7f),"creating an RGB curve enables the real colour path without resetting the colour");
    check(bloom.keys.size()==2 && !createEffectTransition(bloom,paramProperty(9),-1),"transition helper creates two endpoints without overwriting an existing track");
    resetProject(5000,false);addText();auto& layer=m_layers.back();layer.locked=true;
    layer.effects={makeEffect(EffectType::Glow,0,5000)};
    check(!createEffectTransition(layer.effects[0],EffectProperty::ColorR,layer.id),"locked layer refuses transition creation");
    if(report) *report=log;return failures;
}

int VisualizerEditor::effectAnimationRenderCheck(VisualizerHost& host,GlRenderer& renderer,const std::filesystem::path& dir) {
    int failures=0;
    const auto check=[&](bool ok,const std::string& name){std::printf("%s: %s\n",ok ? "OK" : "FAIL",name.c_str());failures+=!ok;};
    VisualizerEditor demo;demo.resetProject(5000,false);demo.m_canvasWidth=640;demo.m_canvasHeight=360;demo.m_orderedEffects=true;
    demo.addGradient();demo.addText();demo.m_layers[0].color={{.02f,.03f,.08f,1}};demo.m_layers[0].gradientColor={{.08f,.015f,.04f,1}};
    demo.m_layers[1].fontSource="C:/Windows/Fonts/segoeui.ttf";demo.m_layers[1].text="ANIMATE";demo.m_layers[1].fontSize=70;
    demo.m_layers[1].x=320;demo.m_layers[1].y=180;
    for(auto& l:demo.m_layers){l.startMs=0;l.endMs=5000;}
    auto source=host;source.spectrumBands=[](double,size_t n){return std::vector<float>(n,.35f);};
    struct Case {EffectType type;EffectProperty property;float a,b;const char* name;};
    const Case cases[]={
        {EffectType::Bloom,paramProperty(1),4,50,"bloom-radius"},
        {EffectType::Bloom,paramProperty(2),.05f,.95f,"bloom-threshold"},
        {EffectType::Glow,EffectProperty::ColorR,0,1,"glow-red"},
        {EffectType::ColorFilter,EffectProperty::ColorB,0,1,"filter-blue"},
        {EffectType::Vignette,EffectProperty::ColorR,0,1,"vignette-red"},
        {EffectType::BeatFlash,EffectProperty::ColorR,0,1,"flash-red"},
        {EffectType::Ripple,EffectProperty::ColorB,0,1,"rings-blue"},
        {EffectType::Pulse,EffectProperty::Attack,5,180,"pulse-attack"},
        {EffectType::Pulse,EffectProperty::Decay,30,900,"pulse-decay"},
        {EffectType::Blur,EffectProperty::AudioGain,0,2,"blur-audio-gain"},
        {EffectType::BeatParticles,EffectProperty::ParticleRadius,0,140,"particle-radius"},
        {EffectType::BeatParticles,EffectProperty::ParticleLife,.2f,2,"particle-life"},
        {EffectType::BeatParticles,EffectProperty::ParticleWind,-800,800,"particle-wind"},
        {EffectType::BeatParticles,EffectProperty::ParticleStretch,1,8,"particle-stretch"},
        {EffectType::BeatParticles,EffectProperty::ParticleEndB,0,1,"particle-end-blue"},
        {EffectType::TubeTV,paramProperty(0),0,100,"tv-wave"},
        {EffectType::BlackBars,EffectProperty::Amount,0,.6f,"black-bars"},
        {EffectType::CameraZoom,EffectProperty::Amount,0,.4f,"camera-zoom"}
    };
    std::vector<unsigned char> animated,expected,low,high;
    for(const auto& c:cases) {
        auto e=demo.makeEffect(c.type,0,5000);e.beatSync=false;e.audioBand=EffectAudioBand::Off;
        if(c.type==EffectType::Glow) e.params[5]=1;
        if(c.type==EffectType::Vignette) e.params[11]=1;
        if(c.type==EffectType::Blur){e.audioBand=EffectAudioBand::Full;e.audioWeight=1;e.audioThreshold=0;}
        if(c.type==EffectType::BeatParticles) {
            e.particleEngine=true;e.particleContinuous=true;e.particleDesign.enabled=true;e.particleDesign.shape=1;
            e.particleDesign.colorOverLife=true;e.particleDesign.endColor={{1,.3f,.2f,1}};e.params[0]=40;
        }
        e.keys={{c.property,0,c.a,0},{c.property,1000,c.b,0}};
        demo.m_masterEffects={e};++demo.m_effectHistoryRevision;
        const bool render=demo.renderFrameRgba(source,250,640,360,animated);
        e.keys.clear();demo.setStaticEffectProperty(e,c.property,c.a+(c.b-c.a)*.25f);
        demo.m_masterEffects={e};++demo.m_effectHistoryRevision;
        check(render && demo.renderFrameRgba(source,250,640,360,expected) && animated==expected,std::string("curve render matches interpolated static value: ")+c.name);
        demo.setStaticEffectProperty(e,c.property,c.a);demo.m_masterEffects={e};++demo.m_effectHistoryRevision;
        const bool lo=demo.renderFrameRgba(source,250,640,360,low);
        demo.setStaticEffectProperty(e,c.property,c.b);demo.m_masterEffects={e};++demo.m_effectHistoryRevision;
        check(lo && demo.renderFrameRgba(source,250,640,360,high) && low!=high,std::string("parameter changes actual GPU pixels: ")+c.name);
        if(c.property==EffectProperty::ColorR || c.property==EffectProperty::ParticleRadius)
            check(stbi_write_png((dir/(std::string("curve-")+c.name+".png")).u8string().c_str(),640,360,4,animated.data(),640*4)!=0,"curve capture");
    }
    auto glow=demo.makeEffect(EffectType::Glow,0,5000);glow.params[5]=1;
    glow.keys={{EffectProperty::ColorR,0,.1f,2},{EffectProperty::ColorR,5000,1,0}};
    demo.m_masterEffects={glow};demo.m_selected=-1;demo.m_selectedEffectId=glow.id;
    demo.m_open=true;demo.m_advancedView=false;demo.m_playheadMs=1250;
    demo.openEffectCurveDialog(EffectProperty::ColorR);
    source.positionMs=[] {return 1250.;};source.playing=[] {return false;};
    for(int language=0;language<2;++language) {
        setUiLanguage(language ? UiLanguage::English : UiLanguage::Spanish);
        for(int frame=0;frame<4;++frame) {
            demo.m_layerPostContexts.clear();
            auto& io=ImGui::GetIO();io.DisplaySize={1600,1000};io.DeltaTime=1.f/60;io.AddMousePosEvent(-100,-100);
            ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
            ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({1600,1000});
            ImGui::Begin("Basic mode / actual effect curve controls",nullptr,ImGuiWindowFlags_NoResize);
            const ImVec2 origin{50,250};auto* d=ImGui::GetWindowDrawList();
            d->PushClipRect(origin,{690,610},true);demo.composeMonitorPreview(source,d,origin,1,1250,nullptr,nullptr);d->PopClipRect();
            ImGui::End();ImGui::SetNextWindowPos({760,80});demo.drawEffectCurveDialog(source);
            ImGui::Render();renderer.beginFrame(1600,1000,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if(frame==3) check(renderer.screenshot((dir/(language ? "effect-curves-basic-en.png" : "effect-curves-basic-es.png")).u8string(),1600,1000),"basic effect curves dialog capture");
        }
    }
    setUiLanguage(UiLanguage::Spanish);demo.releaseLayerResources(&renderer);return failures;
}
}
