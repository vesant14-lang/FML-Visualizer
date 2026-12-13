#pragma once
#include "../fml_app/VisualizerWidgets.hpp"
#include "../../third_party/stb_image.h"
namespace fml {
int VisualizerEditor::effectPhaseGalleryCheck(VisualizerHost& host,GlRenderer& renderer,const std::filesystem::path& dir) {
    int failures=0;
    const auto check=[&](bool ok,const std::string& name){std::printf("%s: %s\n",ok ? "OK" : "FAIL",name.c_str());failures+=!ok;};
    const auto closePixels=[](const auto& a,const auto& b) {
        if(a.size()!=b.size() || a.empty()) return false;
        for(size_t i=0;i<a.size();++i) if(std::abs(int(a[i])-int(b[i]))>2) return false;
        return true;
    };
    VisualizerEditor demo;demo.resetProject(10000,false);demo.m_canvasWidth=640;demo.m_canvasHeight=360;
    demo.m_orderedEffects=true;demo.addGradient();demo.addText();demo.m_defaultFont="C:/Windows/Fonts/segoeui.ttf";
    demo.m_layers[0].color={{.025f,.06f,.13f,1}};demo.m_layers[0].gradientColor={{.1f,.025f,.17f,1}};
    demo.m_layers[1].fontSource=demo.m_defaultFont;demo.m_layers[1].text="FML / LIGHT";demo.m_layers[1].fontSize=52;
    demo.m_layers[1].x=320;demo.m_layers[1].y=180;
    for(auto& l:demo.m_layers) {l.startMs=0;l.endMs=10000;}
    std::vector<unsigned char> base,active,replayed,neutral,disabled;
    check(demo.renderFrameRgba(host,1500,640,360,base),"effect audit baseline");
    for(const auto& descriptor:fxCatalog()) {
        auto e=demo.makeEffect(descriptor.type,0,10000);
        e.beatSync=false;e.audioBand=EffectAudioBand::Off;e.patternId=-1;e.triggerLaneId=-1;
        demo.m_masterEffects={e};++demo.m_effectHistoryRevision;
        const bool rendered=demo.renderFrameRgba(host,1500,640,360,active);
        ++demo.m_effectHistoryRevision;
        const bool again=demo.renderFrameRgba(host,1500,640,360,replayed);
        check(rendered && again && active==replayed,std::string("catalogue render/replay: ")+descriptor.id);
        demo.m_masterEffects[0].amount=0;++demo.m_effectHistoryRevision;
        const bool zero=demo.renderFrameRgba(host,1500,640,360,neutral);
        check(zero && closePixels(base,neutral),std::string("catalogue zero intensity: ")+descriptor.id);
        demo.m_masterEffects[0].amount=e.amount;demo.m_masterEffects[0].enabled=false;
        check(demo.renderFrameRgba(host,1500,640,360,disabled) && closePixels(base,disabled),
            std::string("catalogue bypass: ")+descriptor.id);
    }
    demo.m_masterEffects.clear();
    check(demo.renderFrameRgba(host,1500,640,360,base),"frame controls reference");
    const auto pixelNear=[&](int x,int y,const std::vector<unsigned char>& a,int sx,int sy,const std::vector<unsigned char>& b) {
        if(a.size()!=640*360*4 || b.size()!=a.size()) return false;
        for(int c=0;c<4;++c) if(std::abs(int(a[(y*640+x)*4+c])-int(b[(sy*640+sx)*4+c]))>2) return false;
        return true;
    };
    const auto capture=[&](const char* name) {
        check(demo.renderFrameRgba(host,1500,1280,720,active) &&
            stbi_write_png((dir/name).u8string().c_str(),1280,720,4,active.data(),1280*4)!=0,name);
    };
    for(int axis=0;axis<3;++axis) for(int flip=0;flip<2;++flip) {
        auto mirror=demo.makeEffect(EffectType::Mirror,0,10000);
        mirror.params[0]=float(axis);mirror.params[2]=float(flip);demo.m_masterEffects={mirror};
        bool valid=demo.renderFrameRgba(host,1500,640,360,active);
        for(int y=20;y<340;y+=23) for(int x=20;x<620;x+=31) {
            const int sx=axis==1 ? x : flip ? 639-x : std::min(x,639-x);
            // Legacy fold chooses lower framebuffer Y, i.e. bottom document half.
            const int sy=axis==0 ? y : flip ? 359-y : std::max(y,359-y);
            valid=valid && pixelNear(x,y,active,sx,sy,base);
        }
        check(valid,"mirror axis "+std::to_string(axis)+" full flip "+std::to_string(flip));
        if(flip==0) capture(axis==0 ? "mirror-x.png" : axis==1 ? "mirror-y.png" : "mirror-xy.png");
    }
    for(int mode=0;mode<3;++mode) {
        auto bars=demo.makeEffect(EffectType::BlackBars,0,10000);bars.amount=.3f;bars.params[0]=float(mode);
        demo.m_masterEffects={bars};check(demo.renderFrameRgba(host,1500,640,360,active),"bars render");
        const auto black=[&](int x,int y){const auto i=(y*640+x)*4;return active[i]==0 && active[i+1]==0 && active[i+2]==0 && active[i+3]==255;};
        check(pixelNear(320,180,active,320,180,base) &&
            (mode==1 ? pixelNear(320,10,active,320,10,base) : black(320,10)) &&
            (mode==0 ? pixelNear(10,180,active,10,180,base) : black(10,180)),"bars orientation and unchanged opening");
        capture(mode==0 ? "barras-arriba-abajo.png" : mode==1 ? "barras-laterales.png" : "barras-cuatro-lados.png");
        demo.m_masterEffects[0].params[1]=0;
        check(demo.renderFrameRgba(host,1500,640,360,active) && closePixels(base,active),"bars opacity zero is identity");
        demo.m_masterEffects[0].params[1]=1;demo.m_masterEffects[0].amount=1;
        check(demo.renderFrameRgba(host,1500,640,360,active) && black(320,180),"bars amount one closes screen");
    }
    auto bars=demo.makeEffect(EffectType::BlackBars,0,10000);
    bars.keys={{EffectProperty::Amount,0,0,0},{EffectProperty::Amount,1000,.4f,0}};
    demo.m_masterEffects={bars};const auto barsDoc=demo.serializeDocumentText();
    check(demo.applyDocumentText(barsDoc) && demo.m_masterEffects.back().type==EffectType::BlackBars &&
        std::abs(demo.evaluateEffectAmount(demo.m_masterEffects.back(),500)-.2f)<.001f,"bars amount keyframes survive save/load");
    auto tv=demo.makeEffect(EffectType::TubeTV,0,10000);tv.params[0]=28;
    demo.m_masterEffects={tv};capture("tv-tubo-ondulacion.png");
    check(demo.renderFrameRgba(host,1500,640,360,active) && demo.renderFrameRgba(host,1800,640,360,replayed) &&
        active!=replayed,"TV wave moves with timeline time");
    auto glitch=demo.makeEffect(EffectType::Glitch,0,10000);glitch.params[9]=.55f;glitch.amount=.8f;
    glitch.beatSync=false;glitch.audioBand=EffectAudioBand::Off;
    demo.m_masterEffects={glitch};capture("glitch-renovado.png");
    check(demo.renderFrameRgba(host,1500,640,360,active) && active!=base,"glitch displaces the real image");
    demo.m_masterEffects[0].params[1]=0;demo.m_masterEffects[0].params[2]=0;
    check(demo.renderFrameRgba(host,1500,640,360,active) && closePixels(base,active),"glitch zero axis weights preserve image");
    for(int mode=0;mode<3;++mode) {
        auto blur=demo.makeEffect(EffectType::Blur,0,10000);blur.amount=12;
        blur.params[0]=mode==2 ? 0.f : 1.f;blur.params[1]=mode==1 ? 0.f : 1.f;
        demo.m_masterEffects={blur};capture(mode==0 ? "blur-ambos.png" : mode==1 ? "blur-horizontal.png" : "blur-vertical.png");
        demo.m_masterEffects[0].params[0]=demo.m_masterEffects[0].params[1]=0;
        check(demo.renderFrameRgba(host,1500,640,360,active) && closePixels(base,active),"blur zero axes is identity");
    }
    demo.m_masterEffects.clear();
    // One compositing contract regardless of whether an identity filter exists.
    for(auto blend:{BlendMode::Normal,BlendMode::Add,BlendMode::Screen,BlendMode::Multiply})
        for(float opacity:{0.f,.5f,1.f}) for(bool background:{false,true}) {
            demo.m_layers[0].visible=background;demo.m_background={{0,0,0,0}};
            auto& layer=demo.m_layers[1];layer.blend=blend;layer.opacity=opacity;layer.effects.clear();
            const bool baseline=demo.renderFrameRgba(host,1500,320,180,base);
            auto fx=demo.makeEffect(EffectType::ColourWash,0,10000);fx.amount=0;layer.effects={fx};
            check(baseline && demo.renderFrameRgba(host,1500,320,180,neutral) && closePixels(base,neutral),
                "blend identity filter mode="+std::to_string(int(blend))+" opacity="+std::to_string(opacity)+" background="+std::to_string(background));
        }
    demo.m_layers[0].visible=true;demo.m_layers[1].opacity=1;demo.m_layers[1].blend=BlendMode::Normal;demo.m_layers[1].effects.clear();
    demo.selectLayer(1);demo.groupSelection();const int group=demo.m_layers[demo.m_selected].id;
    auto wash=demo.makeEffect(EffectType::ColourWash,0,10000);
    wash.params[9]=1;wash.params[10]=.05f;wash.params[11]=.45f;
    demo.m_layers[demo.m_selected].effects={wash};
    check(!demo.effectMasterOnly(EffectType::BeatParticles) && !demo.effectMasterOnly(EffectType::Ripple) &&
        !demo.effectMasterOnly(EffectType::BeatFlash) && demo.effectMasterOnly(EffectType::Camera3D),
        "group effect scopes allow generators and retain global 3D camera routing");
    demo.m_layers[demo.m_selected].effects.clear();
    check(demo.renderFrameRgba(host,1500,640,360,base),"group effect baseline");
    demo.m_layers[demo.layerIndexById(group)].effects={wash};
    check(demo.renderFrameRgba(host,1500,640,360,active) && active!=base,"group colour effect processes child composition");
    bool outside=active.size()==base.size();
    if(outside) for(int y=0;y<45;++y) for(int x=0;x<640;++x) for(int c=0;c<4;++c)
        outside=outside && std::abs(int(active[(y*640+x)*4+c])-int(base[(y*640+x)*4+c]))<=2;
    check(outside,"group colour does not grade background outside its children");
    auto particles=demo.makeEffect(EffectType::BeatParticles,0,10000);
    particles.beatSync=false;particles.audioBand=EffectAudioBand::Off;particles.amount=1;
    particles.params[0]=90;particles.params[1]=1.8f;particles.params[2]=2.2f;particles.params[3]=70;
    particles.params[4]=.5f;particles.particleLife=2.7f;particles.particleRadius=100;
    particles.particleDesign.shape=1;particles.particleDesign.stretch=3;
    particles.particleDesign.colorOverLife=true;particles.particleDesign.endColor={{1,.12f,.55f,0}};
    demo.m_layers[demo.layerIndexById(group)].effects={particles};
    check(demo.renderFrameRgba(host,1500,640,360,active) && active!=base,"group particle generator renders instead of being silently skipped");
    auto bloom=demo.makeEffect(EffectType::Bloom,0,10000);bloom.params[0]=2.2f;bloom.params[1]=24;bloom.params[2]=.25f;
    demo.m_layers[demo.layerIndexById(group)].effects={particles,bloom,wash};
    for(int variant=0;variant<3;++variant) {
        auto& effects=demo.m_layers[demo.layerIndexById(group)].effects;
        effects[0].particleDesign.shape=variant;effects[0].particleDesign.emitterShape=variant;
        effects[0].particleDesign.stretch=variant==0 ? 1.f : 3.f;
        effects[2].params[9]=variant==1 ? .15f : 1.f;effects[2].params[10]=variant==1 ? .4f : .05f;effects[2].params[11]=variant==1 ? 1.f : .45f;
        const char* names[]={"particulas-luz-rosa.png","particulas-chispas-azules.png","particulas-diamantes.png"};
        const bool ok=demo.renderFrameRgba(host,1800,1280,720,active);
        check(ok && stbi_write_png((dir/names[variant]).u8string().c_str(),1280,720,4,active.data(),1280*4)!=0,names[variant]);
    }
    // The actual production curve widget, with mouse events (not a drawn mockup).
    const auto savedDocument=serializeDocumentText();const float savedPlayhead=m_playheadMs;
    Effect probe=makeEffect(EffectType::Exposure,0,1000);
    probe.keys={{EffectProperty::Amount,0,0,0},{EffectProperty::Amount,1000,1,0}};
    int curve=0;ImVec2 comboAt{},hoverAt{};bool changed=false;
    const char* names[]={uiText("Linear"),uiText("Smooth"),uiText("Ease in"),uiText("Ease out"),uiText("Ease in-out"),uiText("Elastic"),uiText("Bounce")};
    for(int frame=0;frame<55;++frame) {
        auto& io=ImGui::GetIO();io.DeltaTime=1.f/30;io.MouseDrawCursor=true;
        if(frame==2) io.AddMousePosEvent(comboAt.x,comboAt.y);
        if(frame==3) io.AddMouseButtonEvent(ImGuiMouseButton_Left,true);
        if(frame==4) io.AddMouseButtonEvent(ImGuiMouseButton_Left,false);
        if(frame==7) io.AddMousePosEvent(hoverAt.x,hoverAt.y);
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
        ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({1600,1000});draw(host);
        ImGui::SetNextWindowPos({880,190});ImGui::SetNextWindowSize({390,135});
        ImGui::Begin("Curvas / presets - prueba del control real",nullptr,ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoCollapse);
        ImGui::TextWrapped("Hover: curva real, sin cambiar el documento.");
        ImGui::SetNextItemWidth(330);
        changed|=vizui::curveCombo("##capture-curve",&curve,names,7,[&](int kind,float t) {
            probe.keys[0].easing=kind;return evaluateEffectProperty(probe,EffectProperty::Amount,t*1000);
        });
        if(frame==1) {
            const auto lo=ImGui::GetItemRectMin(),hi=ImGui::GetItemRectMax();
            comboAt={(lo.x+hi.x)*.5f,(lo.y+hi.y)*.5f};
            hoverAt={lo.x+80,hi.y+ImGui::GetStyle().WindowPadding.y+ImGui::GetTextLineHeightWithSpacing()*2.5f};
        }
        ImGui::End();ImGui::Render();renderer.beginFrame(1600,1000,.035f,.04f,.055f);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if(frame==30 || frame==48) check(renderer.screenshot((dir/(frame==30 ? "hover-curva-a.png" : "hover-curva-b.png")).u8string(),1600,1000),"capture animated curve hover");
    }
    check(!changed && m_playheadMs==savedPlayhead && serializeDocumentText()==savedDocument,"curve hover leaves key values document and playhead unchanged");
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true);
    ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::Render();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);ImGui::GetIO().MouseDrawCursor=false;
    demo.releaseLayerResources(&renderer);
    demo.resetProject(10000,false);demo.m_canvasWidth=640;demo.m_canvasHeight=360;
    demo.m_orderedEffects=true;demo.addGradient();demo.addText();
    demo.m_layers[1].fontSource="C:/Windows/Fonts/segoeui.ttf";demo.m_layers[1].text="CURVE";
    demo.m_layers[1].fontSize=60;demo.m_layers[1].x=320;demo.m_layers[1].y=180;
    for(auto& l:demo.m_layers){l.startMs=0;l.endMs=10000;}
    const int property=int(LayerProperty::X);
    demo.m_layers[1].tracks[property].keys={{0,130,0},{2000,510,0}};
    demo.m_selected=1;demo.m_selectedEffectId=-1;demo.m_playheadMs=1000;
    VisualizerHost paused=host;paused.positionMs=[] {return 1000.;};paused.playing=[] {return false;};
    paused.seek=[](double){std::fprintf(stderr,"FAIL: hover sought transport\n");};
    demo.syncTextLayers(paused);
    const auto unchanged=demo.serializeDocumentText();const bool unchangedDirty=demo.m_dirty;
    const auto undoCount=demo.m_undoStack.size();
    std::vector<unsigned char> exportBefore,exportAfter;
    check(demo.renderFrameRgba(paused,1000,640,360,exportBefore),"hover baseline export");
    // Exercise the real widget callback and monitor composition, not a mock
    // animation. The media/playhead stays fixed throughout both sequences.
    for(int mode=0;mode<2;++mode) {
        for(int frame=0;frame<66;++frame) {
            demo.m_layerPostContexts.clear();
            auto& io=ImGui::GetIO();io.DisplaySize={1600,1000};io.DeltaTime=1.f/30;
            io.AddMousePosEvent(110,110);
            ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
            ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({1600,1000});
            ImGui::Begin("Paused hover integration",nullptr,ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoCollapse);
            ImGui::TextUnformatted(mode==0 ? "Paused effect audition / independent UI clock" : "Paused curve audition / selected object");
            ImGui::SetCursorScreenPos({100,100});ImGui::InvisibleButton("curve-preset",{210,32});
            auto from=demo.m_layers[1].tracks[property].keys[0],to=demo.m_layers[1].tracks[property].keys[1];
            if(mode==1) vizui::curveHoverPreview("Ease in",[&](float t){return sampleCurveTrack({{0,0,2},{1,1,0}},t,0);},
                [&]{demo.requestCurveHover(demo.m_layers[1].id,-1,property,from,to,2);});
            auto* d=ImGui::GetWindowDrawList();const ImVec2 origin{80,250};
            d->AddRectFilled(origin,{720,610},IM_COL32(10,12,22,255));d->PushClipRect(origin,{720,610},true);
            demo.composeMonitorPreview(paused,d,origin,1,1000,nullptr,nullptr);
            if(mode==0){demo.m_effectBrowserVisible=true;demo.queueEffectPreviewCapture(paused,d,origin,1);}
            d->PopClipRect();ImGui::End();
            if(mode==0) {ImGui::SetNextWindowPos({820,250});demo.drawEffectHoverPreview(paused,EffectType::TubeTV);}
            if(mode==1 && frame==40) check(demo.curveHoverActive(),"real curve hover reaches the monitor override");
            ImGui::Render();renderer.beginFrame(1600,1000,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if(frame==30 || frame==48) {
                const auto name=std::string(mode==0 ? "paused-effect-" : "paused-object-curve-")+(frame==30 ? "a.png" : "b.png");
                check(renderer.screenshot((dir/name).u8string(),1600,1000),name);
            }
        }
        int aw=0,ah=0,ac=0,bw=0,bh=0,bc=0;
        const auto prefix=std::string(mode==0 ? "paused-effect-" : "paused-object-curve-");
        auto* a=stbi_load((dir/(prefix+"a.png")).u8string().c_str(),&aw,&ah,&ac,4);
        auto* b=stbi_load((dir/(prefix+"b.png")).u8string().c_str(),&bw,&bh,&bc,4);
        int different=0,backgroundDifferent=0;
        if(a && b && aw==1600 && bw==aw && ah==1000 && bh==ah) {
            const int x0=mode==0 ? 825 : 80,x1=mode==0 ? 1140 : 720;
            for(int y=290;y<610;++y) for(int x=x0;x<x1;++x)
                for(int c=0;c<3;++c) different+=std::abs(int(a[(y*aw+x)*4+c])-int(b[(y*aw+x)*4+c]))>2;
            if(mode==0) for(int y=250;y<610;++y) for(int x=80;x<720;++x)
                for(int c=0;c<3;++c) backgroundDifferent+=a[(y*aw+x)*4+c]!=b[(y*aw+x)*4+c];
        }
        check(different>100,mode==0 ? "paused effect thumbnail changes real GPU pixels" : "hovered curve moves selected object in real GPU pixels");
        if(mode==0) check(backgroundDifferent==0,"effect audition leaves paused composition frozen");
        stbi_image_free(a);stbi_image_free(b);
    }
    check(demo.renderFrameRgba(paused,1000,640,360,exportAfter) && exportBefore==exportAfter,
        "active curve hover never leaks into exported pixels");
    check(!demo.m_curvePreviewRendering && demo.serializeDocumentText()==unchanged && demo.m_dirty==unchangedDirty &&
        demo.m_undoStack.size()==undoCount && demo.m_playheadMs==1000,"GPU hover leaves document, undo, transport and render scope untouched");
    demo.releaseLayerResources(&renderer);
    return failures;
}
}
