#pragma once
// Included by GlRenderer.cpp with its current Windows GL context and GL types.
#include "../fml_core/FrameReadbackPixels.hpp"
#include <chrono>
namespace fml {
class GpuFrameReadback {
public:
    using Bind=void(APIENTRY*)(GLenum,GLuint);
    // Pixel pack parameters belong to the context, not to this exporter.
    struct PackScope {
        Bind bind;GLint buffer=0,alignment=4,rowLength=0,skipRows=0,skipPixels=0;
        PackScope(Bind fn,GLuint target):bind(fn) {
            glGetIntegerv(0x88ED,&buffer);glGetIntegerv(GL_PACK_ALIGNMENT,&alignment);
            glGetIntegerv(GL_PACK_ROW_LENGTH,&rowLength);glGetIntegerv(GL_PACK_SKIP_ROWS,&skipRows);glGetIntegerv(GL_PACK_SKIP_PIXELS,&skipPixels);
            bind(0x88EB,target);glPixelStorei(GL_PACK_ALIGNMENT,1);glPixelStorei(GL_PACK_ROW_LENGTH,0);
            glPixelStorei(GL_PACK_SKIP_ROWS,0);glPixelStorei(GL_PACK_SKIP_PIXELS,0);
        }
        ~PackScope() {
            bind(0x88EB,GLuint(buffer));glPixelStorei(GL_PACK_ALIGNMENT,alignment);glPixelStorei(GL_PACK_ROW_LENGTH,rowLength);
            glPixelStorei(GL_PACK_SKIP_ROWS,skipRows);glPixelStorei(GL_PACK_SKIP_PIXELS,skipPixels);
        }
    };
private:
    using Gen=void(APIENTRY*)(GLsizei,GLuint*);
    using Delete=void(APIENTRY*)(GLsizei,const GLuint*);
    using Data=void(APIENTRY*)(GLenum,ptrdiff_t,const void*,GLenum);
    using Map=void*(APIENTRY*)(GLenum,ptrdiff_t,ptrdiff_t,GLbitfield);
    using Unmap=GLboolean(APIENTRY*)(GLenum);
    using Fence=void*(APIENTRY*)(GLenum,GLbitfield);
    using Wait=GLenum(APIENTRY*)(void*,GLbitfield,std::uint64_t);
    using DeleteFence=void(APIENTRY*)(void*);
    Gen gen=nullptr;Delete remove=nullptr;Bind bind=nullptr;Data data=nullptr;
    Map map=nullptr;Unmap unmap=nullptr;Fence fence=nullptr;Wait wait=nullptr;DeleteFence deleteFence=nullptr;
    GLuint pbo=0;void* sync=nullptr;size_t bytes=0;int width=0,height=0;
    std::chrono::steady_clock::time_point issued;
    template<class T>static T load(const char* name){return reinterpret_cast<T>(SDL_GL_GetProcAddress(name));}
public:
    bool enabled=true;
    std::uint64_t submitted=0,completed=0;
    GpuFrameReadback() {
        gen=load<Gen>("glGenBuffers");remove=load<Delete>("glDeleteBuffers");bind=load<Bind>("glBindBuffer");data=load<Data>("glBufferData");
        map=load<Map>("glMapBufferRange");unmap=load<Unmap>("glUnmapBuffer");fence=load<Fence>("glFenceSync");
        wait=load<Wait>("glClientWaitSync");deleteFence=load<DeleteFence>("glDeleteSync");
    }
    ~GpuFrameReadback(){cancel();}
    bool available(int w,int h)const {
        return enabled && gen && remove && bind && data && map && unmap && fence && wait && deleteFence &&
            w>0 && h>0 && std::uint64_t(w)*h*4<=64u*1024*1024;
    }
    bool pending()const{return sync!=nullptr;}
    size_t allocatedBytes()const{return bytes;}
    void cancel() {
        if(sync && deleteFence)deleteFence(sync);sync=nullptr;
        if(pbo && remove)remove(1,&pbo);pbo=0;bytes=0;width=height=0;
    }
    bool submit(int w,int h) {
        if(pending() || !available(w,h))return false;
        const size_t wanted=size_t(w)*size_t(h)*4;
        if(!pbo)gen(1,&pbo);if(!pbo)return false;
        bool ok=false;
        {
            PackScope pack(bind,pbo);
            if(bytes!=wanted){data(0x88EB,ptrdiff_t(wanted),nullptr,0x88E1);bytes=wanted;} // STREAM_READ
            if(glGetError()==GL_NO_ERROR) {
                glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
                sync=fence(0x9117,0); // SYNC_GPU_COMMANDS_COMPLETE
                glFlush();ok=sync && glGetError()==GL_NO_ERROR;
            }
        }
        if(!ok){cancel();return false;}
        width=w;height=h;issued=std::chrono::steady_clock::now();++submitted;return true;
    }
    GlRenderer::ReadbackStatus poll(std::vector<unsigned char>& rgba) {
        using S=GlRenderer::ReadbackStatus;
        if(!sync)return S::Failed;
        const GLenum state=wait(sync,0,0); // Query only. Never wait on the CPU for GPU completion.
        if(state==0x911B && std::chrono::steady_clock::now()-issued<std::chrono::seconds(30))return S::Pending;
        if(state!=0x911A && state!=0x911C){cancel();rgba.clear();return S::Failed;}
        bool ok=false;
        try {
            // Reserve before mapping so an allocation failure never leaves a mapped PBO.
            rgba.resize(bytes);PackScope pack(bind,pbo);
            const void* mapped=map(0x88EB,0,ptrdiff_t(bytes),1); // MAP_READ_BIT
            if(mapped){std::memcpy(rgba.data(),mapped,bytes);ok=unmap(0x88EB)!=0;}
            const auto error=glGetError();ok=ok && error==GL_NO_ERROR;
        }catch(...){ok=false;}
        deleteFence(sync);sync=nullptr;
        if(ok)try{ok=viz::normalizeReadbackPixels(rgba,width,height);}catch(...){ok=false;}
        if(!ok){cancel();rgba.clear();return S::Failed;}
        ++completed;return S::Ready;
    }
};
}
