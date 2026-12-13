// Cooperative audio preparation: all editor/host access stays on its owner thread.
bool VisualizerEditor::beginExportAudioFile(VisualizerHost& host) {
    m_exportAudioJob.reset();
    if(!m_exportAudioTemp.empty()){std::error_code ec;fs::remove(m_exportAudioTemp,ec);}
    m_exportAudioTemp.clear();m_export.wantsAudio=false;m_export.error.clear();m_export.audioFrames=0;
    if(m_audioTrackNames.empty())return false; // Intentional silent document.
    const auto fail=[&](const char* text){m_export.error=uiText(text);return false;};
    if(!host.renderAudioMix || (host.ownAudioReady && !host.ownAudioReady()))
        return fail("Export audio is not ready. Wait for loading or remove the audio sources.");
    auto job=std::make_unique<ExportAudioJob>();
    job->rate=host.audioSampleRate ? host.audioSampleRate() : 48000;
    job->channels=host.audioChannels ? host.audioChannels() : 2;
    job->fromMs=m_export.fromMs;job->toMs=m_export.toMs;job->fps=m_export.fps;
    const double count=(double(job->toMs)-double(job->fromMs))*job->rate/1000.;
    if(!std::isfinite(count) || count<=0 || count>double(UINT32_MAX) || job->rate<=0 || job->channels<=0)
        return fail("Audio exceeds the PCM WAV format limits.");
    std::uint32_t bytes=0;
    if(!audio::pcm16WaveLayout(job->rate,job->channels,std::uint64_t(count),bytes))
        return fail("Audio exceeds the PCM WAV format limits.");
    std::error_code ec;fs::create_directories(m_export.folder,ec);
    if(ec)return fail("Could not create the destination folder");
    publishAudioClips(host);
    job->documentRevision=m_effectHistoryRevision;
    job->audioRevision=host.audioAnalysisRevision ? host.audioAnalysisRevision() : 0;
    job->tracks=m_audioTrackNames;job->gains.resize(job->tracks.size());job->pans.resize(job->tracks.size());
    const auto wav=uniqueExportPath(m_export.folder,m_export.baseName+".exportando",".wav");
    std::string error;
    if(!job->writer.open(wav,job->rate,job->channels,std::uint64_t(count),
        std::max(1,job->rate/std::max(1,job->fps)),error))return fail(error.c_str());
    m_exportAudioTemp=wav;m_exportAudioJob=std::move(job);return true;
}
bool VisualizerEditor::stepExportAudioFile(VisualizerHost& host) {
    if(!m_exportAudioJob)return m_export.wantsAudio;
    auto& job=*m_exportAudioJob;
    if(!host.renderAudioMix || (host.ownAudioReady && !host.ownAudioReady())) {
        m_export.error=uiText("Export audio is not ready. Wait for loading or remove the audio sources.");return false;
    }
    if(job.rate!=(host.audioSampleRate ? host.audioSampleRate() : 48000) ||
       job.channels!=(host.audioChannels ? host.audioChannels() : 2) ||
       job.tracks!=m_audioTrackNames || job.documentRevision!=m_effectHistoryRevision ||
       job.audioRevision!=(host.audioAnalysisRevision ? host.audioAnalysisRevision() : 0) ||
       job.fromMs!=m_export.fromMs || job.toMs!=m_export.toMs || job.fps!=m_export.fps) {
        m_export.error=uiText("Audio or project changed during preparation. Restart the export.");return false;
    }
    std::string error;
    const auto state=job.writer.step([&](std::uint64_t at,size_t frames,std::vector<short>& pcm) {
        const double time=double(job.fromMs)+double(at)*1000./job.rate;
        for(size_t i=0;i<job.gains.size();++i) {
            job.gains[i]=audioTrackGainAt(int(i),float(time));
            job.pans[i]=audioTrackPanAt(int(i),float(time));
        }
        host.renderAudioMix(time,frames,job.gains,job.pans,pcm);
    },error);
    m_export.audioFrames=std::int64_t(job.writer.writtenFrames());
    if(state==audio::WaveWriteState::Failed){m_export.error=uiText(error.c_str());return false;}
    if(state==audio::WaveWriteState::Pending)return false;
    m_export.wantsAudio=true;m_exportAudioJob.reset();return true;
}
// Synchronous convenience for offline checks; the interactive export never loops here.
bool VisualizerEditor::writeExportAudioFile(VisualizerHost& host) {
    if(!beginExportAudioFile(host))return false;
    while(m_exportAudioJob && m_export.error.empty())stepExportAudioFile(host);
    if(!m_export.error.empty()) {
        m_exportAudioJob.reset();std::error_code ec;fs::remove(m_exportAudioTemp,ec);m_exportAudioTemp.clear();return false;
    }
    return m_export.wantsAudio;
}
void VisualizerEditor::cancelExport(GlRenderer* renderer) {
    if(renderer)renderer->releaseOffscreenFrame();
    m_exportGpuPending=false;std::vector<unsigned char>().swap(m_exportPixels);
    m_exportCompletion.cancel();m_export.running=false;m_exportAudioJob.reset();
    if(m_mp4)m_mp4->abort();m_mp4.reset();
    if(m_ffmpeg)m_ffmpeg->abort();m_ffmpeg.reset();
    std::error_code ec;fs::remove(m_export.tempPath,ec);
    if(!m_exportAudioTemp.empty()){fs::remove(m_exportAudioTemp,ec);m_exportAudioTemp.clear();}
}
