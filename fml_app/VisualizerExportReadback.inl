// Keep one exact frame across UI updates and encoder backpressure. No render replay.
int VisualizerEditor::prepareExportPixels(VisualizerHost& host,float atMs) {
    if(!m_exportPixels.empty())return 1;
    if(!host.renderer){m_export.error=uiText("Could not render the frame");return -1;}
    if(m_exportGpuPending) {
        const auto state=host.renderer->pollOffscreenFrame(m_exportPixels);
        if(state==GlRenderer::ReadbackStatus::Pending)return 0;
        m_exportGpuPending=false;
        if(state==GlRenderer::ReadbackStatus::Ready)return 1;
        m_export.error=uiText("Could not read the GPU frame. Export stopped.");return -1;
    }
    if(!prepareGameplayExport(host,atMs,m_export.error) || !syncVideoLayersAt(host,double(atMs),false,true))return -1;
    const bool deferred=(m_export.format==ExportFormat::WebM || m_export.format==ExportFormat::ProRes) &&
        host.renderer->asyncOffscreenAvailable(m_export.width,m_export.height);
    if(!renderFrameRgba(host,atMs,m_export.width,m_export.height,m_exportPixels,deferred)) {
        m_export.error=uiText("Could not render the frame");return -1;
    }
    if(deferred){m_exportGpuPending=true;return 0;}
    return 1;
}
