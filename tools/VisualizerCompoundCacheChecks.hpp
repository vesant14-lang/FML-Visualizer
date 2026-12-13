#pragma once
#include <chrono>
namespace fml {
int VisualizerEditor::compoundCacheCheck(VisualizerHost& host,GlRenderer& renderer,const std::filesystem::path& dir) {
    int failures=0;
    const auto check=[&](bool ok,const char* name){std::printf("%s: %s\n",ok?"OK":"FAIL",name);failures+=!ok;};
    VisualizerEditor demo;demo.resetProject(10000,false);demo.m_canvasWidth=640;demo.m_canvasHeight=360;
    demo.m_orderedEffects=true;demo.addGradient();
    const int child=demo.m_layers.back().id;
    auto bloom=demo.makeEffect(EffectType::Bloom,0,10000);bloom.audioBand=EffectAudioBand::Off;bloom.beatSync=false;
    bloom.amount=.8f;bloom.bloomMultipass=true;bloom.params[1]=30;
    demo.m_layers.back().effects={bloom};demo.m_layers.back().color={{.9f,.15f,.04f,.7f}};
    check(demo.applyGroupMove({child},-1,true,"Cached composition",true),"cache fixture compound creation");
    const int group=demo.m_layers[demo.m_selected].id;
    std::vector<unsigned char> reference,first,warm,changed;
    renderer.enableCompoundCache(false);
    check(demo.renderFrameRgba(host,1000,640,360,reference),"uncached compound reference");
    renderer.enableCompoundCache(true);
    const auto before=renderer.compoundCacheStats();
    bool rendered=true;for(int i=0;i<4;++i)rendered=demo.renderFrameRgba(host,1000,640,360,warm)&&rendered;
    auto stats=renderer.compoundCacheStats();
    std::printf("CACHE TRACE warm: render=%d identical=%d hits=%llu/%llu misses=%llu stores=%llu bytes=%zu\n",
        int(rendered),int(warm==reference),(unsigned long long)stats.hits,(unsigned long long)before.hits,
        (unsigned long long)stats.misses,(unsigned long long)stats.stores,stats.bytes);
    check(rendered && warm==reference && stats.hits>before.hits,"warm compound cache preserves exact RGBA and records real hits");
    const auto across=stats.hits;
    check(demo.renderFrameRgba(host,1100,640,360,warm) && warm==reference && renderer.compoundCacheStats().hits>across,"time-independent Bloom content reuses pixels while playing");
    demo.m_layers[demo.layerIndexById(group)].rotation=12;
    const auto parentBefore=renderer.compoundCacheStats().hits;
    check(demo.renderFrameRgba(host,1100,640,360,warm) && warm!=reference && renderer.compoundCacheStats().hits>parentBefore,"container transform remains live over cached contents");
    renderer.enableCompoundCache(false);demo.renderFrameRgba(host,1100,640,360,changed);
    check(changed==warm,"live parent transform matches uncached render exactly");
    renderer.enableCompoundCache(true);
    demo.m_layers[demo.layerIndexById(child)].color[1]=.85f;
    demo.renderFrameRgba(host,1100,640,360,first);renderer.enableCompoundCache(false);
    demo.renderFrameRgba(host,1100,640,360,changed);
    check(first==changed && first!=warm,"child colour edit never reuses stale pixels");
    renderer.enableCompoundCache(true);
    demo.m_layers[demo.layerIndexById(child)].tracks[int(LayerProperty::X)].keys={{0,240,0},{4000,440,0}};
    demo.renderFrameRgba(host,1200,640,360,first);demo.renderFrameRgba(host,1800,640,360,warm);
    renderer.enableCompoundCache(false);demo.renderFrameRgba(host,1800,640,360,changed);
    check(first!=warm && warm==changed,"animated child stays live and matches uncached output");
    renderer.enableCompoundCache(true);
    demo.renderFrameRgba(host,1800,320,180,first);
    renderer.enableCompoundCache(false);demo.renderFrameRgba(host,1800,320,180,changed);
    check(first==changed,"resolution changes cannot reuse an incompatible target");
    auto feedback=demo.makeEffect(EffectType::Feedback,0,10000);feedback.amount=.6f;feedback.audioBand=EffectAudioBand::Off;
    demo.m_layers[demo.layerIndexById(child)].effects={feedback};renderer.enableCompoundCache(true);
    const auto historyHits=renderer.compoundCacheStats().hits;
    for(int i=0;i<4;++i)demo.renderFrameRgba(host,2000+i*16.f,640,360,warm);
    check(renderer.compoundCacheStats().hits==historyHits,"Feedback children bypass memoization and keep history updates");
    demo.m_layers[demo.layerIndexById(child)].effects={bloom};
    demo.m_layers[demo.layerIndexById(child)].tracks[int(LayerProperty::X)].keys.clear();
    for(int i=0;i<4;++i)demo.renderFrameRgba(host,2200,640,360,warm);
    renderer.invalidateCompoundCache();
    check(renderer.compoundCacheStats().bytes==0,"explicit resource invalidation releases cached surfaces");
    // An exact same-size texture update may keep its GL ID; it must invalidate.
    std::vector<unsigned char> pixels(16*16*4,255);
    renderer.uploadDynamicFrame("runtime:compound-cache-test",pixels.data(),16,16);
    demo.addImage("runtime:compound-cache-test");demo.m_layers.back().parentGroupId=group;
    for(int i=0;i<4;++i)demo.renderFrameRgba(host,2200,640,360,first);
    std::fill(pixels.begin(),pixels.end(),0);for(size_t i=3;i<pixels.size();i+=4)pixels[i]=255;
    renderer.uploadDynamicFrame("runtime:compound-cache-test",pixels.data(),16,16);
    check(renderer.compoundCacheStats().bytes==0,"same-ID dynamic image/text upload invalidates cached pixels");
    demo.renderFrameRgba(host,2200,640,360,warm);
    renderer.enableCompoundCache(false);demo.renderFrameRgba(host,2200,640,360,changed);
    check(warm==changed && first!=warm,"updated texture render agrees with uncached reference");
    demo.addText();const int text=demo.m_layers.back().id;
    demo.m_layers.back().x=320;demo.m_layers.back().y=180;
    demo.m_defaultFont="C:/Windows/Fonts/segoeui.ttf";demo.m_layers.back().text="BEFORE";demo.m_layers.back().parentGroupId=group;
    renderer.enableCompoundCache(true);
    for(int i=0;i<4;++i)demo.renderFrameRgba(host,2200,640,360,first);
    demo.m_layers[demo.layerIndexById(text)].text="AFTER";
    demo.renderFrameRgba(host,2200,640,360,warm);
    renderer.enableCompoundCache(false);demo.renderFrameRgba(host,2200,640,360,changed);
    check(warm==changed && first!=warm,"text edits invalidate the raster and preserve exact cached/uncached parity");
    renderer.enableCompoundCache(true);
    // End-to-end render timings include the synchronous readback, not UI FPS.
    std::vector<double> cold,hot;
    for(int round=0;round<5;++round)for(int mode=0;mode<2;++mode) {
        const bool cached=(round+mode)%2!=0;renderer.enableCompoundCache(cached);
        for(int i=0;i<3;++i)demo.renderFrameRgba(host,2200,640,360,warm);
        const auto start=std::chrono::steady_clock::now();
        bool ok=true;for(int i=0;i<8;++i)ok=demo.renderFrameRgba(host,2200,640,360,warm)&&ok;
        const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/8;
        (cached?hot:cold).push_back(ms);if(!ok)++failures;
    }
    std::sort(cold.begin(),cold.end());std::sort(hot.begin(),hot.end());
    renderer.enableCompoundCache(true);
    stats=renderer.compoundCacheStats();
    check(stats.bytes<=64u*1024u*1024u && stats.entries<=8,"compound GPU cache stays within 64 MiB and eight entries");
    stbi_write_png((dir/"compound-cache.png").u8string().c_str(),640,360,4,warm.data(),640*4);
    // Exercise admission and eviction directly on real GPU surfaces.
    renderer.invalidateCompoundCache();
    const auto evicted=renderer.compoundCacheStats().evictions;
    bool bounded=renderer.beginOffscreenFrame(2048,1024);
    if(bounded) {
        for(int i=0;i<10;++i) {
            const auto key=std::string("cache-budget-fixture-")+std::to_string(i);
            bounded=renderer.beginVisualizerIsolation(2048,1024)&&bounded;
            renderer.restoreCompoundCache(key,2048,1024);renderer.storeCompoundCache(key,2048,1024);
            renderer.restoreCompoundCache(key,2048,1024);renderer.storeCompoundCache(key,2048,1024);
            const auto budget=renderer.compoundCacheStats();
            bounded=bounded && budget.bytes<=64u*1024u*1024u && budget.entries<=8;
            bounded=renderer.endVisualizerIsolation()&&bounded;
        }
        bounded=renderer.endOffscreenFrame(changed)&&bounded;
    }
    check(bounded && renderer.compoundCacheStats().evictions>evicted,"real GPU cache evicts LRU surfaces without exceeding its budget");
    renderer.enableCompoundCache(false);
    check(renderer.compoundCacheStats().bytes==0 && renderer.compoundCacheStats().entries==0,"disabling compound cache releases all optional GPU surfaces");
    std::ofstream(dir/"compound-cache-metrics.json")<<nlohmann::json{{"uncachedMs",cold[2]},{"cachedMs",hot[2]},
        {"hits",stats.hits},{"stores",stats.stores},{"bytes",stats.bytes},{"failures",failures},
        {"scope","640x360 static compound, five medians of eight renders with readback; not editor FPS"}}.dump(2);
    renderer.enableCompoundCache(true);
    renderer.removeDynamicFrame("runtime:compound-cache-test");demo.releaseLayerResources(&renderer);
    #include "VisualizerGroupCachePhaseChecks.inl"
    #include "VisualizerBakeGpuChecks.inl"
    return failures;
}
}
