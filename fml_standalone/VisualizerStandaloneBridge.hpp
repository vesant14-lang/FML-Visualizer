#pragma once
#include "../fml_app/Visualizer.hpp"
#include "../fml_app/VisualizerVideoRuntime.hpp"
#include "../fml_app/FileDialog.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../../third_party/json.hpp"
#include "../../third_party/stb_image_write.h"
#include <fstream>
#include <chrono>
#include <thread>
#include "VisualizerPerformanceProbe.hpp"
namespace fml {
// Thin executable adapter; keeps lifecycle and integration out of Visualizer.cpp.
class VisualizerStandaloneBridge {
public:
    static bool benchmark(VisualizerEditor& e,VisualizerHost& h,const std::filesystem::path& d) {
        int lastWidth=0;float lastAt=-1;
        return measureVisualizerPerformance(h,[&](float at,int w,int height,std::vector<unsigned char>& pixels){
            if(w!=lastWidth || std::abs(at-lastAt)>1000){e.m_parameterBandCache.clear();lastWidth=w;}
            lastAt=at;
            return e.renderFrameRgba(h,at,w,height,pixels);
        },d);
    }
    static void configure(VisualizerEditor& e,VisualizerHost& h,const std::string& ffmpeg) {
        e.m_storageRoot=h.storageRoot;e.m_contextKey=h.contextKey;
        e.m_export.fps=60;e.m_export.bitrateMbps=20;
        e.m_previewQuality=4; // Editing performance only; never serialized or used for export.
        if(e.m_video)e.m_video->proxies.store.root=h.storageRoot/"preview-proxies-v1";
        e.m_ffmpegInfo=probeFfmpeg(ffmpeg);e.m_ffmpegProbed=true;
        e.setOpen(true);
    }
    static void loaded(VisualizerEditor& e) {
        e.m_resourceReviewOpen=false;
        e.m_timelineZoom=std::clamp(float(1300./std::max(1.,e.m_durationMs*.001)/85.),e.minTimelineZoom(),24.f);
        for(int i=0;i<int(e.m_layers.size());++i)if(e.m_layers[i].type==VisualizerEditor::LayerType::Group && !e.m_layers[i].audioGroup){e.selectLayer(i);break;}
    }
    static bool exporting(const VisualizerEditor& e){return e.m_export.running;}
    static bool busy(const VisualizerEditor& e){return e.m_documentDialog && e.m_documentDialog->busy();}
    static bool failed(const VisualizerEditor& e){return e.m_postprocessFailed;}
    static void performanceReport(const VisualizerEditor& e,const std::filesystem::path& dir,const GlRenderer& renderer) {
        const auto& t=e.m_previewTelemetry;
        const auto cache=renderer.compoundCacheStats();
        std::ofstream(dir/"preview-telemetry.json")<<nlohmann::json{
            {"renderer",t.renderer},{"vendor",t.vendor},{"openGL",t.version},{"gpuTimerSupported",t.timerSupported},
            {"gpuMonitorMs",t.gpuMs},{"gpuSample",t.sample},{"gpuSampleWidth",t.width},{"gpuSampleHeight",t.height},
            {"cpuPreparationMs",e.m_previewPrepareMs},{"textureCacheBytes",t.textureBytes},{"textureCacheBudget",t.textureBudget},
            {"compoundCacheHits",cache.hits},{"compoundCacheMisses",cache.misses},{"compoundCacheBytes",cache.bytes},
            {"previewWidth",e.m_previewWidth},{"previewHeight",e.m_previewHeight},{"targetFps",e.m_adaptivePreview.targetFps},
            {"scope","Last asynchronous monitor sample, not whole-app FPS or total VRAM"}}.dump(2);
    }
    static void message(VisualizerEditor& e,const std::string& s){e.m_status=s;}
    static void close(VisualizerEditor& e) {
        if(e.m_export.running){e.m_status="Cancela o termina la exportacion antes de salir / Finish or cancel export before closing.";return;}
        if(busy(e))return;
        if(e.m_dirty)e.m_closeRequested=true;else e.m_open=false;
    }
    static void shutdown(VisualizerEditor& e,GlRenderer& r) {
        if(e.m_dirty)e.writeAutosave();
        e.releaseLayerResources(&r);
    }
    static void prepareImport(VisualizerEditor& e,VisualizerHost& h) {
        if(!e.m_hasActiveDocument)e.newDocument(h);
    }
    static bool save(VisualizerEditor& e,const std::filesystem::path& p){return e.saveProjectAs(p);}
    static bool gallery(VisualizerEditor& e,VisualizerHost& h,const std::filesystem::path& d) {
        std::vector<unsigned char> rgba,replay;nlohmann::json analysis=nlohmann::json::array();
        for(int ms:{15000,65000,110000,170000}) {
            if(ms>=e.m_durationMs)continue;
            ++e.m_effectHistoryRevision;
            if(!e.syncVideoLayersAt(h,ms,false,true) || !e.renderFrameRgba(h,float(ms),1280,720,rgba) ||
               !stbi_write_png((d/("advanced-"+std::to_string(ms)+".png")).u8string().c_str(),1280,720,4,rgba.data(),1280*4))return false;
            if(!e.renderFrameRgba(h,float(ms),1280,720,replay) || rgba!=replay)return false;
            for(const auto& l:e.m_layers)if(l.type==VisualizerEditor::LayerType::Spectrum){analysis.push_back({{"atMs",ms},{"bands",e.spectrumSourceBands(h,l,ms,48)}});break;}
        }
        std::ofstream(d/"gallery-analysis.json")<<analysis.dump(2);
        return true;
    }
    static int smoke(VisualizerEditor& e,VisualizerHost& h,const std::filesystem::path& d) {
        if(e.m_layers.empty() || e.m_audioImported.empty() || e.m_export.fps!=60)return 11;
        const auto base=e.m_projectPath.parent_path();
        for(const auto& layer:e.m_layers)if(layer.type==VisualizerEditor::LayerType::Image)
            if(std::filesystem::u8path(layer.source).lexically_normal().parent_path()!=base/"assets")return 19;
        if(std::filesystem::u8path(e.m_audioImported[0]).lexically_normal().parent_path()!=base/"assets")return 20;
        e.publishAudioClips(h);
        const auto audible=std::find_if(e.m_layers.begin(),e.m_layers.end(),[&](const auto& l){return e.feedsAudio(l);});
        const auto spectrum=std::find_if(e.m_layers.begin(),e.m_layers.end(),[](const auto& l){return l.type==VisualizerEditor::LayerType::Spectrum;});
        if(audible!=e.m_layers.end() && spectrum!=e.m_layers.end()) {
            auto probe=*spectrum;probe.spectrumSourceMode=1;probe.spectrumSourceIds={{audible->id,audible->id}};probe.spectrumSourceGains={{1,1}};
            const auto one=e.spectrumSourceBands(h,probe,30250,48);
            if(std::none_of(one.begin(),one.end(),[](float value){return value>.001f;}))return 21;
            probe.spectrumSourceGains[0]=0;
            const auto silent=e.spectrumSourceBands(h,probe,30250,48);
            if(std::any_of(silent.begin(),silent.end(),[](float value){return value!=0;}))return 22;
            probe.spectrumSourceGains[0]=1;probe.spectrumSourceMode=2;
            if(e.spectrumSourceBands(h,probe,30250,48)!=one)return 23;
            const auto second=std::find_if(e.m_layers.begin(),e.m_layers.end(),[&](const auto& l){return e.feedsAudio(l) && l.audioTrack!=audible->audioTrack;});
            if(second!=e.m_layers.end() && e.m_audioTrackNames.size()==2) {
                probe.spectrumSourceIds[1]=second->id;
                const auto pair=e.spectrumSourceBands(h,probe,30250,48);
                probe.spectrumSourceMode=0;
                if(pair!=e.spectrumSourceBands(h,probe,30250,48))return 24;
            }
        }
        const auto before=e.serializeDocumentText();
        if(!e.saveProjectAs(d/"roundtrip.fmlviz") || !e.saveProject())return 12;
        VisualizerEditor restored;restored.m_projectPath=d/"roundtrip.fmlviz";
        if(!restored.loadProject() || restored.m_export.fps!=60 || restored.m_layers.size()!=e.m_layers.size())return 13;
        for(size_t i=0;i<e.m_layers.size();++i) {
            const auto& a=e.m_layers[i];const auto& b=restored.m_layers[i];
            if(a.spectrumSourceMode!=b.spectrumSourceMode || a.spectrumSourceIds!=b.spectrumSourceIds || a.spectrumSourceGains!=b.spectrumSourceGains)return 25;
        }
        // A failed publish must leave the original valid document intact.
        const auto saved=e.m_projectPath;
        if(e.publishDocumentFile(d/"missing-temporary.fmlviz"))return 14;
        std::ifstream input(saved);nlohmann::json disk;input>>disk;
        if(disk.at("documentType")!="standalone-music-visualizer")return 15;
        e.m_export.format=VisualizerEditor::ExportFormat::Mp4;e.m_export.folder=d;
        e.m_export.baseName="standalone-export";e.m_export.width=320;e.m_export.height=180;
        e.m_export.fps=60;e.m_export.fromMs=30000;e.m_export.toMs=30400;e.m_export.perTick=4;
        size_t pollingYields=0;
        const auto pump=[&] {
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(120);
            while(e.m_export.running) {
                if(std::chrono::steady_clock::now()>=deadline)return false;
                const auto before=e.m_export.frame;e.stepExport(h);
                if(e.m_export.running && before==e.m_export.frame) {
                    ++pollingYields;std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
            return true;
        };
        e.beginExport(h);if(!e.m_export.running)return 16;
        if(!pump())return 30;
        if(!e.m_exportResult.ok || !e.m_exportResult.hasAudio)return 17;
        const auto mp4Path=e.m_exportResult.path;
        nlohmann::json queuedExports=nlohmann::json::array();
        const auto beforeReadbacks=h.renderer->completedReadbacks();
        const bool deferredReadback=h.renderer->asyncOffscreenAvailable(e.m_export.width,e.m_export.height);
        for(const auto format:{VisualizerEditor::ExportFormat::WebM,VisualizerEditor::ExportFormat::ProRes}) {
            e.m_export.format=format;e.m_export.baseName=format==VisualizerEditor::ExportFormat::WebM?"queued-webm":"queued-prores";
            e.beginExport(h);if(!e.m_export.running)return 28;
            if(!e.m_exportAudioJob || e.m_ffmpeg || e.m_export.audioFrames)return 31;
            if(!pump())return 30;
            if(!e.m_exportResult.ok || !e.m_exportResult.hasAudio)return 29;
            queuedExports.push_back({{"path",e.m_exportResult.path.u8string()},{"audio",true},{"ok",true}});
        }
        e.m_dirty=true;close(e);
        const auto completedReadbacks=h.renderer->completedReadbacks()-beforeReadbacks;
        if(completedReadbacks!=(deferredReadback?48u:0u))return 32;
        if(!e.m_open || !e.m_closeRequested)return 18;
        e.m_dirty=false;e.m_closeRequested=false;
        std::ofstream(d/"smoke-result.json")<<nlohmann::json{{"ok",true},{"layers",e.m_layers.size()},
            {"fpsPersisted",true},{"atomicSave",true},{"closeGuard",true},{"audioExport",true},{"relativeMedia",true},{"silentPlaybackClock",true},
            {"runtimeVideo",mp4Path.u8string()},{"queuedExports",queuedExports},{"realPcmSourceAnalysis",true},{"pollingYields",pollingYields},{"cooperativeAudioStartup",true},
            {"deferredReadback",deferredReadback},{"completedReadbacks",completedReadbacks},
            {"compoundCacheHits",h.renderer->compoundCacheStats().hits},{"compoundCacheBytes",h.renderer->compoundCacheStats().bytes}}.dump(2);
        return 0;
    }
};
}
