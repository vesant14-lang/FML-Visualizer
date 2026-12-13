// Reproducible real-engine render fixture for the user's REJECTED composition.
// Exclusive executable: reuses the existing self-check access point without
// changing editor layout, production main.cpp or Visualizer.cpp.
#include "../fml_app/Visualizer.hpp"
#include "../fml_app/UiText.hpp"
#include "../../third_party/json.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../../third_party/imgui/imgui_impl_opengl3.h"
#include "../../third_party/stb_image_write.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <unordered_map>
static std::string renderMode="preview";
template<class T> static std::vector<T> readBinary(const std::filesystem::path& p) {
    std::ifstream f(p,std::ios::binary|std::ios::ate);
    if(!f) throw std::runtime_error("Missing "+p.u8string());
    const auto bytes=f.tellg();
    if(bytes<0 || size_t(bytes)%sizeof(T)) throw std::runtime_error("Invalid binary");
    std::vector<T> v(size_t(bytes)/sizeof(T));f.seekg(0);
    f.read(reinterpret_cast<char*>(v.data()),bytes);
    if(!f) throw std::runtime_error("Truncated binary");
    return v;
}
namespace fml {
int VisualizerEditor::workspaceCaptureSelfCheck(const std::filesystem::path& d) {
    nlohmann::json meta;std::ifstream(d/"analysis.json")>>meta;
    const double duration=meta.at("durationMs").get<double>();
    auto pcm=readBinary<short>(d/"audio.pcm");
    std::unordered_map<size_t,std::vector<float>> spectra;
    for(int n:{24,96,128}) spectra[n]=readBinary<float>(d/("spectrum"+std::to_string(n)+".f32"));
    const size_t analysisFrames=meta.at("analysisFrames").get<size_t>();
    for(auto& s:spectra) if(s.second.size()!=analysisFrames*s.first) return 2;
    GlRenderer renderer;std::string error;
    if(!renderer.init([](const std::string& source){return source;},&error)) {
        std::fprintf(stderr,"Renderer: %s\n",error.c_str());return 1;
    }
    VisualizerHost host;
    host.renderer=&renderer;host.durationMs=[&]{return duration;};
    host.positionMs=[&]{return double(m_playheadMs);};
    host.seek=[&](double at){m_playheadMs=float(at);};host.playing=[]{return false;};
    host.ownAudioReady=[]{return true;};
    host.loadOwnAudio=[](const std::vector<std::string>&,std::string&){return true;};
    host.audioTracks=[]{return std::vector<std::string>{"REJECTED [REMIX] - NobodyKnows"};};
    host.audioSampleRate=[]{return 48000;};host.audioChannels=[]{return 2;};
    host.trackDurationMs=[&](int){return duration;};
    host.waveformPeaks=[&](size_t count) {
        std::vector<float> peaks(count,0);const size_t frames=pcm.size()/2;
        for(size_t i=0;i<count;++i) for(size_t j=i*frames/count;j<(i+1)*frames/count;++j)
            peaks[i]=std::max(peaks[i],std::abs((float(pcm[j*2])+pcm[j*2+1])/65536.f));
        return peaks;
    };
    host.trackWaveformPeaks=[&](size_t count,int){return host.waveformPeaks(count);};
    host.renderAudioMix=[&](double ms,size_t frames,const std::vector<float>& gains,
                            const std::vector<float>& pans,std::vector<short>& out) {
        out.assign(frames*2,0);
        const size_t first=size_t(std::max(0.,std::round(ms*48)))*2;
        const float gain=gains.empty()?1:gains[0];
        const float pan=pans.empty()?0:pans[0];
        for(size_t i=0;i<frames*2 && first+i<pcm.size();++i) {
            const float balance=i%2==0 ? 1-std::max(0.f,pan) : 1+std::min(0.f,pan);
            out[i]=short(std::clamp(std::lround(pcm[first+i]*gain*balance),-32768l,32767l));
        }
        return frames;
    };
    host.spectrumBands=[&](double ms,size_t n) {
        std::vector<float> result(n);
        if(ms<0 || ms>=duration) return result;
        const size_t source=spectra.count(n)?n:128;
        const auto& data=spectra.at(source);
        const double frame=ms*.12;const size_t a=std::min(size_t(frame),analysisFrames-1);
        const size_t b=std::min(a+1,analysisFrames-1);const float f=float(frame-a);
        for(size_t i=0;i<n;++i) {
            const size_t j=std::min(source-1,i*(source-1)/std::max(size_t(1),n-1));
            result[i]=data[a*source+j]*(1-f)+data[b*source+j]*f;
        }
        return result;
    };
    resetProject(duration,false);m_durationMs=duration;m_fitDurationToContent=false;
    m_canvasWidth=1920;m_canvasHeight=1080;m_background={{0,0,0,1}};
    m_documentName="REJECTED - Amber / Basico 1080p60";
    m_projectPath=d/"REJECTED-basic.fmlviz";
    m_defaultFont="C:/Windows/Fonts/segoeui.ttf";
    m_playheadMs=0;m_tempo={{0,120}}; // Effects below use recorded-time patterns, not this grid.
    addImportedAudio({(d/"assets/REJECTED-REMIX.mp3").u8string()});
    if(!applyDocumentAudio(host)) return 2;
    const auto setup=[&](Layer& l,const char* name) {
        l.name=name;l.startMs=0;l.endMs=float(duration);l.autoFit=false;
        l.fadeInMs=550;l.fadeOutMs=1300;
    };
    addImage((d/"assets/background.png").u8string());
    auto& bg=m_layers.back();setup(bg,"01 Fondo / acercamiento lento");
    bg.x=960;bg.y=540;bg.uv0y=48.f/764;bg.uv1y=636.f/764;
    bg.naturalWidth=1356.f/588*1080;bg.naturalHeight=1080;
    bg.opacity=.82f;
    for(auto prop:{LayerProperty::ScaleX,LayerProperty::ScaleY})
        bg.tracks[int(prop)].keys={{0,1,1},{float(duration),1.035f,1}};
    addImage((d/"assets/icon.png").u8string());
    auto& icon=m_layers.back();setup(icon,"02 Icono / centro");
    icon.x=960;icon.y=398;icon.naturalWidth=440;icon.naturalHeight=440.f*764/856;
    const int iconId=icon.id;
    addImage((d/"assets/title.png").u8string());
    auto& title=m_layers.back();setup(title,"03 REJECTED / titulo original");
    title.x=960;title.y=721;title.naturalWidth=1060;title.naturalHeight=1060.f*568/1703;
    const int titleId=title.id;
    if(!applyGroupMove({iconId,titleId},-1,true,"Icono + titulo / Pulse")) return 2;
    const int groupId=m_layers[m_selected].id;
    for(int edge=0;edge<2;++edge) {
        addSpectrum(0);auto& l=m_layers.back();setup(l,edge ? "05 Barras de audio / arriba":"04 Barras de audio / abajo");
        l.x=960;l.y=edge ? 141:939;l.naturalWidth=1780;l.naturalHeight=116;
        l.rotation=edge ? 180:0;l.spectrumReverse=edge!=0;
        l.spectrumBandCount=96;l.spectrumSensitivity=2.0f;l.spectrumTilt=3.1f;
        l.spectrumSmoothing=.74f;l.spectrumTimelineResponse=true;
        l.spectrumNoiseFloor=.005f;l.spectrumMinimum=.025f;
        l.spectrumBarWidth=.63f;l.spectrumGlow=1.3f;l.spectrumTuned=true;
        l.spectrumPeakHold=false;l.spectrumGradient=true;
        l.color={{1,.27f,.025f,.88f}};l.spectrumPeakColor={{1,.8f,.25f,1}};
    }
    const int hits=m_patterns.addPattern("Acentos reales / Pulse",duration);
    const int flashes=m_patterns.addPattern("Destellos suaves / audio",duration);
    for(auto& e:meta.at("onsets")) m_patterns.addEvent(hits,e[0].get<double>(),e[1].get<float>(),0,0);
    for(auto& e:meta.at("accents")) m_patterns.addEvent(flashes,e[0].get<double>(),e[1].get<float>(),0,0);
    for(int id:{hits,flashes}) {
        const int track=m_patterns.addTrack();
        m_patterns.track(track)->name=id==hits ? "Pulse / audio real" : "Luz / acentos espaciados";
        m_patterns.place(id,track,0);
    }
    Effect pulse=makeEffect(EffectType::Pulse,0,float(duration));
    pulse.name="Pulse suave / 2.6%";pulse.amount=.026f;
    pulse.patternId=hits;pulse.patternLane=0;pulse.attackMs=24;pulse.decayMs=240;
    pulse.audioBand=EffectAudioBand::Off;pulse.audioWeight=0;pulse.params[9]=.035f;
    m_layers[layerIndexById(groupId)].effects={pulse};
    Effect vignette=makeEffect(EffectType::Vignette,0,float(duration));
    vignette.name="Vineta sutil";vignette.amount=.16f;
    Effect flash=makeEffect(EffectType::BeatFlash,0,float(duration));
    flash.name="Destello ambar / suave";flash.amount=.045f;flash.patternId=flashes;flash.patternLane=0;
    flash.attackMs=55;flash.decayMs=360;flash.audioBand=EffectAudioBand::Off;flash.audioWeight=0;
    flash.color={{1,.47f,.09f,1}};flash.params[9]=1.4f;
    Effect bloom=makeEffect(EffectType::Bloom,0,float(duration));
    bloom.name="Bloom calido / detalle conservado";bloom.amount=.4f;
    bloom.params[0]=.72f;bloom.params[1]=19;bloom.params[2]=.65f;bloom.params[3]=.3f;
    bloom.params[4]=.82f;bloom.params[9]=1;bloom.params[10]=.58f;bloom.params[11]=.18f;
    Effect bars=makeEffect(EffectType::BlackBars,0,float(duration));
    bars.name="Black Bars / solo arriba y abajo";bars.amount=.11f;
    bars.params[0]=0;bars.params[1]=1;bars.params[2]=0;bars.params[3]=0;bars.params[4]=0;
    m_masterEffects={vignette,flash,bloom,bars};
    m_exportRangeSet=true;m_exportInMs=0;
    // Round up to a whole video frame so the final audio sample is retained.
    m_exportOutMs=float(std::ceil(duration*.06)*1000/60);
    m_export.fps=60;m_export.width=1920;m_export.height=1080;m_export.bitrateMbps=20;
    m_open=true;m_loaded=true;m_hasActiveDocument=true;m_welcomeVisible=false;
    m_resourceReviewOpen=false;m_advancedIntroSeen=true;m_audioAttempted=true;
    m_advancedView=false;m_transportRestart=false;m_dirty=false;m_changedSinceSnapshot=false;
    m_selected=layerIndexById(groupId);m_playheadMs=30250;resetHistory();
    const std::string document=serializeDocumentText();
    // Validate a native save/load round-trip before committing the deliverable.
    VisualizerEditor restored;restored.m_projectPath=m_projectPath;
    if(!restored.applyDocumentText(document) || restored.m_layers.size()!=m_layers.size() ||
       restored.m_masterEffects.size()!=4 || restored.m_audioImported.size()!=1) return 3;
    if(!std::filesystem::exists(m_projectPath)) {
        std::ofstream f(m_projectPath,std::ios::binary);f<<document<<"\n";if(!f)return 3;
    }
    std::vector<unsigned char> frame;
    if(renderMode=="capture") {
        m_advancedView=false;m_playheadMs=30250;m_basicWorkspaceSplit=.65f;
        m_status="REJECTED / audio real / 1080p60";
        m_projectPath=d/"capture-session.fmlviz";
        for(int i=0;i<7;++i) {
            auto& io=ImGui::GetIO();io.DisplaySize={1600,1000};io.DeltaTime=1.f/60;
            ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();draw(host);
            ImGui::SetWindowPos("###fml-visualizer",{0,0},ImGuiCond_Always);
            ImGui::SetWindowSize("###fml-visualizer",{1600,1000},ImGuiCond_Always);
            ImGui::Render();renderer.beginFrame(1600,1000,.035f,.04f,.055f);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if(i==6 && !renderer.screenshot((d/"editor-composicion.png").u8string(),1600,1000))return 4;
        }
        std::printf("CAPTURE editor-composicion.png\n");
    } else if(renderMode=="bench") {
        const auto start=std::chrono::steady_clock::now();
        for(int i=0;i<120;++i) if(!renderFrameRgba(host,30000+i*1000.f/60,1920,1080,frame))return 4;
        std::printf("BENCH render-only %.2f fps\n",120/std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count());
    } else if(renderMode=="preview") {
        for(float at:{30250.f,61000.f,112500.f}) {
            m_playheadMs=at;
            if(!renderFrameRgba(host,at,1920,1080,frame))return 4;
            auto path=d/("frame-"+std::to_string(int(at))+".png");
            if(!stbi_write_png(path.u8string().c_str(),1920,1080,4,frame.data(),1920*4)) return 4;
            std::printf("FRAME %s\n",path.u8string().c_str());std::fflush(stdout);
        }
    } else {
        m_export.format=ExportFormat::Mp4;m_export.folder=d;
        m_export.baseName=renderMode=="sample" ? "REJECTED-preview-8s" : "REJECTED-1080p60";
        m_export.fromMs=renderMode=="sample" ? 30000:0;
        m_export.toMs=renderMode=="sample" ? 38000 : m_exportOutMs+.01f;
        m_export.perTick=4;
        beginExport(host);
        if(!m_export.running || !m_export.wantsAudio) {
            std::fprintf(stderr,"Export/audio: %s\n",m_export.error.c_str());return 5;
        }
        const auto start=std::chrono::steady_clock::now();auto last=start;
        while(m_export.running) {
            stepExport(host);
            const auto now=std::chrono::steady_clock::now();
            if(now-last>std::chrono::seconds(5)) {
                const double elapsed=std::chrono::duration<double>(now-start).count();
                std::printf("PROGRESS %d/%d frames %.1f%% %.1f fps elapsed %.0fs\n",
                    m_export.frame,m_export.total,100.*m_export.frame/m_export.total,
                    m_export.frame/std::max(.01,elapsed),elapsed);std::fflush(stdout);last=now;
            }
        }
        if(!m_exportResult.ok || !m_exportResult.hasAudio) {
            std::fprintf(stderr,"Export failed: %s\n",m_export.error.c_str());return 6;
        }
        std::printf("COMPLETE %s bytes=%llu audio=%d duration=%.3f\n",
            m_exportResult.path.u8string().c_str(),(unsigned long long)m_exportResult.bytes,
            int(m_exportResult.hasAudio),m_exportResult.durationMs);std::fflush(stdout);
    }
    releaseLayerResources(&renderer);renderer.shutdown();return 0;
}
}
int main(int argc,char** argv) {
    if(argc!=3)return 2;
    renderMode=argv[2];if(renderMode!="preview" && renderMode!="sample" && renderMode!="export" && renderMode!="bench" && renderMode!="capture")return 2;
    if(!SDL_Init(SDL_INIT_VIDEO))return 1;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
    auto window=SDL_CreateWindow("FML / REJECTED offline",renderMode=="capture" ? 1600:1920,renderMode=="capture" ? 1000:1080,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
    if(!window)return 1;
    auto context=SDL_GL_CreateContext(window);if(!context)return 1;
    SDL_GL_MakeCurrent(window,context);SDL_GL_SetSwapInterval(0);
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;
    io.DisplaySize={1920,1080};io.DeltaTime=1.f/60;
    fml::setUiLanguage(fml::UiLanguage::Spanish);
    io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/segoeui.ttf",16);
    ImGui_ImplOpenGL3_Init("#version 330 core");
    ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::EndFrame();
    int result=1;
    try {fml::VisualizerEditor editor;result=editor.workspaceCaptureSelfCheck(std::filesystem::absolute(std::filesystem::u8path(argv[1])));}
    catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());}
    ImGui_ImplOpenGL3_Shutdown();ImGui::DestroyContext();
    SDL_GL_DestroyContext(context);SDL_DestroyWindow(window);SDL_Quit();return result;
}
