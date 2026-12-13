// Included inside namespace fml, after the private render-target implementation.
bool VisualizerRenderTargets::restoreCompound(const std::string& key,int width,int height) {
    auto& p=*m;
    if(!p.cacheStats.enabled || key.empty() || key.size()>262144 || width<1 || height<1 ||
       size_t(width)*size_t(height)*4>Impl::cacheBudget || !p.init())return false;
    const auto clock=++p.cacheClock;
    for(auto& entry:p.compounds)if(entry.key==key) {
        entry.used=clock;++entry.encounters;
        if(entry.target.fbo && entry.target.width==width && entry.target.height==height) {
            Restore restore(p.gl);glDisable(GL_SCISSOR_TEST);
            p.gl.BindFramebuffer(GL_READ_FRAMEBUFFER,entry.target.fbo);
            p.gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,restore.state.draw);
            while(glGetError()!=GL_NO_ERROR){}
            p.gl.BlitFramebuffer(0,0,width,height,0,0,width,height,GL_COLOR_BUFFER_BIT,GL_NEAREST);
            if(glGetError()==GL_NO_ERROR){++p.cacheStats.hits;return true;}
            p.destroy(entry.target);
        }
        ++p.cacheStats.misses;return false;
    }
    auto& entry=*std::min_element(p.compounds.begin(),p.compounds.end(),[](const auto& a,const auto& b){return a.used<b.used;});
    if(!entry.key.empty())++p.cacheStats.evictions;
    p.destroy(entry.target);entry.key=key;entry.encounters=1;entry.used=clock;
    ++p.cacheStats.misses;return false;
}
void VisualizerRenderTargets::storeCompound(const std::string& key,int width,int height) {
    auto& p=*m;if(!p.cacheStats.enabled || !p.ready)return;
    for(auto& entry:p.compounds)if(entry.key==key) {
        // Two identical plans before allocating. Animated misses cost no GPU storage.
        if(entry.encounters<2 || entry.target.fbo)return;
        const size_t needed=size_t(width)*size_t(height)*4;
        if(needed>Impl::cacheBudget)return;
        const auto held=[&]{size_t n=0;for(const auto& e:p.compounds)n+=size_t(e.target.width)*e.target.height*4;return n;};
        while(held()>Impl::cacheBudget-needed) {
            Impl::CacheEntry* oldest=nullptr;
            for(auto& e:p.compounds)if(&e!=&entry && e.target.fbo && (!oldest || e.used<oldest->used))oldest=&e;
            if(!oldest)return;
            p.destroy(oldest->target);oldest->key.clear();oldest->encounters=0;oldest->used=0;++p.cacheStats.evictions;
        }
        Restore restore(p.gl);
        if(!p.target(entry.target,width,height)){p.destroy(entry.target);return;}
        glDisable(GL_SCISSOR_TEST);p.gl.BindFramebuffer(GL_READ_FRAMEBUFFER,restore.state.draw);
        while(glGetError()!=GL_NO_ERROR){}
        p.gl.BlitFramebuffer(0,0,width,height,0,0,width,height,GL_COLOR_BUFFER_BIT,GL_NEAREST);
        if(glGetError()!=GL_NO_ERROR){p.destroy(entry.target);return;}
        ++p.cacheStats.stores;return;
    }
}
void VisualizerRenderTargets::clearCompounds() {
    auto& p=*m;
    for(auto& entry:p.compounds){if(entry.target.fbo)p.destroy(entry.target);entry.key.clear();entry.used=0;entry.encounters=0;}
}
void VisualizerRenderTargets::enableCompounds(bool enabled) {
    m->cacheStats.enabled=enabled;if(!enabled)clearCompounds();
}
CompoundCacheStats VisualizerRenderTargets::compoundStats() const {
    auto stats=m->cacheStats;
    for(const auto& entry:m->compounds){stats.bytes+=size_t(entry.target.width)*entry.target.height*4;stats.entries+=entry.target.fbo!=0;}
    return stats;
}
