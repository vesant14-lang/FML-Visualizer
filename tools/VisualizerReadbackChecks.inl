{
    std::vector<unsigned char> pixels={20,40,60,128,7,8,9,0,1,2,3,255,30,40,50,64};
    verify(viz::normalizeReadbackPixels(pixels,2,2) && pixels==std::vector<unsigned char>({1,2,3,255,120,159,199,64,40,80,120,128,7,8,9,0}),
        "readback normalization flips rows and preserves exact straight alpha rounding");
    verify(!viz::normalizeReadbackPixels(pixels,0,2) && !viz::normalizeReadbackPixels(pixels,2,3),
        "readback normalization rejects invalid dimensions without indexing pixels");
    renderer.setAsyncReadbackEnabled(true);
    const bool supported=renderer.asyncOffscreenAvailable(63,35);
    verify(supported,"test GPU supports deferred readback");
    verify(!renderer.asyncOffscreenAvailable(8192,8192) && !renderer.asyncOffscreenAvailable(0,1),
        "deferred staging rejects zero dimensions and buffers above 64 MiB without allocation");
    VisualizerEditor scene;scene.resetProject(2000,false);scene.addGradient();
    scene.m_background={{.03f,.08f,.11f,.2f}};
    scene.m_layers[0].color={{.2f,.7f,.3f,.6f}};scene.m_layers[0].gradientColor={{.8f,.1f,.4f,.3f}};
    auto collect=[&](std::vector<unsigned char>& out) {
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        GlRenderer::ReadbackStatus state;
        do {state=renderer.pollOffscreenFrame(out);
            if(state!=GlRenderer::ReadbackStatus::Pending)return state==GlRenderer::ReadbackStatus::Ready;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }while(std::chrono::steady_clock::now()<until);
        return false;
    };
    std::vector<unsigned char> reference,async,other;
    verify(scene.renderFrameRgba(host,125,63,35,reference),"odd-sized alpha reference renders");
    if(supported) {
        const auto completed=renderer.completedReadbacks();
        verify(scene.renderFrameRgba(host,125,63,35,async,true) && async.empty() && renderer.offscreenReadbackPending(),
            "deferred submission returns without copying CPU pixels");
        verify(scene.renderFrameRgba(host,900,31,19,other),"preview may resize its framebuffer while export readback is pending");
        verify(collect(async) && async==reference && renderer.completedReadbacks()==completed+1,
            "pending capture keeps original dimensions and exact pixels despite preview framebuffer reuse");
        verify(!renderer.offscreenReadbackPending() && renderer.offscreenReadbackBytes()==63u*35*4,
            "completed readback reuses only one bounded GPU buffer");
        using Gen=void(APIENTRY*)(GLsizei,GLuint*);
        using Bind=void(APIENTRY*)(GLenum,GLuint);
        using Delete=void(APIENTRY*)(GLsizei,const GLuint*);
        auto gen=reinterpret_cast<Gen>(SDL_GL_GetProcAddress("glGenBuffers"));
        auto bind=reinterpret_cast<Bind>(SDL_GL_GetProcAddress("glBindBuffer"));
        auto remove=reinterpret_cast<Delete>(SDL_GL_GetProcAddress("glDeleteBuffers"));
        GLuint external=0;gen(1,&external);bind(0x88EB,external);
        glPixelStorei(GL_PACK_ALIGNMENT,8);glPixelStorei(GL_PACK_ROW_LENGTH,99);
        glPixelStorei(GL_PACK_SKIP_ROWS,2);glPixelStorei(GL_PACK_SKIP_PIXELS,3);
        auto stateRestored=[&] {
            GLint b=0,a=0,r=0,s=0,p=0;glGetIntegerv(0x88ED,&b);glGetIntegerv(GL_PACK_ALIGNMENT,&a);
            glGetIntegerv(GL_PACK_ROW_LENGTH,&r);glGetIntegerv(GL_PACK_SKIP_ROWS,&s);glGetIntegerv(GL_PACK_SKIP_PIXELS,&p);
            return GLuint(b)==external && a==8 && r==99 && s==2 && p==3;
        };
        verify(scene.renderFrameRgba(host,125,63,35,other) && other==reference && stateRestored(),
            "classic readback isolates and restores external pixel-pack state");
        async.clear();
        verify(scene.renderFrameRgba(host,125,63,35,async,true) && stateRestored(),
            "deferred submit restores external pixel-pack buffer and layout");
        verify(collect(async) && async==reference && stateRestored(),
            "deferred collect restores external pixel-pack state and exact alpha pixels");
        bind(0x88EB,0);remove(1,&external);glPixelStorei(GL_PACK_ALIGNMENT,4);
        glPixelStorei(GL_PACK_ROW_LENGTH,0);glPixelStorei(GL_PACK_SKIP_ROWS,0);glPixelStorei(GL_PACK_SKIP_PIXELS,0);
        async.clear();verify(scene.renderFrameRgba(host,125,63,35,async,true),"pending cancellation fixture submits");
        renderer.releaseOffscreenFrame();
        verify(!renderer.offscreenReadbackPending() && !renderer.offscreenReadbackBytes() &&
            renderer.pollOffscreenFrame(async)==GlRenderer::ReadbackStatus::Failed,
            "cancel releases GPU staging and invalidates pending capture");
        verify(scene.renderFrameRgba(host,125,63,35,async,true) && collect(async) && async==reference,
            "capture reopens safely after pending cancellation");
    }
    for(const auto format:{ExportFormat::WebM,ExportFormat::ProRes}) {
        scene.m_export.format=format;scene.m_export.width=63;scene.m_export.height=35;
        scene.m_export.frame=0;scene.m_export.running=true;
        scene.m_exportPixels.clear();renderer.setAsyncReadbackEnabled(false);
        verify(!renderer.asyncOffscreenAvailable(63,35) && scene.prepareExportPixels(host,125)==1 &&
            scene.m_exportPixels==reference && !scene.m_exportGpuPending,
            "disabled deferred transfer uses byte-identical classic fallback");
        scene.m_exportPixels.clear();renderer.setAsyncReadbackEnabled(true);
        if(supported) {
            scene.m_ffmpeg=std::make_unique<FfmpegPipe>();std::string error;
            const auto helper=std::filesystem::absolute("build/fml_queuecheck.exe").u8string();
            bool filled=scene.m_ffmpeg->open(helper,{"--child","stall"},error);
            verify(scene.prepareExportPixels(host,125)==0 && scene.m_exportGpuPending && scene.m_export.frame==0 && scene.m_exportPixels.empty(),
                "export preparation yields with frame clock unchanged while GPU request is pending");
            setUiLanguage(format==ExportFormat::WebM ? UiLanguage::Spanish:UiLanguage::English);
            scene.m_exportDialogOpen=true;scene.m_export.total=120;
            for(int tick=0;tick<3;++tick) {
                ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
                if(!tick)ImGui::OpenPopup((std::string(uiText("Export video"))+"###vis-export").c_str());
                scene.drawExportDialog(host);ImGui::Render();renderer.beginFrame(width,height,.035f,.04f,.055f);
                ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            }
            verify(renderer.screenshot((outputDirectory/(format==ExportFormat::WebM?"gpu-transfer-es.png":"gpu-transfer-en.png")).u8string(),width,height),
                "pending GPU progress and cancellation UI renders in both languages");
            scene.m_exportDialogOpen=false;
            ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();scene.drawExportDialog(host);ImGui::Render();
            setUiLanguage(UiLanguage::Spanish);
            const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);int result=0;
            do {result=scene.prepareExportPixels(host,125);if(!result)std::this_thread::sleep_for(std::chrono::milliseconds(1));}
            while(!result && std::chrono::steady_clock::now()<until);
            const auto completed=renderer.completedReadbacks();
            verify(result==1 && scene.m_exportPixels==reference && !scene.m_exportGpuPending,
                "export preparation collects exact pixels without advancing the frame");
            verify(scene.prepareExportPixels(host,900)==1 && scene.m_exportPixels==reference && renderer.completedReadbacks()==completed,
                "retry retains CPU staging without rendering effects or decoding another timestamp");
            std::vector<unsigned char> packet(2*1024*1024,4);
            for(int i=0;i<3 && filled;++i)filled=scene.m_ffmpeg->tryWrite(packet.data(),packet.size(),error)==FfmpegQueueState::Ready;
            scene.m_export.total=2;
            if(filled)scene.stepExport(host);
            verify(filled && scene.m_export.frame==0 && scene.m_exportPixels==reference && renderer.completedReadbacks()==completed,
                "full encoder queue preserves ready CPU pixels without replaying GPU work");
        }
        scene.cancelExport(host.renderer);
        verify(scene.m_exportPixels.empty() && !scene.m_exportPixels.capacity() && !scene.m_exportGpuPending && !renderer.offscreenReadbackBytes(),
            "export cancellation frees CPU and GPU staging");
    }
    renderer.setAsyncReadbackEnabled(true);scene.releaseLayerResources(&renderer);
}
