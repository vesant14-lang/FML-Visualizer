{
    VisualizerEditor e;e.resetProject(10000,false);e.m_orderedEffects=true;
    e.m_canvasWidth=e.m_canvasHeight=64;e.m_fitDurationToContent=false;
    e.addGradient();auto& l=e.m_layers[0];l.startMs=0;l.endMs=10000;l.x=l.y=32;
    l.color=l.gradientColor={{.7f,.1f,.25f,1}};l.gradientFog=0;l.gradientDriftHz=0;l.fadeInMs=l.fadeOutMs=0;
    std::vector<unsigned char> original,processed,region,inverted,zero;
    verify(e.renderFrameRgba(host,500,64,64,original),"effect-region original render");
    auto effect=e.makeEffect(EffectType::Negative,0,10000);effect.audioBand=EffectAudioBand::Off;effect.amount=1;
    l.effects={effect};
    verify(e.renderFrameRgba(host,500,64,64,processed) && processed!=original,"effect-region processed reference");
    auto& mask=l.effects[0].regionMask;mask.mode=4;mask.width=mask.height=.5f;mask.feather=0;
    verify(e.renderFrameRgba(host,500,64,64,region),"effect-region rectangle renders");
    const auto samePixel=[](const auto& a,const auto& b,int x,int y,int w){if(a.size()!=b.size() || a.empty())return false;const size_t p=(size_t(y)*w+x)*4;for(int c=0;c<4;++c)if(std::abs(int(a[p+c])-int(b[p+c]))>1)return false;return true;};
    verify(samePixel(region,processed,32,32,64) && samePixel(region,original,3,3,64),"effect mask changes filter centre and preserves exterior RGBA");
    mask.inverted=true;
    verify(e.renderFrameRgba(host,500,64,64,inverted) && samePixel(inverted,original,32,32,64) && samePixel(inverted,processed,3,3,64),"effect region inversion swaps processed and original coverage");
    mask.amount=0;
    verify(e.renderFrameRgba(host,500,64,64,zero) && zero==original,"zero effect region strength bypasses filter exactly");
    mask.amount=1;mask.inverted=false;mask.mode=3;mask.width=mask.height=.6f;
    verify(e.renderFrameRgba(host,500,64,64,region) && samePixel(region,processed,32,32,64) && samePixel(region,original,15,15,64),"effect ellipse uses geometric coverage");
    mask.mode=4;mask.centerY=.25f;mask.width=1;mask.height=.25f;
    verify(e.renderFrameRgba(host,500,64,64,region) && samePixel(region,processed,32,16,64) && samePixel(region,original,32,48,64),"effect region coordinates use top-left canvas orientation");
    mask.centerY=.5f;mask.width=.75f;mask.height=.125f;mask.rotation=90;
    verify(e.renderFrameRgba(host,500,64,64,region) && samePixel(region,processed,32,16,64) && samePixel(region,original,16,32,64),"effect region free rotation uses canvas pixels");
    mask.rotation=0;mask.width=mask.height=.5f;mask.feather=8;
    verify(e.renderFrameRgba(host,500,64,64,region) && !samePixel(region,original,16,32,64) && !samePixel(region,processed,16,32,64),"effect region feather mixes boundary pixels");
    const auto saved=e.serializeDocumentText();
    verify(nlohmann::json::parse(saved)["version"]==12,"effect region requires document format 12");
    VisualizerEditor restored;
    verify(restored.applyDocumentText(saved) && restored.renderFrameRgba(host,500,64,64,zero) && zero==region,"effect region GPU result survives reopen");
    restored.releaseLayerResources(&renderer);
    e.m_storageRoot=outputDirectory/"workspace-preferences";
    e.m_libraryWidth=226;e.m_inspectorWidth=355;e.m_libraryVisible=false;e.m_basicWorkspaceSplit=.52f;
    const auto before=e.serializeDocumentText();const bool dirty=e.m_dirty;
    verify(e.saveNamedWorkspace("Montaje") && e.serializeDocumentText()==before && e.m_dirty==dirty,"saved workspace never modifies composition or dirty flag");
    e.m_libraryWidth=300;e.m_inspectorWidth=280;e.m_libraryVisible=true;e.m_basicWorkspaceSplit=.7f;
    verify(e.loadNamedWorkspace("Montaje") && e.m_libraryWidth==226 && e.m_inspectorWidth==355 && !e.m_libraryVisible && std::abs(e.m_basicWorkspaceSplit-.52f)<.001f,"named workspace restores widths, visibility and split");
    verify(!e.saveNamedWorkspace("   ") && !e.loadNamedWorkspace("Unknown"),"invalid or absent workspace is rejected");
    e.m_open=e.m_loaded=e.m_hasActiveDocument=true;e.m_welcomeVisible=false;e.m_audioAttempted=true;
    e.m_canvasWidth=1280;e.m_canvasHeight=720;e.m_documentName="Revision / herramientas de edicion";
    e.m_libraryVisible=true;e.m_inspectorVisible=true;e.m_libraryWidth=270;e.m_inspectorWidth=355;e.m_applyLayoutWidths=true;e.m_basicWorkspaceSplit=.57f;
    l.x=640;l.y=360;l.name="Fondo / region de efecto";l.effects.clear();l.fadeInMs=1500;l.fadeOutMs=2000;l.fadeInCurve=1;l.fadeOutCurve=3;
    const int fadeOwner=l.id;e.m_tool=Tool::Select;e.resetHistory();const auto beforeDrag=e.serializeDocumentText();
    for(int f=0;f<5;++f) {
        auto& input=ImGui::GetIO();input.AddMousePosEvent(f>=2?225.f:175.f,53);
        if(f==1)input.AddMouseButtonEvent(ImGuiMouseButton_Left,true);if(f==3)input.AddMouseButtonEvent(ImGuiMouseButton_Left,false);
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({700,180});ImGui::Begin("fade gesture check");
        e.finishTimelineFade();e.drawTimelineFades(0,ImGui::GetWindowDrawList(),100,600,50,80,.05f,true);ImGui::End();ImGui::Render();
    }
    verify(std::abs(e.m_layers[0].fadeInMs-2500)<1 && e.m_fadeDragLayer<0,"drag fade handle changes duration and finishes gesture");
    e.undo();verify(e.serializeDocumentText()==beforeDrag,"fade handle gesture has one complete undo");e.redo();
    int seeks=0,mixes=0;auto isolated=host;isolated.seek=[&](double){++seeks;};isolated.setTrackGain=[&](int,float){++mixes;};isolated.setTrackPan=[&](int,float){++mixes;};
    e.m_tool=Tool::Cut;const auto beforeCutPreview=e.serializeDocumentText();const auto timeBefore=e.m_playheadMs;
    ImGui::GetIO().AddMousePosEvent(200,100);ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::Begin("cut audition isolation");
    e.requestCutPreview(fadeOwner,5000,{0,0},{600,500});
    verify(e.composeCutPreview(isolated,ImGui::GetWindowDrawList(),{0,0},.1f),"paused cut audition composes selected source at requested time");
    ImGui::End();ImGui::Render();
    verify(seeks==0 && mixes==0 && e.m_playheadMs==timeBefore && e.serializeDocumentText()==beforeCutPreview,"cut audition never seeks transport, changes audio or writes document");
    e.m_tool=Tool::Select;
    e.m_defaultFont="C:/Windows/Fonts/segoeuib.ttf";
    e.addText();e.m_layers.back().text="FML / EDIT";e.m_layers.back().name="Titulo animado";e.m_layers.back().fontSize=90;e.m_layers.back().x=640;e.m_layers.back().y=360;
    e.m_layers.back().tracks[int(LayerProperty::X)].keys={{0,300,0},{8000,900,1}};
    e.m_playheadMs=3000;e.selectLayer(1);e.m_timelineZoom=.65f;e.m_tool=Tool::Select;
    const auto thumbnailSource=outputDirectory/"library-test.png";
    verify(stbi_write_png(thumbnailSource.u8string().c_str(),64,64,4,original.data(),64*4)!=0,"media thumbnail fixture saved");
    e.m_mediaLibrary.remember(thumbnailSource.u8string(),false);
    for(int mode=0;mode<4;++mode) {
        setUiLanguage(mode==2?UiLanguage::English:UiLanguage::Spanish);
        if(mode==1){e.copyLayerAttributes();e.m_multiLayers={e.m_layers[0].id};e.requestPasteAttributes();}
        if(mode==3){e.m_mediaPreviewSource=thumbnailSource.u8string();e.m_mediaPreviewVideo=false;}
        for(int f=0;f<5;++f) {
            ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
            ImGui::SetNextWindowPos({0,0},ImGuiCond_Always);ImGui::SetNextWindowSize({1600,1000},ImGuiCond_Always);
            auto previewHost=host;previewHost.positionMs=[&]{return double(e.m_playheadMs);};
            e.draw(previewHost);ImGui::Render();renderer.beginFrame(1600,1000,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if(f==4)verify(renderer.screenshot((outputDirectory/(mode==0?"editor-basico-revision.png":mode==1?"pegar-atributos.png":mode==2?"editor-basic-english.png":"biblioteca-monitor-origen.png")).u8string(),1600,1000),"editor tools approval capture");
        }
        if(mode==1){ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::ClosePopupToLevel(0,true);ImGui::EndFrame();}
    }
    setUiLanguage(UiLanguage::Spanish);
    e.releaseLayerResources(&renderer);
}
