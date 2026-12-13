// Included in stepExport's loop, before rendering or finalizing a frame.
// Busy retains the current GPU/CPU staging frame without re-rendering or advancing time.
if(m_ffmpeg && (m_export.format==ExportFormat::WebM || m_export.format==ExportFormat::ProRes)) {
    if(m_export.frame>=m_export.total) {
        std::string error;
        if(m_ffmpeg->pollFinish(error)==FfmpegFinishState::Pending)return;
        // finishExport reads the cached result; only it publishes the file and
        // arms the user's completion action after a verified successful close.
    } else {
        std::string error;
        const auto state=m_export.width>0 && m_export.height>0
            ? m_ffmpeg->writeState(size_t(m_export.width)*size_t(m_export.height)*4,error)
            : FfmpegQueueState::Failed;
        if(state==FfmpegQueueState::Busy)return;
        if(state==FfmpegQueueState::Failed) {
            m_export.error=error.empty()?std::string(uiText("Could not write the frame")):error;
            const auto log=m_ffmpeg->log();
            if(!log.empty())m_export.error+=": "+log;
            cancelExport(host.renderer);
            m_status=m_export.error;return;
        }
    }
}
