#pragma once
#include "../fml_core/VisualAdaptivePreview.hpp"
#include <SDL3/SDL.h>
#include <GL/gl.h>
#include <array>
namespace fml {
// Owned by the renderer/context. Timestamp pairs permit nesting other GPU probes.
// Read only available results: never glFinish, a busy wait or synchronous query.
class GpuPreviewTimer {
    using Gen=void(APIENTRY*)(GLsizei,GLuint*);
    using Counter=void(APIENTRY*)(GLuint,GLenum);
    using Available=void(APIENTRY*)(GLuint,GLenum,GLint*);
    using Result=void(APIENTRY*)(GLuint,GLenum,uint64_t*);
    using Bits=void(APIENTRY*)(GLenum,GLenum,GLint*);
    struct Slot {GLuint ids[2]{};bool pending=false;int w=0,h=0;uint64_t serial=0;};
    std::array<Slot,8> slots{};
    Gen gen=nullptr,remove=nullptr;Counter counter=nullptr;Available available=nullptr;Result result=nullptr;
    int active=-1;uint64_t serial=0;
    template<class T> static T load(const char* name){return reinterpret_cast<T>(SDL_GL_GetProcAddress(name));}
public:
    viz::PreviewTelemetry info;
    size_t imageResidencyBudget=0; // GL thread only; never read by image decoder workers.
    GpuPreviewTimer() {
        const auto text=[](GLenum key){const auto* p=glGetString(key);return p?std::string(reinterpret_cast<const char*>(p)):std::string{};};
        info.renderer=text(GL_RENDERER);info.vendor=text(GL_VENDOR);info.version=text(GL_VERSION);
        gen=load<Gen>("glGenQueries");remove=load<Gen>("glDeleteQueries");counter=load<Counter>("glQueryCounter");
        available=load<Available>("glGetQueryObjectiv");result=load<Result>("glGetQueryObjectui64v");
        const auto bits=load<Bits>("glGetQueryiv");GLint precision=0;
        if(bits && gen && remove && counter && available && result)bits(0x8E28,0x8864,&precision);
        info.timerSupported=precision>0;
        if(info.timerSupported)for(auto& s:slots)gen(2,s.ids);
    }
    ~GpuPreviewTimer(){if(remove)for(auto& s:slots)if(s.ids[0])remove(2,s.ids);}
    void poll() {
        if(!info.timerSupported)return;
        for(auto& s:slots)if(s.pending){
            GLint ready=0;available(s.ids[1],0x8867,&ready);if(!ready)continue;
            uint64_t a=0,b=0;result(s.ids[0],0x8866,&a);result(s.ids[1],0x8866,&b);s.pending=false;
            if(b>=a && s.serial>info.sample){info.gpuMs=double(b-a)/1000000.;info.width=s.w;info.height=s.h;info.sample=s.serial;}
        }
    }
    void begin(int w,int h) {
        poll();if(!info.timerSupported || active>=0)return;
        for(size_t i=0;i<slots.size();++i)if(!slots[i].pending){
            active=int(i);auto& s=slots[i];s.w=w;s.h=h;s.serial=++serial;counter(s.ids[0],0x8E28);break;
        }
    }
    void end() {if(active>=0){auto& s=slots[active];counter(s.ids[1],0x8E28);s.pending=true;active=-1;}}
};
}
