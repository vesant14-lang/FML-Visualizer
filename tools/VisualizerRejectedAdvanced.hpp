#pragma once
namespace fml {
// Authored editable example, using only REJECTED's existing images/audio and native generators.
int VisualizerEditor::rejectedAdvancedCheck(VisualizerHost& host,GlRenderer& renderer,const std::filesystem::path& dir) {
    int failures=0;const auto check=[&](bool ok,const char* text){std::printf("%s: %s\n",ok?"OK":"FAIL",text);failures+=!ok;};
    const auto stage=std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
    const auto fixture=stage/"releases/FML-Visualizer-0.1-RC8/examples/REJECTED-animations.fmlviz";
    VisualizerEditor e;e.m_projectPath=fixture;std::ifstream file(fixture);std::string text((std::istreambuf_iterator<char>(file)),{});
    if(!e.applyDocumentText(text)){check(false,"advanced REJECTED source opens");return failures;}
    const auto audio=e.m_layers[e.layerIndexById(1)],background=e.m_layers[e.layerIndexById(2)],icon=e.m_layers[e.layerIndexById(3)],title=e.m_layers[e.layerIndexById(4)],compound=e.m_layers[e.layerIndexById(5)],bottom=e.m_layers[e.layerIndexById(6)],top=e.m_layers[e.layerIndexById(7)];
    const float end=float(e.m_durationMs);e.m_layers.clear();e.m_masterEffects.clear();e.m_markers.clear();e.m_nextId=200;e.m_documentName="REJECTED / ADVANCED - Ember to Ice";
    e.m_mediaLibrary.entries.clear(); // This new example carries only its own three image resources.
    e.m_advancedView=true;e.m_export.fps=60;e.m_export.width=1920;e.m_export.height=1080;e.m_export.fromMs=0;e.m_export.toMs=end;
    const auto track=[](Layer& l,LayerProperty p,std::initializer_list<PropertyKey> keys){l.tracks[int(p)].keys=keys;};
    const auto effect=[&](EffectType t,float from=0,float to=-1){auto fx=e.makeEffect(t,from,to<0?end:to);fx.audioBand=EffectAudioBand::Off;fx.beatSync=false;fx.patternId=-1;return fx;};
    e.m_layers.push_back(audio);auto bg=background;bg.effects.clear();bg.opacity=.72f;bg.name="01 / Escenario - profundidad y cambio de paleta";
    track(bg,LayerProperty::ScaleX,{{0,1.03f,1},{43000,1.12f,1},{92000,1.04f,1},{143000,1.15f,1},{end,1.05f,1}});bg.tracks[int(LayerProperty::ScaleY)]=bg.tracks[int(LayerProperty::ScaleX)];
    track(bg,LayerProperty::X,{{0,920,1},{43000,1010,1},{92000,940,1},{143000,990,1},{end,960,1}});
    auto grade=effect(EffectType::HSV);grade.params[0]=0;grade.params[1]=.85f;grade.params[2]=.9f;
    grade.keys={{paramProperty(0),0,0,1},{paramProperty(0),85000,0,1},{paramProperty(0),95000,185,1},{paramProperty(0),137000,185,1},{paramProperty(0),147000,0,1}};bg.effects.push_back(grade);
    auto blur=effect(EffectType::DirectionalBlur);blur.amount=.15f;blur.params[0]=5;blur.params[1]=90;bg.effects.push_back(blur);e.m_layers.push_back(bg);
    Layer atmosphere;atmosphere.id=e.m_nextId++;atmosphere.type=LayerType::Gradient;atmosphere.name="02 / Atmosfera - mascara eliptica";atmosphere.startMs=0;atmosphere.endMs=end;atmosphere.x=960;atmosphere.y=540;atmosphere.naturalWidth=1920;atmosphere.naturalHeight=1080;atmosphere.color={{.05f,.01f,.01f,1}};atmosphere.gradientColor={{.5f,.13f,.015f,1}};atmosphere.opacity=.23f;atmosphere.gradientAngle=90;atmosphere.mask.mode=3;atmosphere.mask.width=.92f;atmosphere.mask.height=.84f;atmosphere.mask.feather=64;e.m_layers.push_back(atmosphere);
    const float starts[]={0,43000,92000,143000};const float ends[]={44000,93000,144000,end};
    const char* chapters[]={"I - EMBER","II - OVERDRIVE","III - BLUE SIGNAL","IV - AFTERGLOW"};int previous=-1;
    for(int section=0;section<4;++section) {
        const float a=starts[section],b=ends[section];
        Layer group=compound;group.id=e.m_nextId++;group.name=std::string("Compuesto / ")+chapters[section];group.startMs=a;group.endMs=b;group.effects.clear();group.keys.clear();for(auto& t:group.tracks)t.keys.clear();group.parameterAudio.clear();group.clipMotion={};group.transition={};group.compoundFixedEnvelope=false;group.mask={};group.groupCollapsed=true;
        group.clipColorSet=true;group.clipColor=section==2?std::array<float,4>{{.18f,.55f,.85f,1}}:std::array<float,4>{{.9f,.42f,.08f,1}};
        const float size=section==1?1.04f:section==2?.92f:.97f;
        group.scaleX=group.scaleY=size;
        track(group,LayerProperty::Rotation,{{a,-.6f,1},{(a+b)*.5f,.6f,1},{b,-.4f,1}});
        group.clipMotion.phases[1]=viz::motionPreset(4,1);group.clipMotion.phases[1].scale=1.018f;group.clipMotion.phases[1].durationMs=3500;group.clipMotion.phases[1].holdMs=600;group.clipMotion.phases[1].restMs=1800;
        if(section==0){group.clipMotion.phases[0]=viz::motionPreset(4,0);group.clipMotion.phases[0].durationMs=1800;group.clipMotion.phases[0].opacity=0;group.clipMotion.phases[0].look.blur=12;}
        if(section==3){group.clipMotion.phases[2]=viz::motionPreset(7,2);group.clipMotion.phases[2].durationMs=2200;group.clipMotion.phases[2].opacity=0;}
        if(previous>=0){group.transition.type=section==2?2:4;group.transition.sourceId=previous;group.transition.durationMs=1000;group.transition.look.bloom=.15f;group.transition.look.blur=2;group.transition.look.flash=.025f;}
        viz::ParameterAudio pulse;pulse.property=int(LayerProperty::ScaleX);pulse.sourceMode=1;pulse.sourceIds={{audio.id,-1}};pulse.amount=.035f;pulse.gain=2;pulse.minimum=.5f;pulse.maximum=1.3f;pulse.releaseMs=200;
        group.parameterAudio.push_back(pulse);pulse.property=int(LayerProperty::ScaleY);group.parameterAudio.push_back(pulse);
        auto shadow=effect(EffectType::DropShadow,a,b);shadow.params[0]=22;shadow.params[2]=12;shadow.params[4]=.8f;group.effects.push_back(shadow);
        auto star=effect(EffectType::Starburst,a,b);star.params[0]=section==1?.5f:.25f;star.params[1]=35;star.params[2]=.8f;star.params[9]=1;star.params[10]=.7f;star.params[11]=.35f;group.effects.push_back(star);
        auto smear=effect(EffectType::Smudge,a,b);smear.amount=0;smear.params[0]=70;smear.params[3]=.7f;smear.keys={{EffectProperty::Amount,a,.22f,1},{EffectProperty::Amount,a+1200,0,1},{EffectProperty::Amount,b-900,0,1},{EffectProperty::Amount,b,.16f,1}};group.effects.push_back(smear);
        Layer face=icon,word=title;face.id=e.m_nextId++;word.id=e.m_nextId++;face.parentGroupId=word.parentGroupId=group.id;
        for(auto* l:{&face,&word}){l->startMs=a;l->endMs=b;l->effects.clear();l->clipMotion={};l->parameterAudio.clear();l->keys.clear();for(auto& t:l->tracks)t.keys.clear();}
        face.name="Icono / movimiento secundario";word.name="REJECTED / titulo original";
        face.x=section==2?540:960;face.y=section==2?500:388;face.scaleX=face.scaleY=section==2?1.25f:1;
        word.x=section==2?1250:960;word.y=section==2?555:735;word.scaleX=word.scaleY=section==2?.76f:1;
        track(face,LayerProperty::Y,{{a,face.y+12,1},{(a+b)*.5f,face.y-10,1},{b,face.y+12,1}});
        if(section==2){auto hsv=effect(EffectType::HSV,a,b);hsv.params[0]=175;hsv.amount=1;face.effects.push_back(hsv);}
        e.m_layers.push_back(face);e.m_layers.push_back(word);e.m_layers.push_back(group);
        e.m_markers.push_back({e.m_nextId++,a,chapters[section],group.clipColor});previous=group.id;
    }
    Layer audioVisual;audioVisual.id=e.m_nextId++;audioVisual.type=LayerType::Group;audioVisual.compound=true;audioVisual.name="Compuesto / Barras superior + inferior";audioVisual.x=960;audioVisual.y=540;audioVisual.startMs=0;audioVisual.endMs=end;audioVisual.groupCollapsed=true;audioVisual.fadeInMs=1800;audioVisual.fadeOutMs=1800;
    for(auto bars:{bottom,top}) {
        bars.id=e.m_nextId++;bars.parentGroupId=audioVisual.id;bars.spectrumBandCount=72;bars.spectrumSourceMode=1;bars.spectrumSourceIds={{audio.id,-1}};bars.spectrumSensitivity=1.9f;bars.spectrumNoiseFloor=.02f;bars.spectrumMirror=true;bars.effects.clear();bars.spectrumGlow=.15f;bars.spectrumPeakHold=true;
        for(int c=0;c<3;++c){const float warm[]={1,.56f,.12f},cool[]={.18f,.7f,1};track(bars,static_cast<LayerProperty>(int(LayerProperty::ColorR)+c),{{0,warm[c],1},{85000,warm[c],1},{95000,cool[c],1},{137000,cool[c],1},{147000,warm[c],1}});}
        e.m_layers.push_back(bars);
    }e.m_layers.push_back(audioVisual);
    for(int section=0;section<4;++section) {
        Layer label;label.id=e.m_nextId++;label.type=LayerType::Text;label.name=std::string("Rotulo / ")+chapters[section];label.text=std::string(chapters[section])+"   /   REJECTED REMIX";label.fontSource="C:/Windows/Fonts/segoeui.ttf";label.fontSize=23;label.textLetterSpacing=2;label.textAlign=1;label.color={{.9f,.85f,.75f,1}};label.x=960;label.y=section==2?846:600;label.startMs=starts[section]+1300;label.endMs=ends[section]-1000;
        label.clipMotion.phases[0]=viz::motionPreset(3,0);label.clipMotion.phases[0].durationMs=900;label.clipMotion.phases[0].y=20;label.clipMotion.phases[0].opacity=0;label.clipMotion.phases[2]=viz::motionPreset(0,2);label.clipMotion.phases[2].durationMs=750;e.m_layers.push_back(label);
    }
    auto particles=effect(EffectType::BeatParticles,12000,end-2200);particles.name="Brasas / turbulencia determinista";particles.amount=.2f;particles.params[0]=20;particles.params[1]=.35f;particles.params[2]=.7f;particles.params[3]=110;particles.params[4]=-.2f;particles.particleLife=3;particles.particleRadius=720;particles.particleContinuous=true;particles.particleSeed=42;particles.particleDesign.enabled=true;particles.particleDesign.emitterShape=3;particles.particleDesign.turbulence=25;particles.particleDesign.turbulenceHz=.5f;particles.particleDesign.colorOverLife=true;particles.particleDesign.endColor={{1,.15f,.015f,0}};e.m_masterEffects.push_back(particles);
    auto bloom=effect(EffectType::Bloom);bloom.name="Bloom calido / agudos";bloom.params[0]=.55f;bloom.params[1]=18;bloom.params[2]=.7f;bloom.params[9]=1;bloom.params[10]=.7f;bloom.params[11]=.4f;
    viz::ParameterAudio glow;glow.property=int(paramProperty(0));glow.sourceMode=1;glow.sourceIds={{audio.id,-1}};glow.lowHz=2200;glow.highHz=12000;glow.amount=.22f;glow.minimum=0;glow.maximum=1.2f;glow.releaseMs=240;bloom.parameterAudio={glow};e.m_masterEffects.push_back(bloom);
    auto vignette=effect(EffectType::Vignette);vignette.amount=.18f;e.m_masterEffects.push_back(vignette);
    auto flash=effect(EffectType::BeatFlash);flash.name="Destellos suaves / audio";flash.amount=.022f;flash.color={{1,.48f,.12f,1}};flash.audioBand=EffectAudioBand::Bass;flash.beatSync=false;flash.audioThreshold=.15f;e.m_masterEffects.push_back(flash);
    for(float at:{43000.f,92000.f,143000.f}){auto tv=effect(EffectType::TubeTV,at,at+700);tv.amount=.18f;tv.params[0]=8;tv.params[3]=0;tv.params[5]=.04f;tv.keys={{EffectProperty::Amount,at,0,1},{EffectProperty::Amount,at+180,.18f,1},{EffectProperty::Amount,at+700,0,1}};e.m_masterEffects.push_back(tv);}
    auto bars=effect(EffectType::BlackBars);bars.name="Cine / solo arriba y abajo";bars.params[0]=0;bars.amount=.065f;bars.keys={{EffectProperty::Amount,0,.25f,1},{EffectProperty::Amount,2400,.065f,1},{EffectProperty::Amount,end-2500,.065f,1},{EffectProperty::Amount,end,.5f,1}};e.m_masterEffects.push_back(bars);
    e.m_selected=e.layerIndexById(previous);e.m_playheadMs=155000;e.prepareLayerTree();e.syncTextLayers(host);
    bool links=true;for(const auto& l:e.m_layers)if(l.transition.type && e.transitionError(l))links=false;
    check(links,"advanced compound transitions have valid overlaps and sources");
    const auto document=e.serializeDocumentText();std::ofstream(dir/"REJECTED-advanced.fmlviz")<<document;
    check(nlohmann::json::parse(document)["version"]==9,"advanced example uses v9");
    VisualizerEditor reopened;reopened.m_projectPath=fixture;check(reopened.applyDocumentText(document) && reopened.m_layers.size()==e.m_layers.size(),"advanced example reopens with all clips");
    std::vector<unsigned char> pixels,replay,firstFrame;
    for(int t:{15000,65000,110000,170000}){
        check(e.renderFrameRgba(host,float(t),960,540,pixels) && stbi_write_png((dir/("advanced-"+std::to_string(t)+".png")).u8string().c_str(),960,540,4,pixels.data(),3840),"advanced scene renders with compound animation");
        bool rendered=true;for(int repeat=0;repeat<4;++repeat)rendered=e.renderFrameRgba(host,float(t),960,540,replay) && replay==pixels && rendered;
        if(t==15000)firstFrame=pixels;
        check(rendered && pixels==replay,"advanced scene deterministic on repeated render");
    }
    check(e.renderFrameRgba(host,15000,960,540,replay) && replay==firstFrame,"advanced scene returns identically after seeking");
    check(reopened.renderFrameRgba(host,15000,960,540,replay) && replay==firstFrame,"advanced scene matches saved and reopened document");
    e.releaseLayerResources(&renderer);reopened.releaseLayerResources(&renderer);return failures;
}
}
