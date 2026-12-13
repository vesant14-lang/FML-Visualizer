for(const auto format:{ExportFormat::WebM,ExportFormat::ProRes}) {
    VisualizerEditor prep;prep.resetProject(30000,false);
    prep.m_export.format=format;prep.m_export.folder=outputDirectory;
    prep.m_export.baseName=format==ExportFormat::WebM ? "audio-prep-webm":"audio-prep-prores";
    prep.m_export.fromMs=125;prep.m_export.toMs=30125;prep.m_export.fps=60;
    prep.m_export.width=64;prep.m_export.height=36;prep.m_audioTrackNames={"Fixture"};
    prep.m_ffmpegInfo.path="must-not-start-during-audio.exe";
    auto h=host;size_t calls=0;std::uint64_t samples=0,revision=7;bool exact=true;
    h.audioSampleRate=[](){return 48000;};h.audioChannels=[](){return 2;};
    h.ownAudioReady=[](){return true;};h.audioAnalysisRevision=[&]{return revision;};
    h.renderAudioMix=[&](double ms,size_t n,const auto&,const auto&,auto& pcm) {
        exact=exact && std::abs(ms-(125.+double(samples)*1000./48000))<.00001;
        ++calls;samples+=n;pcm.assign(n*2,12);return size_t(0);
    };
    prep.beginExport(h);
    verify(prep.m_export.running && prep.m_exportAudioJob && !prep.m_ffmpeg && !calls && !prep.m_export.frame,
        "export startup defers audio mixing and encoder creation to later UI updates");
    const auto partial=prep.m_exportAudioTemp;prep.stepExport(h);
    verify(prep.m_export.running && prep.m_exportAudioJob && !prep.m_ffmpeg && !prep.m_export.frame &&
        calls>0 && calls<=32 && samples<=25600 && exact,
        "one UI update prepares bounded audio blocks at absolute times without advancing video");
    setUiLanguage(format==ExportFormat::WebM ? UiLanguage::Spanish:UiLanguage::English);
    prep.m_exportDialogOpen=true;
    for(int tick=0;tick<3;++tick) {
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
        if(!tick)ImGui::OpenPopup((std::string(uiText("Export video"))+"###vis-export").c_str());
        prep.drawExportDialog(h);ImGui::Render();
        renderer.beginFrame(width,height,.035f,.04f,.055f);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }
    verify(renderer.screenshot((outputDirectory/(format==ExportFormat::WebM ? "audio-preparation-es.png":"audio-preparation-en.png")).u8string(),width,height),
        "audio preparation progress and cancel dialog renders in both languages");
    prep.m_exportDialogOpen=false;
    ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();prep.drawExportDialog(h);ImGui::Render();
    setUiLanguage(UiLanguage::Spanish);
    const auto stoppedCalls=calls;prep.cancelExport();prep.stepExport(h);
    verify(!prep.m_export.running && !prep.m_exportAudioJob && !prep.m_ffmpeg &&
        !std::filesystem::exists(partial) && prep.m_exportAudioTemp.empty() && calls==stoppedCalls &&
        !prep.m_exportCompletion.pending,"cancel during audio preparation removes partial PCM and prevents later work");
    calls=samples=0;prep.beginExport(h);++revision;prep.stepExport(h);
    verify(!prep.m_export.running && !prep.m_exportAudioJob && !prep.m_export.error.empty() && !calls,
        "audio source revision change aborts preparation instead of mixing two different banks");
    prep.beginExport(h);h.audioChannels=[](){return 1;};prep.stepExport(h);
    verify(!prep.m_export.running && !prep.m_exportAudioJob && !prep.m_export.error.empty(),
        "format changes during preparation cannot reinterpret previously written PCM");
    h.audioChannels=[](){return 2;};prep.beginExport(h);prep.markDirty();prep.stepExport(h);
    verify(!prep.m_export.running && !prep.m_exportAudioJob && !prep.m_export.error.empty(),
        "document changes during preparation require restarting a consistent export");
    calls=samples=0;exact=true;prep.beginExport(h);
    const auto completed=prep.m_exportAudioTemp;
    for(int tick=0;tick<5000 && prep.m_export.running;++tick)prep.stepExport(h);
    verify(!prep.m_export.running && samples==1440000 && exact && !prep.m_ffmpeg &&
        !prep.m_export.error.empty() && !std::filesystem::exists(completed) && !prep.m_exportCompletion.pending,
        "resumed audio covers the whole range once and failed encoder startup cleans its complete WAV");
}
