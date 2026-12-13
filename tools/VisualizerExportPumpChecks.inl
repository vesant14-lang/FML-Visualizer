for(const auto format:{ExportFormat::WebM,ExportFormat::ProRes}) {
    VisualizerEditor pumping;pumping.resetProject(1000,false);pumping.addGameplay();
    pumping.m_export.format=format;pumping.m_export.width=512;pumping.m_export.height=1024;
    pumping.m_export.total=4;pumping.m_export.frame=0;pumping.m_export.running=true;
    pumping.m_ffmpeg=std::make_unique<FfmpegPipe>();
    std::string error;
    const auto helper=std::filesystem::absolute("build/fml_queuecheck.exe").u8string();
    bool filled=pumping.m_ffmpeg->open(helper,{"--child","stall"},error);
    std::vector<unsigned char> frame(2*1024*1024,23);
    for(int i=0;i<3 && filled;++i)filled=pumping.m_ffmpeg->tryWrite(frame.data(),frame.size(),error)==FfmpegQueueState::Ready;
    verify(filled,"editor pump fixture fills a bounded stalled encoder queue");
    if(filled) {
        auto h=host;int preparationCalls=0;
        h.prepareGameplayExportFrame=[&](double,std::string&){++preparationCalls;return false;};
        const auto start=std::chrono::steady_clock::now();pumping.stepExport(h);
        verify(pumping.m_export.running && pumping.m_export.frame==0 && preparationCalls==0 &&
            pumping.m_ffmpeg && pumping.m_ffmpeg->queueStats().acceptedPackets==3 &&
            std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<.5,
            "full encoder queue yields before gameplay, decode or rendering and preserves the frame clock");
        pumping.m_export.frame=pumping.m_export.total;
        const auto finish=std::chrono::steady_clock::now();pumping.stepExport(h);
        verify(pumping.m_export.running && !pumping.m_exportResult.ok && !pumping.m_exportCompletion.pending &&
            std::chrono::duration<double>(std::chrono::steady_clock::now()-finish).count()<.5,
            "pending encoder close yields without publishing output or arming completion actions");
    }
    if(pumping.m_ffmpeg)pumping.m_ffmpeg->abort();
    if(filled && pumping.m_ffmpeg) {
        const auto name=format==ExportFormat::WebM ? "webm-pump":"prores-pump";
        pumping.m_export.tempPath=outputDirectory/(std::string(name)+".partial");
        pumping.m_export.finalPath=outputDirectory/(std::string(name)+".previous");
        pumping.m_exportAudioTemp=outputDirectory/(std::string(name)+".audio-temp");
        const auto audioTemp=pumping.m_exportAudioTemp;
        std::ofstream(pumping.m_export.tempPath)<<"partial";
        std::ofstream(pumping.m_export.finalPath)<<"previous";
        std::ofstream(audioTemp)<<"audio";
        pumping.m_export.frame=0;pumping.m_export.running=true;pumping.stepExport(host);
        verify(!pumping.m_export.running && !pumping.m_ffmpeg && !pumping.m_export.error.empty() &&
            !std::filesystem::exists(pumping.m_export.tempPath) && !std::filesystem::exists(audioTemp) &&
            std::filesystem::file_size(pumping.m_export.finalPath)==8 && !pumping.m_exportCompletion.pending,
            "failed encoder cleans only its partial output and audio, preserving previous exports");
    }
    pumping.m_ffmpeg.reset();pumping.m_export.running=false;
}
