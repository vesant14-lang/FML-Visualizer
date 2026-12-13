{
    VisualizerEditor audio;audio.resetProject(1000,false);
    audio.m_export.folder=outputDirectory;audio.m_export.baseName="streamed-audio";
    audio.m_export.fromMs=125;audio.m_export.toMs=525;audio.m_export.fps=60;
    auto h=host;h.audioSampleRate=[](){return 48000;};h.audioChannels=[](){return 2;};
    h.ownAudioReady=[](){return true;};audio.m_audioTrackNames={"Fixture"};
    h.renderAudioMix=[](double,size_t n,const auto&,const auto&,auto& pcm){pcm.assign(n*2,0);return size_t(0);};
    verify(audio.writeExportAudioFile(h) && audio.m_export.wantsAudio &&
        std::filesystem::file_size(audio.m_exportAudioTemp)==76844,"silent PCM coverage is valid export audio, not a missing block");
    h.renderAudioMix=[](double,size_t n,const auto&,const auto&,auto& pcm){pcm.assign(n,0);return n;};
    verify(!audio.writeExportAudioFile(h) && !audio.m_export.error.empty() && audio.m_exportAudioTemp.empty(),
        "editor reports short audio blocks instead of preparing a truncated WAV");
    audio.m_export.format=ExportFormat::WebM;audio.m_export.width=64;audio.m_export.height=36;
    audio.m_ffmpegInfo.path="must-not-start.exe";
    audio.beginExport(h);
    audio.stepExport(h);
    verify(!audio.m_export.running && !audio.m_ffmpeg && !audio.m_export.error.empty() && !audio.m_exportCompletion.pending,
        "audio preparation failure cannot start a silent FFmpeg export or arm completion actions");
    audio.m_export.format=ExportFormat::Mp4;audio.beginExport(h);
    const bool mp4Started=audio.m_export.running;audio.stepExport(h);
    verify(mp4Started && !audio.m_export.running && !audio.m_export.error.empty() && !audio.m_mp4,
        "MP4 rejects short PCM before reading beyond the mixer buffer");
    h.ownAudioReady=[](){return false;};
    verify(!audio.writeExportAudioFile(h) && !audio.m_export.error.empty(),"unloaded audio is not silently omitted");
    audio.m_audioTrackNames.clear();
    verify(!audio.writeExportAudioFile(h) && audio.m_export.error.empty(),"documents with no audio still allow intentional silent export");
}
