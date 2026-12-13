#include "VisualizerStandaloneBridge.hpp"
#include "StandaloneAudioHost.hpp"
#include "SessionLog.hpp"
#include "../fml_app/UiText.hpp"
#include "../../third_party/imgui/imgui_impl_opengl3.h"
#include "../../third_party/imgui/imgui_impl_sdl3.h"
#include <SDL3/SDL.h>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
namespace fs=std::filesystem;
using fml::VisualizerStandaloneBridge;
static std::string utf8(const std::wstring& s) {
    int n=WideCharToMultiByte(CP_UTF8,0,s.c_str(),int(s.size()),nullptr,0,nullptr,nullptr);
    std::string r(n,0);WideCharToMultiByte(CP_UTF8,0,s.c_str(),int(s.size()),r.data(),n,nullptr,nullptr);return r;
}
static std::string extension(const fs::path& p) {
    auto s=p.extension().u8string();std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return char(std::tolower(c));});return s;
}
static void openResult(const std::string& s,bool folder) {
    auto p=fs::u8path(s);std::error_code ec;
    if(folder && !fs::is_directory(p,ec))p=p.parent_path();
    const std::set<std::string> media={".mp4",".mov",".webm",".png",".jpg",".jpeg",".gif",".wav",".mp3",".ogg"};
    if(fs::is_directory(p,ec) || media.count(extension(p)))
        ShellExecuteW(nullptr,L"open",p.c_str(),nullptr,nullptr,SW_SHOWNORMAL);
}
int main() {
    int argc=0;auto wide=CommandLineToArgvW(GetCommandLineW(),&argc);
    std::vector<std::string> args;for(int i=0;i<argc;++i)args.push_back(utf8(wide[i]));LocalFree(wide);
    fs::path app=fs::absolute(fs::u8path(args[0])).parent_path(),project,smoke;
    std::string language="es";
    bool gallery=false,benchmark=false,syncReadback=false,launchOnly=false;
    for(size_t i=1;i<args.size();++i) {
        if(args[i]=="--launch-check" && i+1<args.size()){launchOnly=true;smoke=fs::absolute(fs::u8path(args[++i]));}
        else if(args[i]=="--smoke-dir" && i+1<args.size())smoke=fs::absolute(fs::u8path(args[++i]));
        else if(args[i]=="--lang" && i+1<args.size())language=args[++i];
        else if(args[i]=="--project" && i+1<args.size())project=fs::absolute(fs::u8path(args[++i]));
        else if(args[i]=="--gallery")gallery=true;
        else if(args[i]=="--benchmark")benchmark=true;
        else if(args[i]=="--sync-readback")syncReadback=true;
        else if(extension(fs::u8path(args[i]))==".fmlviz")project=fs::absolute(fs::u8path(args[i]));
    }
    // Open only the document explicitly requested by the user.
    fs::path data;
    if(!smoke.empty())data=smoke/"data";
    else {
        wchar_t local[32768]{};const auto count=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);
        data=count>0 && count<32768 ? fs::path(local)/"FMLVisualizerStandalone" : app/"user-data";
    }
    std::error_code ec;fs::create_directories(data/"projects",ec);fs::create_directories(data/"cache",ec);
    if(ec)return 2;
    fml::SessionLog log(data/"logs");
    if(!smoke.empty())log<<std::unitbuf;
    log<<"FML Visualizer 0.1 RC9.15 revision\n";
    if(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_EVENTS)){log<<SDL_GetError();return 3;}
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
    auto window=SDL_CreateWindow("FML Visualizer - 0.1 RC9.15 revision",1600,1000,
        SDL_WINDOW_OPENGL|SDL_WINDOW_RESIZABLE|(smoke.empty()?0:SDL_WINDOW_HIDDEN));
    if(!window){log<<SDL_GetError();SDL_Quit();return 4;}
    auto gl=SDL_GL_CreateContext(window);if(!gl){SDL_DestroyWindow(window);SDL_Quit();return 4;}
    SDL_GL_MakeCurrent(window,gl);SDL_GL_SetSwapInterval(smoke.empty()?1:0);
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;
    io.ConfigFlags|=ImGuiConfigFlags_NavEnableKeyboard;
    io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/segoeui.ttf",16);
    fml::setUiLanguage(language=="en"?fml::UiLanguage::English:fml::UiLanguage::Spanish);
    ImGui_ImplSDL3_InitForOpenGL(window,gl);ImGui_ImplOpenGL3_Init("#version 330 core");
    fml::GlRenderer renderer;std::string error;
    if(!renderer.init([](const std::string& source){return source;},&error)){log<<error;return 5;}
    if(syncReadback)renderer.setAsyncReadbackEnabled(false);
    int result=0;
    {
        fml::VisualizerEditor editor;fml::VisualizerHost host;
        fml::StandaloneAudioHost sound;
        if(!sound.init())log<<"Audio device: "<<sound.error<<"\n";
        fs::path ffmpeg=app/"tools/ffmpeg.exe";
        std::string ffmpegExe=fs::is_regular_file(ffmpeg)?ffmpeg.u8string():std::string();
        if(ffmpegExe.empty()) {
            wchar_t found[32768]{};
            const auto length=SearchPathW(nullptr,L"ffmpeg.exe",nullptr,32768,found,nullptr);
            if(length>0 && length<32768)ffmpegExe=fs::path(found).u8string();
        }
        host.renderer=&renderer;host.contextKey="fml-visualizer-standalone";
        host.storageRoot=data/"projects";
        sound.bind(host,data/"cache",ffmpegExe);
        host.openPath=[](const std::string& path){openResult(path,false);};
        host.revealPath=[](const std::string& path){openResult(path,true);};
        fml::FileDialog imports;int importMode=0;
        const auto choose=[&](fml::FileDialog::Filter filter,int mode) {
            if(!VisualizerStandaloneBridge::exporting(editor) && imports.openFiles(window,filter,true))importMode=mode;
        };
        host.requestAudioImport=[&]{choose(fml::FileDialog::Filter::AudioOnly,0);};
        host.requestMediaImport=[&]{choose(fml::FileDialog::Filter::MediaFiles,0);};
        host.requestImageImport=[&]{choose(fml::FileDialog::Filter::ImageFiles,0);};
        host.requestVideoImport=[&]{choose(fml::FileDialog::Filter::VideoFiles,0);};
        host.requestFontFolder=[&]{if(imports.openFolder(window))importMode=1;};
        const auto importFiles=[&](const std::vector<std::string>& paths) {
            if(paths.empty() || VisualizerStandaloneBridge::exporting(editor))return;
            if(importMode==1){editor.importFontFolder(paths.front());return;}
            std::vector<std::string> audio;std::string rejected;
            for(const auto& path:paths) {
                if(!fs::is_regular_file(fs::u8path(path)))continue;
                const auto ext=extension(fs::u8path(path));
                if(ext==".fmlviz"){editor.openDocumentFile(fs::u8path(path));continue;}
                VisualizerStandaloneBridge::prepareImport(editor,host);
                if(ext==".mp3" || ext==".wav" || ext==".ogg" || ext==".flac")audio.push_back(path);
                else if(ext==".png" || ext==".jpg" || ext==".jpeg")editor.addImage(path);
                else if(ext==".mp4" || ext==".mov" || ext==".webm" || ext==".mkv" || ext==".avi" || ext==".wmv")editor.addVideo(path);
                else if(!ffmpegExe.empty() && (ext==".webp" || ext==".bmp" || ext==".tif" || ext==".tiff")) {
                    const auto output=data/"cache"/(std::to_string(std::hash<std::string>{}(path))+".png");
                    fml::FfmpegPipe conversion;std::string why;
                    if(conversion.open(ffmpegExe,{"-hide_banner","-loglevel","error","-y","-i",path,"-frames:v","1",output.u8string()},why) && conversion.finish(why))editor.addImage(output.u8string());
                    else rejected+=fs::u8path(path).filename().u8string()+" ";
                } else rejected+=fs::u8path(path).filename().u8string()+" ";
            }
            if(!audio.empty())editor.addImportedAudio(audio);
            if(!rejected.empty())editor.reportImportRejected(rejected);
        };
        VisualizerStandaloneBridge::configure(editor,host,ffmpegExe);
        if(!smoke.empty())log<<"Configured\n";
        if(!project.empty()) {
            if(!editor.openDocumentFile(project)){log<<"Could not open project\n";if(!smoke.empty())result=6;}
            else VisualizerStandaloneBridge::loaded(editor);
        }
        int frames=0;bool quit=false;std::vector<std::string> dropped;
        while(!quit && result==0) {
            if(!smoke.empty())log<<"Smoke frame "<<frames<<"\n";
            SDL_Event event;
            while(SDL_PollEvent(&event)) {
                ImGui_ImplSDL3_ProcessEvent(&event);
                if(event.type==SDL_EVENT_QUIT || event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                    if(!imports.busy())VisualizerStandaloneBridge::close(editor);
                if(event.type==SDL_EVENT_DROP_FILE && event.drop.data)dropped.emplace_back(event.drop.data);
            }
            if(!dropped.empty()){importMode=0;importFiles(dropped);dropped.clear();}
            std::vector<std::string> selected;if(imports.poll(selected))importFiles(selected);
            if(!editor.isOpen() && !imports.busy() && !VisualizerStandaloneBridge::busy(editor))break;
            // No visible monitor to update. Keep event/import polling responsive,
            // and never stall exports or pending native dialogs.
            if(smoke.empty() && (SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED) &&
               !VisualizerStandaloneBridge::exporting(editor) && !VisualizerStandaloneBridge::busy(editor) && !imports.busy()) {
                SDL_Delay(50);continue;
            }
            ImGui_ImplOpenGL3_NewFrame();ImGui_ImplSDL3_NewFrame();ImGui::NewFrame();
            float top=0;
            if(ImGui::BeginMainMenuBar()) {
                ImGui::TextUnformatted("FML Visualizer / RC9.15 revision");ImGui::Separator();
                if(ImGui::MenuItem("ES")){fml::setUiLanguage(fml::UiLanguage::Spanish);language="es";}
                if(ImGui::MenuItem("EN")){fml::setUiLanguage(fml::UiLanguage::English);language="en";}
                ImGui::Separator();
                ImGui::TextDisabled("%s",language=="en"?"Standalone - no mod connected":"Independiente - sin mod conectado");
                top=ImGui::GetWindowHeight();ImGui::EndMainMenuBar();
            }
            const ImVec2 area(io.DisplaySize.x,std::max(200.f,io.DisplaySize.y-top));
            ImGui::SetNextWindowPos({0,top},ImGuiCond_Always);ImGui::SetNextWindowSize(area,ImGuiCond_Always);
            editor.draw(host);
            if(!smoke.empty())log<<"Editor drawn\n";
            if(!smoke.empty() && !launchOnly && frames==3) {
                if(!sound.checkSilentTransport())result=9;
                host.seek(30250);
            }
            ImGui::SetWindowPos("###fml-visualizer",{0,top},ImGuiCond_Always);
            ImGui::SetWindowSize("###fml-visualizer",area,ImGuiCond_Always);
            ImGui::Render();
            int w=0,h=0;SDL_GetWindowSizeInPixels(window,&w,&h);
            renderer.beginFrame(w,h,.03f,.035f,.045f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if(!smoke.empty())log<<"GPU drawn\n";
            if(VisualizerStandaloneBridge::failed(editor) && !smoke.empty())result=7;
            if(!smoke.empty() && ++frames==8) {
                VisualizerStandaloneBridge::performanceReport(editor,smoke,renderer);
                if(!renderer.screenshot((smoke/"standalone-ui.png").u8string(),w,h))result=8;
                if(!smoke.empty())log<<"Smoke diagnostics\n";
                if(!result && benchmark && !VisualizerStandaloneBridge::benchmark(editor,host,smoke))result=27;
                if(!result && gallery && !VisualizerStandaloneBridge::gallery(editor,host,smoke))result=26;
                if(!result && !launchOnly)result=VisualizerStandaloneBridge::smoke(editor,host,smoke);
                quit=true;
            }
            SDL_GL_SwapWindow(window);
            if(SDL_GetWindowFlags(window)&SDL_WINDOW_MINIMIZED)SDL_Delay(40);
        }
        sound.shutdown();VisualizerStandaloneBridge::shutdown(editor,renderer);
        log<<"Exit "<<result<<"\n";
    }
    renderer.shutdown();ImGui_ImplOpenGL3_Shutdown();ImGui_ImplSDL3_Shutdown();ImGui::DestroyContext();
    SDL_GL_DestroyContext(gl);SDL_DestroyWindow(window);SDL_Quit();return result;
}
