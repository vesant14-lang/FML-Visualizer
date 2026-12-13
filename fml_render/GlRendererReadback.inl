bool GlRenderer::endOffscreenFrame(std::vector<unsigned char>& rgba) {
    if(!g_gl.ok || !m_offscreenFbo || m_offscreenW<=0 || m_offscreenH<=0)return false;
    bool ok=false;
    try {
        rgba.resize(size_t(m_offscreenW)*size_t(m_offscreenH)*4);
        {
            GpuFrameReadback::PackScope pack(g_gl.BindBuffer,0);
            glReadPixels(0,0,m_offscreenW,m_offscreenH,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
        }
        ok=glGetError()==GL_NO_ERROR && viz::normalizeReadbackPixels(rgba,m_offscreenW,m_offscreenH);
    }catch(...){rgba.clear();}
    g_gl.BindFramebuffer(GL_FRAMEBUFFER,0);
    glViewport(m_offscreenViewport[0],m_offscreenViewport[1],m_offscreenViewport[2],m_offscreenViewport[3]);
    return ok;
}
bool GlRenderer::asyncOffscreenAvailable(int width,int height) {
    if(!g_gl.ok)return false;
    if(!m_frameReadback)m_frameReadback=std::make_shared<GpuFrameReadback>();
    return m_frameReadback->available(width,height);
}
bool GlRenderer::endOffscreenFrameDeferred() {
    const bool ok=m_offscreenFbo && asyncOffscreenAvailable(m_offscreenW,m_offscreenH) && m_frameReadback->submit(m_offscreenW,m_offscreenH);
    g_gl.BindFramebuffer(GL_FRAMEBUFFER,0);
    glViewport(m_offscreenViewport[0],m_offscreenViewport[1],m_offscreenViewport[2],m_offscreenViewport[3]);
    return ok;
}
GlRenderer::ReadbackStatus GlRenderer::pollOffscreenFrame(std::vector<unsigned char>& rgba) {
    return m_frameReadback ? m_frameReadback->poll(rgba):ReadbackStatus::Failed;
}
bool GlRenderer::offscreenReadbackPending()const{return m_frameReadback && m_frameReadback->pending();}
size_t GlRenderer::offscreenReadbackBytes()const{return m_frameReadback ? m_frameReadback->allocatedBytes():0;}
std::uint64_t GlRenderer::completedReadbacks()const{return m_frameReadback ? m_frameReadback->completed:0;}
bool GlRenderer::asyncReadbackEnabled()const{return !m_frameReadback || m_frameReadback->enabled;}
void GlRenderer::setAsyncReadbackEnabled(bool enabled) {
    if(!m_frameReadback)m_frameReadback=std::make_shared<GpuFrameReadback>();
    m_frameReadback->enabled=enabled; // Existing request still drains if one is pending.
}
