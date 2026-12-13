#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_render/TimelineVideo.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../../third_party/stb_image.h"
#include <future>
#include <chrono>
#include <unordered_map>
#include <algorithm>

namespace fml {
struct VisualizerEditor::MediaBrowserRuntime {
    struct Entry {
        int width=0,height=0,tw=0,th=0;
        double duration=0;
        std::vector<unsigned char> pixels;
        std::string texture,error;
        std::filesystem::file_time_type stamp{};
        std::uintmax_t bytes=0;
        uint64_t use=0;
    };
    std::unordered_map<std::string,Entry> entries;
    std::future<Entry> pending;
    std::string pendingKey,previewSource,previewTexture;
    uint64_t clock=0,revision=0;
    std::unique_ptr<TimelineVideo> preview;
    TimelineVideoFrame frame;
    float position=0;
    bool playing=false;
    double lastTime=0;
    std::unordered_map<std::string,viz::SourceRange> selections;
    uint64_t documentSerial=~uint64_t(0);
};
void VisualizerEditor::releaseMediaBrowser(GlRenderer* renderer) {
    if(!m_mediaBrowser)return;
    if(renderer) {
        for(const auto& p:m_mediaBrowser->entries)if(!p.second.texture.empty())renderer->removeDynamicFrame(p.second.texture);
        if(!m_mediaBrowser->previewTexture.empty())renderer->removeDynamicFrame(m_mediaBrowser->previewTexture);
    }
    m_mediaBrowser.reset();m_mediaPreviewSource.clear();m_mediaPreviewAudio=-1;
}
void VisualizerEditor::drawMediaThumbnail(VisualizerHost& host,const std::string& source,bool video,float width,float height) {
    if(!host.renderer)return;
    if(!m_mediaBrowser)m_mediaBrowser=std::make_shared<MediaBrowserRuntime>();
    auto& state=*m_mediaBrowser;
    const std::string key=(video?"V":"I")+source;
    if(state.pending.valid() && state.pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        auto result=state.pending.get();
        const auto previous=state.entries.find(state.pendingKey);
        if(previous!=state.entries.end() && !previous->second.texture.empty())host.renderer->removeDynamicFrame(previous->second.texture);
        result.use=++state.clock;
        if(!result.pixels.empty()) {
            result.texture="::media-thumb/"+std::to_string(reinterpret_cast<uintptr_t>(&state))+"/"+std::to_string(state.clock);
            if(!host.renderer->uploadDynamicFrame(result.texture,result.pixels.data(),result.tw,result.th))result.texture.clear();
            result.pixels.clear();result.pixels.shrink_to_fit();
        }
        state.entries[state.pendingKey]=std::move(result);
        while(state.entries.size()>48) {
            const auto oldest=std::min_element(state.entries.begin(),state.entries.end(),[](const auto& a,const auto& b){return a.second.use<b.second.use;});
            if(!oldest->second.texture.empty())host.renderer->removeDynamicFrame(oldest->second.texture);
            state.entries.erase(oldest);
        }
    }
    const ImVec2 start=ImGui::GetCursorScreenPos();ImGui::Dummy({width,height});
    if(!ImGui::IsItemVisible())return;
    std::error_code ec;const auto path=std::filesystem::u8path(source);
    const auto stamp=std::filesystem::last_write_time(path,ec);const auto bytes=ec?0:std::filesystem::file_size(path,ec);
    auto found=state.entries.find(key);
    const bool stale=found==state.entries.end() || found->second.stamp!=stamp || found->second.bytes!=bytes;
    if(stale && !state.pending.valid() && !ec) {
        state.pendingKey=key;
        state.pending=std::async(std::launch::async,[source,video,stamp,bytes]{
            MediaBrowserRuntime::Entry e;e.stamp=stamp;e.bytes=bytes;
            try {
                std::vector<unsigned char> image;const unsigned char* input=nullptr;
                if(video) {
                    TimelineVideoReader reader;TimelineVideoFrame frame;
                    if(!reader.open(std::filesystem::u8path(source),e.error) || !reader.frameAt(0,frame,e.error))return e;
                    e.width=frame.width;e.height=frame.height;e.duration=frame.durationMs;image=std::move(frame.bgra);input=image.data();
                } else {
                    int channels=0;
                    if(!stbi_info(source.c_str(),&e.width,&e.height,&channels) || e.width<=0 || e.height<=0 || uint64_t(e.width)*e.height>16777216) {
                        e.error="Thumbnail unavailable";return e;
                    }
                    unsigned char* decoded=stbi_load(source.c_str(),&e.width,&e.height,&channels,4);
                    if(!decoded){e.error="Thumbnail unavailable";return e;}
                    image.assign(decoded,decoded+size_t(e.width)*e.height*4);stbi_image_free(decoded);
                    for(size_t p=0;p<image.size();p+=4)std::swap(image[p],image[p+2]);input=image.data();
                }
                if(e.width<=0 || e.height<=0 || image.size()!=size_t(e.width)*e.height*4){e.error="Thumbnail unavailable";return e;}
                const float scale=std::min(160.f/e.width,90.f/e.height);
                e.tw=std::max(1,int(e.width*scale));e.th=std::max(1,int(e.height*scale));e.pixels.resize(size_t(e.tw)*e.th*4);
                for(int y=0;y<e.th;++y)for(int x=0;x<e.tw;++x) {
                    const size_t from=(size_t(std::min(e.height-1,y*e.height/e.th))*e.width+std::min(e.width-1,x*e.width/e.tw))*4;
                    std::copy_n(input+from,4,e.pixels.data()+(size_t(y)*e.tw+x)*4);
                }
            } catch(...) {e.error="Thumbnail unavailable";e.pixels.clear();}
            return e;
        });
    }
    if(found!=state.entries.end()) {
        auto& e=found->second;e.use=++state.clock;
        if(!e.texture.empty()) {
            const auto image=host.renderer->previewImage(e.texture);
            if(image.ok) {
                const float scale=std::min(width/e.tw,height/e.th);const ImVec2 size{e.tw*scale,e.th*scale};
                const ImVec2 a{start.x+(width-size.x)/2,start.y+(height-size.y)/2};
                ImGui::GetWindowDrawList()->AddImage((ImTextureID)(intptr_t)image.texture,a,{a.x+size.x,a.y+size.y});
            }
        } else ImGui::GetWindowDrawList()->AddText(start,IM_COL32(130,140,155,255),uiText(e.error.empty()?"Loading thumbnail...":e.error.c_str()));
        ImGui::TextDisabled("%d x %d | %.1f MB",e.width,e.height,double(e.bytes)/1048576.);
        if(video && e.duration>0)ImGui::TextDisabled("%.2f s",e.duration/1000.);
    } else ImGui::GetWindowDrawList()->AddText(start,IM_COL32(130,140,155,255),uiText("Loading thumbnail..."));
}
void VisualizerEditor::drawMediaSourcePreview(VisualizerHost& host) {
    if(m_mediaPreviewSource.empty() || !host.renderer)return;
    if(!m_mediaBrowser)m_mediaBrowser=std::make_shared<MediaBrowserRuntime>();auto& s=*m_mediaBrowser;
    if(s.previewSource!=m_mediaPreviewSource || s.documentSerial!=m_documentSerial) {
        s.preview.reset();s.frame={};s.position=0;s.revision=0;s.playing=false;s.previewSource=m_mediaPreviewSource;
        if(s.documentSerial!=m_documentSerial)s.selections.clear();s.documentSerial=m_documentSerial;
        if(m_mediaPreviewVideo)s.preview=std::make_unique<TimelineVideo>(std::filesystem::u8path(m_mediaPreviewSource));
        s.previewTexture="::media-source/"+std::to_string(reinterpret_cast<uintptr_t>(&s));
        host.renderer->removeDynamicFrame(s.previewTexture);
    }
    ImGui::SetNextWindowSize({800,660},ImGuiCond_FirstUseEver);bool open=true;
    if(ImGui::Begin(uiText("Source preview###media-source"),&open)) {
        const bool audio=m_mediaPreviewAudio>=0&&m_mediaPreviewAudio<int(m_audioTrackNames.size());
        ImGui::TextWrapped("%s",audio?m_audioTrackNames[m_mediaPreviewAudio].c_str():std::filesystem::u8path(m_mediaPreviewSource).filename().u8string().c_str());
        std::string source=m_mediaPreviewSource;
        if(s.selections.size()>=64&&!s.selections.count(s.previewSource))s.selections.clear();
        auto& range=s.selections[s.previewSource];
        double duration=audio&&host.trackDurationMs?host.trackDurationMs(m_mediaPreviewAudio):s.frame.durationMs;
        if(s.preview) {
            const double now=ImGui::GetTime();if(s.playing)s.position+=float(std::max(0.,now-s.lastTime)*1000);s.lastTime=now;
            if(s.frame.durationMs>0 && s.position>=s.frame.durationMs){s.position=0;s.playing=false;}
            if(ImGui::Button(uiText(s.playing?"Pause source":"Play source")))s.playing=!s.playing;
            ImGui::SameLine();ImGui::TextDisabled("%s",uiText("Silent source review; the timeline is unchanged."));
            if(s.frame.durationMs>0)ImGui::SliderFloat(uiText("Source position"),&s.position,0,float(s.frame.durationMs-1),"%.0f ms");
            s.preview->request(s.position);std::string error;const auto before=s.revision;
            if(s.preview->latestIfChanged(s.frame,s.revision,error) && (before!=s.revision || !host.renderer->dynamicFrameReady(s.previewTexture)))
                host.renderer->uploadDynamicFrame(s.previewTexture,s.frame.bgra.data(),s.frame.width,s.frame.height);
            if(!error.empty())ImGui::TextWrapped("%s",error.c_str());source=s.previewTexture;
            duration=s.frame.durationMs;
        }
        const bool timed=(audio||m_mediaPreviewVideo)&&duration>0;
        if(timed){
            if(range.durationMs<=0){range={0,duration,duration};}
            else if(range.durationMs!=duration){range.durationMs=duration;range.outMs=std::min(range.outMs,duration);if(!range.valid())range={0,duration,duration};}
            const bool fresh=!m_mediaPreviewVideo||s.frame.covers(s.position);
            const bool keys=ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)&&!ImGui::GetIO().WantTextInput&&!ImGui::IsAnyItemActive()&&!ImGui::GetIO().KeyCtrl&&!ImGui::GetIO().KeyAlt;
            if(audio)ImGui::SliderFloat(uiText("Source position"),&s.position,0,float(std::max(0.,duration-.001)),"%.0f ms");
            ImGui::BeginDisabled(!fresh);
            const bool markIn=ImGui::Button(uiText("Mark source in"))||(fresh&&keys&&ImGui::IsKeyPressed(ImGuiKey_I,false));
            ImGui::SameLine();
            const bool markOut=ImGui::Button(uiText("Mark source out"))||(fresh&&keys&&ImGui::IsKeyPressed(ImGuiKey_O,false));
            ImGui::EndDisabled();
            if(markIn)range.markIn(std::clamp(audio?double(s.position):s.frame.fromMs,0.,duration));
            if(markOut)range.markOut(std::clamp(audio?double(s.position):s.frame.toMs,0.,duration));
            ImGui::SameLine();if(ImGui::Button(uiText("Reset source range")))range={0,duration,duration};
            double in=range.inMs*.001,out=range.outMs*.001;ImGui::SetNextItemWidth(130);
            if(ImGui::InputDouble(uiText("Source in (s)"),&in,.01,.1,"%.6f"))range.inMs=in*1000;
            if(ImGui::GetContentRegionAvail().x>360)ImGui::SameLine();ImGui::SetNextItemWidth(130);
            if(ImGui::InputDouble(uiText("Source out exclusive (s)"),&out,.01,.1,"%.6f"))range.outMs=out*1000;
            if(range.valid())ImGui::Text("%s: %.3f s",uiText("Selected duration"),range.length()*.001);
            else ImGui::TextWrapped("%s",uiText("Choose a valid source range of at least 1 ms."));
            if(m_mediaPreviewVideo)ImGui::TextWrapped("%s",uiText("I / O mark the displayed source frame. Out is exclusive; marking Out includes that frame."));
            ImGui::BeginDisabled(!range.valid()||range.length()<1||m_export.running);
            if(ImGui::Button(uiText("Place selected range at playhead")))placeSourceRange(host,m_mediaPreviewSource,m_mediaPreviewVideo,m_mediaPreviewAudio,range);
            ImGui::EndDisabled();
        }else if(m_mediaPreviewVideo||audio)ImGui::TextWrapped("%s",uiText("Reading source duration..."));
        if(audio){
            if(host.trackWaveformPeaks){
                const auto peaks=host.trackWaveformPeaks(512,m_mediaPreviewAudio);
                const auto a=ImGui::GetCursorScreenPos();const ImVec2 size{std::max(1.f,ImGui::GetContentRegionAvail().x),120};ImGui::Dummy(size);
                auto* draw=ImGui::GetWindowDrawList();draw->AddRectFilled(a,{a.x+size.x,a.y+size.y},IM_COL32(25,29,39,255));
                if(duration>0&&range.valid())draw->AddRectFilled({a.x+float(range.inMs/duration)*size.x,a.y},{a.x+float(range.outMs/duration)*size.x,a.y+size.y},IM_COL32(64,100,130,150));
                for(size_t i=0;i<peaks.size();++i){const float x=a.x+float(i)*size.x/std::max(size_t(1),peaks.size()-1),v=std::clamp(std::abs(peaks[i]),0.f,1.f)*55;
                    draw->AddLine({x,a.y+60-v},{x,a.y+60+v},IM_COL32(155,221,238,240));}
            }
            ImGui::TextWrapped("%s",uiText("Silent audio source review. The timeline and its playback stay unchanged."));
        }
        const auto image=audio?GlRenderer::PreviewImage{}:host.renderer->previewImage(source);
        if(image.ok) {
            const auto space=ImGui::GetContentRegionAvail();const float scale=std::min(space.x/image.width,std::max(1.f,space.y-35)/image.height);
            ImGui::Image((ImTextureID)(intptr_t)image.texture,{image.width*scale,image.height*scale});
        } else if(!audio)ImGui::TextWrapped("%s",uiText("Loading source..."));
        if(!m_mediaPreviewVideo&&!audio&&ImGui::Button(uiText("Place source at playhead")))addImage(m_mediaPreviewSource);
    }
    ImGui::End();
    if(!open){s.preview.reset();host.renderer->removeDynamicFrame(s.previewTexture);s.previewSource.clear();m_mediaPreviewSource.clear();m_mediaPreviewAudio=-1;}
}
} // namespace fml
