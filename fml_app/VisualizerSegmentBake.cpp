#include "Visualizer.hpp"
#include "VisualizerBakeJob.hpp"
#include "VisualizerVideoRuntime.hpp"
#include "UiText.hpp"
#include "../fml_core/Hash.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../../third_party/json.hpp"
#include "../../third_party/stb_image_write.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../../third_party/imgui/imgui_impl_opengl3.h"
#include <chrono>
#include <algorithm>
#include <fstream>
namespace fml {
namespace fs=std::filesystem;
struct VisualizerEditor::BakeRuntime {
    struct Entry {int owner=0;std::string id,identity;viz::BakeSpec spec;uint64_t bytes=0,used=0;std::string texture;uint64_t uploaded=~uint64_t(0);int frameSeen=-1;};
    fs::path root;std::vector<Entry> entries;viz::BakeJob job;viz::BakeReader reader;
    std::unique_ptr<VideoRuntime> video=std::make_unique<VideoRuntime>();
    std::vector<std::string> retiredTextures;std::string cachedSources;double checkedSources=-1;
    std::vector<unsigned char> rgba,bgra;std::string texture,readerId,identity,status,cachedDocument;
    int owner=-1,height=360,fps=60,waiting=0;float from=0,to=0;
    double cursor=0,end=0;uint64_t budget=4ull*1024*1024*1024,audioRevision=0,serial=0,revision=~uint64_t(0),uploaded=~uint64_t(0),hits=0;
    bool queued=false,enabled=true;Entry pending;
    explicit BakeRuntime(fs::path path):root(std::move(path)){
        video->readers.limit=2;
        std::error_code ec;const auto index=root/"index.json";
        if(!viz::bake_detail::plain(index,false)||fs::file_size(index,ec)>1048576||ec)return;
        try{std::ifstream in(index);auto j=nlohmann::json::parse(in);
            if(j.value("version",0)!=1||!j["entries"].is_array()||j["entries"].size()>2048)return;
            for(const auto& v:j["entries"]){Entry e;e.owner=v.at("owner");e.id=v.at("id");e.identity=v.at("identity");
                e.spec={v.at("width"),v.at("height"),v.at("fps"),1,v.at("from"),v.at("to")};e.bytes=v.at("bytes");
                const auto plan=viz::planBake(e.spec,e.identity.size(),budget);
                const auto file=root/(e.id+".bake")/"frames.rgba";
                if(e.owner>0 && viz::bake_detail::safeId(e.id) && plan && plan->totalBytes==e.bytes && viz::bake_detail::plain(file,false) && fs::file_size(file,ec)==e.bytes && !ec)entries.push_back(std::move(e));}
        }catch(...){entries.clear();}
    }
    uint64_t bytes()const{uint64_t b=0;for(const auto& e:entries)b+=e.bytes;return b;}
    void save() {
        nlohmann::json j={{"version",1},{"entries",nlohmann::json::array()}};
        for(const auto& e:entries)j["entries"].push_back({{"owner",e.owner},{"id",e.id},{"identity",e.identity},{"width",e.spec.width},{"height",e.spec.height},{"fps",e.spec.fpsNum},{"from",e.spec.fromUs},{"to",e.spec.toUs},{"bytes",e.bytes}});
        const auto temp=root/"index.pending";{std::ofstream out(temp,std::ios::binary);out<<j.dump();out.close();if(!out)return;}
#ifdef _WIN32
        MoveFileExW(temp.c_str(),(root/"index.json").c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
#else
        std::error_code ec;fs::rename(temp,root/"index.json",ec);
#endif
    }
    bool erase(Entry& e) {
        const auto folder=root/(e.id+".bake"),file=folder/"frames.rgba";
        if(!viz::bake_detail::safeId(e.id)||!viz::bake_detail::safeRoot(root)||!viz::bake_detail::plain(folder,true))return false;
        std::error_code ec;if(!fs::exists(file,ec))return true;
        if(!viz::bake_detail::plain(file,false))return false;
        fs::remove(file,ec);if(ec)return false;fs::remove(folder,ec);return true;
    }
    bool reserve(uint64_t needed) {
        reader.close();readerId.clear();
        while((bytes()+needed>budget || entries.size()>=2048) && !entries.empty()){
            const auto i=std::min_element(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.used<b.used;});
            if(!erase(*i))return false;if(!i->texture.empty())retiredTextures.push_back(i->texture);entries.erase(i);
        }
        return bytes()+needed<=budget;
    }
};
std::string VisualizerEditor::bakeIdentity(int owner)const {
    if(!m_bakes)return {};
    auto& b=*m_bakes;
    const bool changed=b.revision!=m_effectHistoryRevision;
    if(b.revision!=m_effectHistoryRevision) {
        auto j=nlohmann::json::parse(serializeDocumentText());
        j.erase("documentName");j.erase("exportSettings");j.erase("exportRange");
        for(auto& l:j["layers"]){l.erase("naturalWidth");l.erase("naturalHeight");l.erase("videoDurationMs");}
        b.cachedDocument=sha256Hex(j.dump());b.revision=m_effectHistoryRevision;
    }
    std::string identity="compound-preview-v1:"+std::to_string(owner)+":"+b.cachedDocument+":"+m_contextKey;
    const double now=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if(changed || b.queued || b.checkedSources<0 || now-b.checkedSources>.5) {
    std::string sources;
    for(const auto& l:m_layers)for(const auto* source:{&l.source,&l.fontSource})if(!source->empty()){
        std::error_code ec;const auto p=fs::u8path(*source);const auto size=fs::file_size(p,ec);
        const auto stamp=fs::last_write_time(p,ec);
        sources+="|"+*source+":"+std::to_string(ec?0:size)+":"+std::to_string(ec?0:stamp.time_since_epoch().count());
    }
    for(const auto& source:m_audioImported){std::error_code ec;const auto p=fs::u8path(source);const auto size=fs::file_size(p,ec);const auto stamp=fs::last_write_time(p,ec);
        sources+="|"+source+":"+std::to_string(ec?0:size)+":"+std::to_string(ec?0:stamp.time_since_epoch().count());}
    b.cachedSources=std::move(sources);b.checkedSources=now;
    }
    identity+=b.cachedSources;
    return sha256Hex(identity);
}
bool VisualizerEditor::beginCompoundBake(int id,double begin,double end,int height,int fps) {
    const int i=layerIndexById(id);
    if(i<0||!m_layers[i].compound||m_layers[i].audioGroup||m_layers[i].blend!=BlendMode::Normal||m_export.running||m_storageRoot.empty())return false;
    if(!std::isfinite(begin)||!std::isfinite(end)||end<=begin||height<64||height>1080||fps<1||fps>60)return false;
    for(const auto& l:m_layers)if(l.id==id||descendantOf(l.id,id)){
        if(l.type==LayerType::Gameplay){m_status=uiText("Live gameplay cannot be baked. Use an imported clip.");return false;}
        for(const auto& e:l.effects)if(e.type==EffectType::Feedback){m_status=uiText("Feedback needs live history and cannot use segmented baking.");return false;}
    }
    if(!m_bakes)m_bakes=std::make_shared<BakeRuntime>(fs::absolute(m_storageRoot/"compound-bakes-v1"));
    auto& b=*m_bakes;b.job.cancel();
    std::error_code ec;for(auto p=b.root.parent_path();!p.empty();p=p.parent_path()){if(fs::exists(p,ec)&&!viz::bake_detail::plain(p,true))return false;if(p==p.parent_path())break;}
    fs::create_directories(b.root,ec);if(ec||!viz::bake_detail::safeRoot(b.root))return false;
    b.owner=id;b.height=std::min(height,m_canvasHeight);b.fps=fps;
    b.cursor=std::ceil(std::max(begin,double(m_layers[i].startMs))*fps/1000.)*1000./fps;
    b.end=std::min(end,double(m_layers[i].endMs));if(b.cursor>=b.end)return false;
    b.identity.clear();b.queued=true;b.waiting=0;b.status=uiText("Compound bake queued. It runs while playback is paused.");return true;
}
void VisualizerEditor::releaseBakes(GlRenderer* renderer) {
    if(!m_bakes)return;m_bakes->job.cancel();
    if(renderer)for(const auto& e:m_bakes->entries)if(!e.texture.empty())renderer->removeDynamicFrame(e.texture);
    if(renderer)for(const auto& texture:m_bakes->retiredTextures)renderer->removeDynamicFrame(texture);
    m_bakes.reset();
}
void VisualizerEditor::stepCompoundBake(VisualizerHost& host) {
    if(m_bakes && host.renderer){for(const auto& t:m_bakes->retiredTextures)host.renderer->removeDynamicFrame(t);m_bakes->retiredTextures.clear();}
    if(!m_bakes||!m_bakes->queued||m_export.running||(host.playing&&host.playing()))return;
    auto& b=*m_bakes;const int index=layerIndexById(b.owner);
    if(index<0){b.job.cancel();b.queued=false;return;}
    const auto signature=bakeIdentity(b.owner)+":audio:"+std::to_string(host.audioAnalysisRevision?host.audioAnalysisRevision():0);
    if(b.identity.empty())b.identity=signature;
    if(signature!=b.identity){b.job.cancel();b.queued=false;b.status=uiText("Bake invalidated by content or source changes. Generate it again.");return;}
    if(b.job.status()!=viz::BakeState::Pending) {
        if(b.cursor>=b.end-.001){b.queued=false;b.status=uiText("Compound bake completed. Editable layers are preserved.");b.save();return;}
        viz::BakeSpec spec{uint32_t(std::max(2,int(std::lround(double(b.height)*m_canvasWidth/m_canvasHeight)))),uint32_t(b.height),uint32_t(b.fps),1,uint64_t(std::llround(b.cursor*1000)),uint64_t(std::llround(std::min(b.end,b.cursor+1000.)*1000))};
        const auto plan=viz::planBake(spec,b.identity.size(),b.budget);
        if(!plan||!b.reserve(plan->totalBytes)){b.queued=false;b.status=uiText("The bake segment does not fit the disk budget.");return;}
        const auto nonce=std::chrono::steady_clock::now().time_since_epoch().count();
        b.pending={b.owner,sha256Hex(b.identity+std::to_string(spec.fromUs)+std::to_string(nonce)),b.identity,spec,plan->totalBytes,++b.serial};
        if(!b.job.begin(b.root,b.pending.id,spec,b.identity,b.budget)){b.queued=false;b.status=b.job.error();return;}
    }
    struct Restore {
        VisualizerEditor& e;BakeRuntime& b;std::array<float,4> bg;int parent,only;bool phase,rendering;
        ~Restore(){std::swap(e.m_video,b.video);e.m_background=bg;e.m_renderParent=parent;e.m_renderOnlyLayer=only;e.m_phasePreviewRendering=phase;e.m_bakeRendering=rendering;}
    } restore{*this,b,m_background,m_renderParent,m_renderOnlyLayer,m_phasePreviewRendering,m_bakeRendering};
    std::swap(m_video,b.video);m_bakeRendering=true;m_phasePreviewRendering=true;
    auto isolated=host;isolated.setAudioClips={};isolated.setTrackGain={};isolated.setTrackPan={};
    const auto plan=viz::planBake(b.pending.spec,b.identity.size(),b.budget);
    const auto at=plan->timeMs(b.job.completedFrames());
    syncVideoLayersAt(isolated,at,false,false);
    for(const auto& l:m_layers)if((l.id==b.owner||descendantOf(l.id,b.owner))&&l.type==LayerType::Video&&l.visible&&at>=l.startMs&&at<l.endMs&&!l.videoFrameReady) {
        if(++b.waiting>600){b.job.cancel();b.queued=false;b.status=uiText("A video frame was not ready. The editable composition remains available.");}return;
    }
    b.waiting=0;
    const auto render=[&](double time,uint32_t w,uint32_t h,std::vector<unsigned char>& rgba){
        m_background={{0,0,0,0}};m_renderParent=m_layers[layerIndexById(b.owner)].parentGroupId;m_renderOnlyLayer=b.owner;
        const bool ok=renderFrameRgba(isolated,float(time),int(w),int(h),rgba);
        m_background=restore.bg;return ok;
    };
    const auto result=b.job.step([&]{return bakeIdentity(b.owner)+":audio:"+std::to_string(host.audioAnalysisRevision?host.audioAnalysisRevision():0);},render);
    if(result==viz::BakeState::Complete){b.entries.push_back(b.pending);b.cursor=b.pending.spec.toUs*.001;b.save();}
    else if(result==viz::BakeState::Failed){b.queued=false;b.status=b.job.error();}
}
bool VisualizerEditor::drawBakedCompound(VisualizerHost& host,ImDrawList* draw,int id,const ImVec2& origin,float fit,float at) {
    if(m_bakeRendering||m_phasePreviewRendering||m_curvePreviewRendering||m_export.running||!m_monitorRendering||m_previewEffectMode!=0||!host.renderer||m_storageRoot.empty())return false;
    if(!m_bakes)m_bakes=std::make_shared<BakeRuntime>(fs::absolute(m_storageRoot/"compound-bakes-v1"));
    auto& b=*m_bakes;if(!b.enabled || b.entries.empty())return false;
    const auto identity=bakeIdentity(id)+":audio:"+std::to_string(host.audioAnalysisRevision?host.audioAnalysisRevision():0);
    for(auto& entry:b.entries)if(entry.owner==id&&entry.identity==identity&&at*1000>=entry.spec.fromUs&&at*1000<entry.spec.toUs) {
        if(b.readerId!=entry.id){b.reader.close();if(!b.reader.open(b.root,entry.id,entry.spec,entry.identity,b.budget))return false;b.readerId=entry.id;b.uploaded=~uint64_t(0);}
        const auto plan=viz::planBake(entry.spec,entry.identity.size(),b.budget);if(!plan)return false;
        const auto frame=plan->frameAt(uint64_t(std::max(0.,std::floor(double(at)*1000+.01))));if(!frame)return false;
        if(entry.texture.empty())entry.texture="::compound-bake/"+entry.id;
        if(entry.uploaded!=*frame||!host.renderer->dynamicFrameReady(entry.texture)) {
            if(!b.reader.read(*frame,b.rgba))return false;b.bgra=b.rgba;for(size_t p=0;p<b.bgra.size();p+=4)std::swap(b.bgra[p],b.bgra[p+2]);
            if(!host.renderer->uploadDynamicFrame(entry.texture,b.bgra.data(),int(entry.spec.width),int(entry.spec.height)))return false;entry.uploaded=*frame;
        }
        const auto image=host.renderer->previewImage(entry.texture);if(!image.ok)return false;
        entry.frameSeen=ImGui::GetFrameCount();
        size_t textureBytes=0;for(const auto& e:b.entries)if(!e.texture.empty())textureBytes+=size_t(e.spec.width)*e.spec.height*4;
        for(auto& e:b.entries)if(textureBytes>64ull*1024*1024 && !e.texture.empty() && e.frameSeen!=ImGui::GetFrameCount()){
            host.renderer->removeDynamicFrame(e.texture);e.texture.clear();textureBytes-=size_t(e.spec.width)*e.spec.height*4;
        }
        draw->AddImage((ImTextureID)(intptr_t)image.texture,origin,{origin.x+m_canvasWidth*fit,origin.y+m_canvasHeight*fit});entry.used=++b.serial;++b.hits;return true;
    }
    return false;
}
void VisualizerEditor::drawBakeControls(int id) {
    if(!ImGui::BeginMenu(uiText("Compound preview bake")))return;
    if(!m_bakes)m_bakes=std::make_shared<BakeRuntime>(fs::absolute(m_storageRoot/"compound-bakes-v1"));
    auto& b=*m_bakes;const int i=layerIndexById(id);
    ImGui::Checkbox(uiText("Use valid baked segments"),&b.enabled);
    if(b.owner!=id&&!b.queued){b.owner=id;b.from=m_layers[i].startMs*.001f;b.to=m_layers[i].endMs*.001f;}
    ImGui::BeginDisabled(b.queued);
    ImGui::DragFloatRange2(uiText("Bake range (s)"),&b.from,&b.to,.1f,m_layers[i].startMs*.001f,m_layers[i].endMs*.001f);
    ImGui::SliderInt(uiText("Bake preview height"),&b.height,64,1080);ImGui::SliderInt(uiText("Bake preview FPS"),&b.fps,1,60);
    int gib=int(b.budget/(1024ull*1024*1024));if(ImGui::SliderInt(uiText("Bake disk budget (GiB)"),&gib,1,16))b.budget=uint64_t(gib)*1024*1024*1024;
    const double mib=double(std::max(1,b.height))*b.height*m_canvasWidth/std::max(1,m_canvasHeight)*4*b.fps*std::max(0.f,b.to-b.from)/1048576.;
    ImGui::Text("%s: %.1f MiB",uiText("Estimated uncompressed cache"),mib);
    if(ImGui::Button(uiText("Bake selected compound")))beginCompoundBake(id,b.from*1000,b.to*1000,b.height,b.fps);
    ImGui::EndDisabled();
    if(b.queued&&ImGui::Button(uiText("Cancel compound bake"))){b.job.cancel();b.queued=false;b.status=uiText("Compound bake canceled.");}
    if(b.queued)ImGui::Text("%s: %.1f%%",uiText("Current segment"),b.job.totalFrames()?100.*b.job.completedFrames()/b.job.totalFrames():0.);
    if(!b.status.empty())ImGui::TextWrapped("%s",uiText(b.status.c_str()));
    ImGui::TextDisabled("%zu %s / %.1f MiB",b.entries.size(),uiText("segments"),double(b.bytes())/1048576.);
    if(!b.queued&&ImGui::Button(uiText("Clear known bake segments"))){b.reader.close();for(auto& e:b.entries){b.erase(e);if(!e.texture.empty())b.retiredTextures.push_back(e.texture);}b.entries.clear();b.readerId.clear();b.save();}
    ImGui::TextWrapped("%s",uiText("One-second preview segments. Playback and export take priority. Edits invalidate the cache; export always renders editable layers."));
    ImGui::EndMenu();
}
int VisualizerEditor::modernizationRenderCheck(VisualizerHost& host,GlRenderer& renderer,const fs::path& dir) {
    int failures=0;const auto check=[&](bool ok,const char* label){std::printf("%s: %s\n",ok?"OK":"FAIL",label);failures+=!ok;};
    auto compare=[](const auto& a,const auto& b,int tolerance=0){if(a.size()!=b.size()||a.empty())return false;for(size_t i=0;i<a.size();++i)if(std::abs(int(a[i])-int(b[i]))>tolerance)return false;return true;};
    auto h=host;h.playing=[](){return false;};h.audioAnalysisRevision=[](){return uint64_t(17);};
    {
        VisualizerEditor document;document.resetProject(10000,false);document.addText();document.addText();
        document.m_loaded=document.m_hasActiveDocument=true;
        document.m_projectPath=fs::absolute(dir/"active-document.fmlviz");document.resetHistory();
        document.m_layers[1].x+=10;document.markDirty();document.pushUndoSnapshot("Move");
        document.selectLayer(1);document.m_multiLayers={document.m_layers[0].id,document.m_layers[1].id};
        const auto before=document.serializeDocumentText();const auto selection=document.m_multiLayers;
        const auto depth=document.m_undoStack.size();const int selected=document.m_selected;
        auto broken=nlohmann::json::parse(before);broken["layers"][1]["endMs"]=-1;
        const auto file=dir/"invalid-late-document.fmlviz";{std::ofstream out(file);out<<broken.dump();}
        check(!document.openDocument(file) && document.serializeDocumentText()==before && document.m_selected==selected &&
            document.m_multiLayers==selection && document.m_undoStack.size()==depth && document.m_dirty,"opening an invalid file preserves the active project, selection and undo history");
        document.releaseLayerResources(&renderer);
    }
    {
        const auto source=dir/"retime-source.mp4";VisualizerEditor video;video.resetProject(1000,false);
        video.m_canvasWidth=96;video.m_canvasHeight=64;video.m_video->readers.limit=4;
        for(int i=0;i<16;++i){video.addVideo(source.u8string());video.m_layers.back().startMs=0;video.m_layers.back().endMs=1000;}
        check(video.syncVideoLayersAt(h,250,false,true) && video.m_video->readers.slots.size()==1 && video.m_video->readers.hits>=15,"sixteen real clips at the same source time decode through one shared reader");
        for(int i=0;i<16;++i)video.m_layers[i].audioSourceMs=i*10;
        check(video.syncVideoLayersAt(h,250,false,true) && video.m_video->readers.slots.size()<=4,"sixteen distinct source times export correctly with a bounded reader pool");
        TimelineVideoReader reference;std::string problem;bool correct=reference.open(source,problem);
        for(int i:{0,7,15}) {
            TimelineVideoFrame frame;std::vector<unsigned char> pixels;
            correct=reference.frameAt(250+i*10,frame,problem)&&correct;
            video.m_renderOnlyLayer=video.m_layers[i].id;
            correct=video.renderFrameRgba(h,250,96,64,pixels)&&correct;
            if(pixels.size()!=96*64*4||frame.bgra.empty())correct=false;
            else correct=correct&&std::abs(int(pixels[(32*96+48)*4])-int(frame.bgra[(frame.height/2*frame.width+frame.width/2)*4+2]))<3;
        }
        check(correct,"pooled clips keep their own source frame instead of the last reader request");
        video.releaseLayerResources(&renderer);
    }
    for(const auto type:{EffectType::Pulse,EffectType::Shake,EffectType::CameraZoom,EffectType::Bloom,EffectType::Blur,EffectType::TubeTV,EffectType::Glitch,EffectType::BeatParticles}) {
        VisualizerEditor e;e.resetProject(4000,false);e.m_canvasWidth=e.m_canvasHeight=96;e.m_orderedEffects=true;e.m_fitDurationToContent=false;
        e.m_defaultFont="C:/Windows/Fonts/segoeuib.ttf";e.addText();auto& l=e.m_layers[0];l.text="CUT";l.fontSize=25;l.x=l.y=48;l.startMs=0;l.endMs=4000;l.fadeInMs=2000;l.fadeOutMs=1000;l.fadeInCurve=2;
        l.tracks[int(LayerProperty::Rotation)].keys={{0,-25,8,{{.2f,-.3f,.7f,1.2f}}},{4000,25,0}};
        auto fx=e.makeEffect(type,0,4000);fx.audioBand=EffectAudioBand::Off;fx.beatSync=false;l.effects={fx};
        std::vector<std::vector<unsigned char>> before(7);const float times[]={500,1500,1999.99f,2000,2000.01f,2250,3250};
        bool ok=true;for(int i=0;i<7;++i)ok=e.renderFrameRgba(h,times[i],96,96,before[i])&&ok;
        ok=e.splitLayerAt(0,2000)&&ok;for(int i=0;i<7;++i){std::vector<unsigned char> after;ok=e.renderFrameRgba(h,times[i],96,96,after)&&compare(before[i],after)&&ok;}
        const auto snapshot=e.serializeDocumentText();VisualizerEditor reopened;
        ok=reopened.applyDocumentText(snapshot)&&ok;
        std::vector<unsigned char> after;ok=reopened.renderFrameRgba(h,times[6],96,96,after)&&compare(before[6],after)&&ok;
        check(ok,"cut GPU pixels and temporal effects survive split and v13 reopen");
        auto& tail=e.m_layers[1];const int id=tail.id;tail.startMs-=2000;tail.endMs-=2000;e.shiftLayerContent(tail,-2000);e.m_renderOnlyLayer=id;
        std::vector<unsigned char> moved;check(e.renderFrameRgba(h,250,96,96,moved)&&compare(before[5],moved),"moving the cut tail preserves the actual rendered animation and phase");
        reopened.releaseLayerResources(&renderer);e.releaseLayerResources(&renderer);
    }
    VisualizerEditor e;e.resetProject(2000,false);e.m_fitDurationToContent=false;e.m_canvasWidth=e.m_canvasHeight=64;e.m_orderedEffects=true;
    e.m_storageRoot=fs::absolute(dir/"segmented-bake-data");
    e.addGradient();e.m_layers[0].color=e.m_layers[0].gradientColor={{.6f,.15f,.8f,.55f}};e.m_layers[0].gradientFog=e.m_layers[0].gradientDriftHz=0;e.m_layers[0].startMs=0;e.m_layers[0].endMs=2000;
    const int child=e.m_layers[0].id;check(e.applyGroupMove({child},-1,true,"Cached compound",true),"segmented bake creates editable compound fixture");
    const int group=e.m_layers[e.m_selected].id;const auto original=e.serializeDocumentText();
    std::vector<unsigned char> live,baked,again;
    check(e.renderFrameRgba(h,500,64,64,live),"compound live reference renders");
    check(e.beginCompoundBake(group,0,2000,64,30),"compound bake queues a bounded two-segment range");
    for(int tick=0;tick<100&&e.m_bakes&&e.m_bakes->queued;++tick)e.stepCompoundBake(h);
    check(e.m_bakes&&!e.m_bakes->queued&&e.m_bakes->entries.size()==2,"cooperative bake completes and publishes two one-second segments");
    check(e.serializeDocumentText()==original,"baking preserves editable document and all layers");
    e.m_monitorRendering=true;
    const bool rendered=e.renderFrameRgba(h,500,64,64,baked);e.m_monitorRendering=false;
    check(rendered&&e.m_bakes->hits>0&&compare(live,baked,2),"monitor actually reads completed bake with transparent edge parity");
    stbi_write_png((dir/"compound-live-rc914.png").u8string().c_str(),64,64,4,live.data(),64*4);
    if(!baked.empty())stbi_write_png((dir/"compound-baked-rc914.png").u8string().c_str(),64,64,4,baked.data(),64*4);
    e.releaseBakes(&renderer);e.m_monitorRendering=true;e.renderFrameRgba(h,500,64,64,again);e.m_monitorRendering=false;
    check(e.m_bakes&&e.m_bakes->entries.size()==2&&e.m_bakes->hits>0&&compare(baked,again),"valid bake index is reusable after releasing and reopening runtime");
    e.m_layers[e.layerIndexById(child)].color[0]=.15f;e.markDirty();
    const auto hits=e.m_bakes->hits;e.m_monitorRendering=true;e.renderFrameRgba(h,500,64,64,again);e.m_monitorRendering=false;
    check(e.m_bakes->hits==hits&&!compare(baked,again),"editing source invalidates baked playback and falls back to live composition");
    check(e.beginCompoundBake(group,0,2000,64,30),"second bake begins after an edit");
    e.stepCompoundBake(h);const auto partial=e.m_bakes->root/(e.m_bakes->pending.id+".partial");
    e.m_layers[e.layerIndexById(child)].opacity=.7f;e.markDirty();e.stepCompoundBake(h);
    check(!e.m_bakes->queued&&!fs::exists(partial),"mid-bake edit cancels and removes only the owned partial segment");
    e.m_export.running=true;check(!e.beginCompoundBake(group,0,2000,64,30),"bake cannot compete with active export");e.m_export.running=false;
    e.m_bakes->budget=16384;check(e.beginCompoundBake(group,0,2000,64,30),"small-budget bake request is validated cooperatively");
    e.stepCompoundBake(h);check(!e.m_bakes->queued,"oversized segment fails cleanly within the selected disk budget");
    e.releaseLayerResources(&renderer);
    VisualizerEditor controls;controls.resetProject(8000,false);controls.m_canvasWidth=1280;controls.m_canvasHeight=720;controls.m_defaultFont="C:/Windows/Fonts/segoeuib.ttf";
    controls.m_storageRoot=fs::absolute(dir/"controls");
    controls.addGradient();controls.m_layers[0].gradientDriftHz=0;
    const int fill=controls.m_layers[0].id;
    controls.addText();controls.m_layers.back().text="FML / CACHE";controls.m_layers.back().fontSize=90;controls.m_layers.back().x=640;controls.m_layers.back().y=360;
    controls.applyGroupMove({fill,controls.m_layers.back().id},-1,true,"Preview compound",true);const int container=controls.m_layers[controls.m_selected].id;
    controls.resetHistory();controls.m_layers[controls.layerIndexById(fill)].x+=4;controls.pushUndoSnapshot("Move");
    ImVec2 historyPoint,bakePoint;
    for(int mode=0;mode<2;++mode)for(int f=0;f<6;++f) {
        auto& io=ImGui::GetIO();
        io.DisplaySize={1600,1000};io.DeltaTime=1.f/60;
        if(f==1)io.AddMousePosEvent(mode?bakePoint.x:historyPoint.x,mode?bakePoint.y:historyPoint.y);
        if(f==2)io.AddMouseButtonEvent(ImGuiMouseButton_Left,true);if(f==3)io.AddMouseButtonEvent(ImGuiMouseButton_Left,false);
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();if(f==0)ImGui::ClosePopupToLevel(0,true);
        controls.m_layerPostContexts.clear();controls.syncTextLayers(h);
        ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({1200,850});
        ImGui::Begin("FML / Native controls",nullptr,ImGuiWindowFlags_MenuBar);
        if(ImGui::BeginMenuBar()){
            controls.drawHistoryControls();if(mode==0&&f==0){const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();historyPoint={(a.x+b.x)*.5f,(a.y+b.y)*.5f};}
            controls.drawBakeControls(container);if(mode==0&&f==0){const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();bakePoint={(a.x+b.x)*.5f,(a.y+b.y)*.5f};}
            ImGui::EndMenuBar();
        }
        controls.drawCanvas(h);ImGui::End();ImGui::Render();
        renderer.beginFrame(1600,1000,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if(f==5)check(renderer.screenshot((dir/(mode?"compound-bake-controls.png":"history-budget-controls.png")).u8string(),1600,1000),"native memory and bake controls captured for review");
    }
    controls.releaseLayerResources(&renderer);return failures;
}
} // namespace fml
