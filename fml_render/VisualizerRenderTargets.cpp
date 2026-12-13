#include "VisualizerRenderTargets.hpp"
#include "VisualizerPassShaders.hpp"
#include "VisualizerMaskShader.hpp"
#include "BlurPassShader.hpp"
#include "FxShaders.hpp"
#include "../fml_core/VisualEffectPlan.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_opengl_glext.h>
#include <algorithm>
#include <array>
#include <map>
#include <vector>

namespace fml {
namespace {
struct Api {
#define PROC(name,type) type name=nullptr
    PROC(GenFramebuffers,PFNGLGENFRAMEBUFFERSPROC);
    PROC(BindFramebuffer,PFNGLBINDFRAMEBUFFERPROC);
    PROC(DeleteFramebuffers,PFNGLDELETEFRAMEBUFFERSPROC);
    PROC(FramebufferTexture2D,PFNGLFRAMEBUFFERTEXTURE2DPROC);
    PROC(CheckFramebufferStatus,PFNGLCHECKFRAMEBUFFERSTATUSPROC);
    PROC(BlitFramebuffer,PFNGLBLITFRAMEBUFFERPROC);
    PROC(CreateShader,PFNGLCREATESHADERPROC); PROC(ShaderSource,PFNGLSHADERSOURCEPROC);
    PROC(CompileShader,PFNGLCOMPILESHADERPROC); PROC(GetShaderiv,PFNGLGETSHADERIVPROC);
    PROC(GetShaderInfoLog,PFNGLGETSHADERINFOLOGPROC); PROC(DeleteShader,PFNGLDELETESHADERPROC);
    PROC(CreateProgram,PFNGLCREATEPROGRAMPROC); PROC(AttachShader,PFNGLATTACHSHADERPROC);
    PROC(LinkProgram,PFNGLLINKPROGRAMPROC); PROC(GetProgramiv,PFNGLGETPROGRAMIVPROC);
    PROC(GetProgramInfoLog,PFNGLGETPROGRAMINFOLOGPROC); PROC(DeleteProgram,PFNGLDELETEPROGRAMPROC);
    PROC(UseProgram,PFNGLUSEPROGRAMPROC); PROC(GetUniformLocation,PFNGLGETUNIFORMLOCATIONPROC);
    PROC(Uniform1f,PFNGLUNIFORM1FPROC); PROC(Uniform1i,PFNGLUNIFORM1IPROC);
    PROC(Uniform2f,PFNGLUNIFORM2FPROC); PROC(Uniform3fv,PFNGLUNIFORM3FVPROC);
    PROC(ActiveTexture,PFNGLACTIVETEXTUREPROC);
    PROC(GenVertexArrays,PFNGLGENVERTEXARRAYSPROC); PROC(BindVertexArray,PFNGLBINDVERTEXARRAYPROC);
    PROC(DeleteVertexArrays,PFNGLDELETEVERTEXARRAYSPROC);
#undef PROC
    bool load() {
        bool ok=true;
#define LOAD(name) name=reinterpret_cast<decltype(name)>(SDL_GL_GetProcAddress("gl" #name));ok=ok && name
        LOAD(GenFramebuffers);LOAD(BindFramebuffer);LOAD(DeleteFramebuffers);
        LOAD(FramebufferTexture2D);LOAD(CheckFramebufferStatus);
        LOAD(BlitFramebuffer);
        LOAD(CreateShader);LOAD(ShaderSource);LOAD(CompileShader);LOAD(GetShaderiv);
        LOAD(GetShaderInfoLog);LOAD(DeleteShader);LOAD(CreateProgram);LOAD(AttachShader);
        LOAD(LinkProgram);LOAD(GetProgramiv);LOAD(GetProgramInfoLog);LOAD(DeleteProgram);
        LOAD(UseProgram);LOAD(GetUniformLocation);LOAD(Uniform1f);LOAD(Uniform1i);
        LOAD(Uniform2f);LOAD(Uniform3fv);LOAD(ActiveTexture);
        LOAD(GenVertexArrays);LOAD(BindVertexArray);LOAD(DeleteVertexArrays);
#undef LOAD
        return ok;
    }
};
struct Target { GLuint fbo=0,texture=0; int width=0,height=0,bytesPerPixel=4; };
struct State {
    GLint draw=0,read=0,viewport[4]{},scissor[4]{},program=0,vao=0,active=0;
    GLint textures[2]{}; GLfloat clear[4]{};
    GLboolean blend=false,depth=false,cull=false,clip=false;
    explicit State(Api& gl) {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
        glGetIntegerv(GL_VIEWPORT,viewport);glGetIntegerv(GL_SCISSOR_BOX,scissor);
        glGetIntegerv(GL_CURRENT_PROGRAM,&program);glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);glGetFloatv(GL_COLOR_CLEAR_VALUE,clear);
        for(int i=0;i<2;++i) {gl.ActiveTexture(GL_TEXTURE0+i);glGetIntegerv(GL_TEXTURE_BINDING_2D,&textures[i]);}
        gl.ActiveTexture(active);
        blend=glIsEnabled(GL_BLEND);depth=glIsEnabled(GL_DEPTH_TEST);
        cull=glIsEnabled(GL_CULL_FACE);clip=glIsEnabled(GL_SCISSOR_TEST);
    }
    void restore(Api& gl) const {
        gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,draw);gl.BindFramebuffer(GL_READ_FRAMEBUFFER,read);
        glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);glScissor(scissor[0],scissor[1],scissor[2],scissor[3]);
        glClearColor(clear[0],clear[1],clear[2],clear[3]);
        for(int i=0;i<2;++i) {gl.ActiveTexture(GL_TEXTURE0+i);glBindTexture(GL_TEXTURE_2D,textures[i]);}
        gl.ActiveTexture(active);gl.UseProgram(program);gl.BindVertexArray(vao);
        const auto enable=[](GLenum cap,bool on){if(on) glEnable(cap);else glDisable(cap);};
        enable(GL_BLEND,blend);enable(GL_DEPTH_TEST,depth);enable(GL_CULL_FACE,cull);enable(GL_SCISSOR_TEST,clip);
    }
};
struct Restore {
    Api& gl; State state;
    explicit Restore(Api& g):gl(g),state(g){}
    Restore(Api& g,const State& saved):gl(g),state(saved){}
    ~Restore(){state.restore(gl);}
};
}

struct VisualizerRenderTargets::Impl {
    Target captured;
    Api gl; bool ready=false; GLuint vao=0;
    std::string problem;
    size_t allocatedBytes=0;
    struct CacheEntry {std::string key;Target target;uint64_t used=0;unsigned encounters=0;};
    std::array<CacheEntry,8> compounds;
    CompoundCacheStats cacheStats;
    uint64_t cacheClock=0;
    static constexpr size_t cacheBudget=64u*1024u*1024u;
    static constexpr size_t targetBudget=512u*1024u*1024u;
    std::vector<Target> groups;
    // Rotate sibling surfaces rather than immediately clearing the texture
    // sampled by the preceding composite. This removes the observed mask
    // replay instability without a CPU readback/glFinish. Allocation remains
    // lazy, depth-bounded and subject to the shared render-target budget.
    std::array<unsigned,16> nextGroup{};
    std::vector<size_t> groupStack;
    std::vector<State> stack;
    std::array<Target,3> scratch{};
    // Different lifetimes/sizes: clip effects use the canvas rectangle, whereas
    // compositing/masks use the full viewport. Never resize one for the other.
    Target compositeCopy;
    std::array<Target,3> maskScratch{};
    Target effectOriginal,effectResult;
    std::array<int,9> effectRegion{};
    bool effectRegionActive=false;
    std::map<int,GLuint> programs;
    std::map<GLuint,std::map<std::string,GLint>> locations;
    GLint maxTextureSize=0;
    bool init() {
        if(ready) return true;
        if(!gl.load()) {problem="Missing OpenGL 3.3 render-target functions";return false;}
        glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maxTextureSize);
        gl.GenVertexArrays(1,&vao); ready=vao!=0; return ready;
    }
    void destroy(Target& t) {
        allocatedBytes-=std::min(allocatedBytes,size_t(t.width)*size_t(t.height)*t.bytesPerPixel);
        if(t.texture) glDeleteTextures(1,&t.texture);
        if(t.fbo) gl.DeleteFramebuffers(1,&t.fbo); t={};
    }
    ~Impl() {
        if(!ready) return;
        for(auto& entry:compounds)destroy(entry.target);
        for(auto& t:groups) destroy(t);for(auto& t:scratch) destroy(t);
        destroy(compositeCopy);for(auto& t:maskScratch)destroy(t);
        destroy(effectOriginal);destroy(effectResult);
        for(auto p:programs) gl.DeleteProgram(p.second);
        if(vao) gl.DeleteVertexArrays(1,&vao);
    }
    bool target(Target& t,int w,int h,bool highPrecision=false) {
        if(w<1 || h<1 || w>maxTextureSize || h>maxTextureSize) {problem="Invalid render-target dimensions";return false;}
        const int bytes=highPrecision ? 8 : 4;
        if(t.fbo && t.width==w && t.height==h && t.bytesPerPixel==bytes) {
            gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,t.fbo);return true;
        }
        if(!t.fbo) gl.GenFramebuffers(1,&t.fbo);
        if(!t.texture) glGenTextures(1,&t.texture);
        gl.ActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,t.texture);
        if(t.width!=w || t.height!=h || t.bytesPerPixel!=bytes) {
            const size_t oldBytes=size_t(t.width)*size_t(t.height)*t.bytesPerPixel,newBytes=size_t(w)*size_t(h)*bytes;
            if(newBytes>targetBudget || allocatedBytes-oldBytes>targetBudget-newBytes) {
                // Optional caches must never prevent a required render target.
                for(auto& entry:compounds)if(&entry.target!=&t && !entry.key.empty()) {
                    destroy(entry.target);entry.key.clear();entry.encounters=0;++cacheStats.evictions;
                }
            }
            if(newBytes>targetBudget || allocatedBytes-oldBytes>targetBudget-newBytes) {
                problem="Visualizer render-target memory budget exceeded";return false;
            }
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D,0,highPrecision ? GL_RGBA16F : GL_RGBA8,w,h,0,GL_RGBA,GL_FLOAT,nullptr);
            if(glGetError()!=GL_NO_ERROR) {problem="Visualizer texture allocation failed";return false;}
            allocatedBytes=allocatedBytes-oldBytes+newBytes;t.width=w;t.height=h;t.bytesPerPixel=bytes;
        }
        gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,t.fbo);
        gl.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t.texture,0);
        if(gl.CheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
            problem="Incomplete visualizer render target";return false;
        }
        return true;
    }
    GLuint shader(GLenum type,const std::string& source) {
        GLuint s=gl.CreateShader(type);const char* text=source.c_str();gl.ShaderSource(s,1,&text,nullptr);gl.CompileShader(s);
        GLint ok=0;gl.GetShaderiv(s,GL_COMPILE_STATUS,&ok);
        if(!ok) {char log[4096]{};gl.GetShaderInfoLog(s,sizeof(log),nullptr,log);problem=log;gl.DeleteShader(s);return 0;}
        return s;
    }
    GLuint program(int key,const std::string& fragment) {
        auto found=programs.find(key);if(found!=programs.end()) return found->second;
        GLuint v=shader(GL_VERTEX_SHADER,fx::passVertexShader()),f=shader(GL_FRAGMENT_SHADER,fragment);
        if(!v || !f) {if(v) gl.DeleteShader(v);if(f) gl.DeleteShader(f);return 0;}
        GLuint p=gl.CreateProgram();gl.AttachShader(p,v);gl.AttachShader(p,f);gl.LinkProgram(p);
        gl.DeleteShader(v);gl.DeleteShader(f);GLint ok=0;gl.GetProgramiv(p,GL_LINK_STATUS,&ok);
        if(!ok) {char log[4096]{};gl.GetProgramInfoLog(p,sizeof(log),nullptr,log);problem=log;gl.DeleteProgram(p);return 0;}
        programs[key]=p;return p;
    }
    GLint location(GLuint p,const char* n) {
        auto& cache=locations[p];const auto found=cache.find(n);
        if(found!=cache.end())return found->second;
        const GLint value=gl.GetUniformLocation(p,n);cache.emplace(n,value);return value;
    }
    void uniform(GLuint p,const char* n,float v) {gl.Uniform1f(location(p,n),v);}
    void sampler(GLuint p,const char* n,int unit,GLuint texture) {
        gl.Uniform1i(location(p,n),unit);gl.ActiveTexture(GL_TEXTURE0+unit);glBindTexture(GL_TEXTURE_2D,texture);
    }
    void draw() {gl.BindVertexArray(vao);glDisable(GL_BLEND);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);glDrawArrays(GL_TRIANGLES,0,3);}
};
VisualizerRenderTargets::VisualizerRenderTargets():m(std::make_unique<Impl>()){}
VisualizerRenderTargets::~VisualizerRenderTargets() {
    if(m->ready) m->destroy(m->captured);
}
unsigned int VisualizerRenderTargets::capturedTexture() const {return m->captured.texture;}
bool VisualizerRenderTargets::capture(int x,int y,int width,int height,int viewportW,int viewportH) {
    auto& p=*m;if(!p.init()) return false;
    Restore restore(p.gl);
    // Never copy outside the active drawable. A hidden/clipped monitor does
    // not supply a valid new source; callers fall back to a test card.
    if(x<0 || y<0 || width<1 || height<1 || x+width>viewportW || y+height>viewportH) return false;
    if(!p.target(p.captured,width,height)) return false;
    p.gl.BindFramebuffer(GL_READ_FRAMEBUFFER,restore.state.draw);
    p.gl.ActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,p.captured.texture);
    glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,x,viewportH-y-height,width,height);
    return true;
}
const std::string& VisualizerRenderTargets::error() const {return m->problem;}
bool VisualizerRenderTargets::begin(int width,int height) {
    auto& p=*m;if(!p.init()) return false;p.problem.clear();
    if(p.stack.size()>=16) {p.problem="Group nesting exceeds 16 render targets";return false;}
    State previous(p.gl);const auto level=p.stack.size();
    const size_t slot=level*2+(p.nextGroup[level]++%2);
    if(p.groups.size()<=slot) p.groups.resize(slot+1);
    if(!p.target(p.groups[slot],width,height)) {previous.restore(p.gl);return false;}
    p.stack.push_back(previous);
    p.groupStack.push_back(slot);
    previous.restore(p.gl);
    p.gl.BindFramebuffer(GL_FRAMEBUFFER,p.groups[slot].fbo);
    glViewport(0,0,width,height);glDisable(GL_SCISSOR_TEST);glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);
    return true;
}
bool VisualizerRenderTargets::end(int blendMode) {
    auto& p=*m;if(p.stack.empty()) return false;
    const State saved=p.stack.back();p.stack.pop_back();
    const size_t slot=p.groupStack.back();p.groupStack.pop_back();
    saved.restore(p.gl);Restore restore(p.gl,saved);
    const Target& input=p.groups[slot];
    if(!p.target(p.compositeCopy,input.width,input.height)) return false;
    p.gl.BindFramebuffer(GL_READ_FRAMEBUFFER,saved.draw);
    p.gl.ActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,p.compositeCopy.texture);
    glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,input.width,input.height);
    p.gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,saved.draw);
    glViewport(0,0,input.width,input.height);
    GLuint program=p.program(-1,fx::compositeShader());if(!program) return false;
    p.gl.UseProgram(program);p.sampler(program,"uTexture",0,input.texture);
    p.sampler(program,"uDestination",1,p.compositeCopy.texture);
    p.gl.Uniform1i(p.location(program,"uBlend"),std::clamp(blendMode,0,3));
    p.draw();return true;
}
bool VisualizerRenderTargets::apply(const fx::CreativePass& effect,int x,int y,int width,int height,int viewportW,int viewportH) {
    auto& p=*m;if(!p.init()) return false;p.problem.clear();
    Restore restore(p.gl);
    const int rx=std::max(0,x),ry=std::max(0,y);
    const int w=std::min(x+width,viewportW)-rx,h=std::min(y+height,viewportH)-ry;
    if(w<1 || h<1) return true;
    const auto plan=fx::planEffect(effect);if(plan.empty()) return true;
    if(!p.target(p.scratch[0],w,h))return false;
    // Single-pass effects need only the source copy. Retain HDR intermediates
    // for multipass filters instead of alternating RGBA8/RGBA16F every effect.
    if(plan.size()>1)for(size_t i=1;i<p.scratch.size();++i)
        if(!p.target(p.scratch[i],w,h,true)) return false;
    const int bottom=viewportH-ry-h;
    p.gl.BindFramebuffer(GL_READ_FRAMEBUFFER,restore.state.draw);
    p.gl.ActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,p.scratch[0].texture);
    glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,rx,bottom,w,h);
    glDisable(GL_SCISSOR_TEST);
    for(const auto& pass:plan) {
        using Op=fx::PassOperation;
        const bool creative=pass.operation==Op::Creative;
        const int operation=static_cast<int>(pass.operation);
        const int key=creative ? static_cast<int>(effect.type) : -10-operation;
        const auto cached=p.programs.find(key);
        const GLuint program=cached!=p.programs.end()?cached->second:p.program(key,
            creative ? fx::buildCreativeFragment(effect.type)
            : "#version 330 core\n#define PASS "+std::to_string(operation)+"\n"+
                (effect.type==fx::CreativeType::Blur2D ? fx::blurPassShaderBody() : fx::lightShaderBody()));
        if(!program) return false;
        p.gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,pass.output==3 ? restore.state.draw : p.scratch[pass.output].fbo);
        glViewport(pass.output==3 ? rx : 0,pass.output==3 ? bottom : 0,w,h);
        p.gl.UseProgram(program);p.sampler(program,"uTexture",0,p.scratch[pass.input].texture);
        p.sampler(program,"uOriginal",1,p.scratch[0].texture);
        p.gl.Uniform2f(p.location(program,"uResolution"),float(w),float(h));
        if(creative) {
            p.uniform(program,"uCreativeMix",effect.mix);p.uniform(program,"uCreativeTime",effect.time);
            p.uniform(program,"uCreativeScale",effect.pixelScale);p.uniform(program,"uCreativeVariant",effect.variant);
            p.gl.Uniform3fv(p.location(program,"uCreativeColor"),1,effect.color.data());
            for(int i=0;i<6;++i) {p.uniform(program,("uCP"+std::to_string(i)).c_str(),effect.params[i]);p.uniform(program,("uCD"+std::to_string(i)).c_str(),effect.detail[i]);}
        } else {
            if(effect.type==fx::CreativeType::Blur2D) {
                p.uniform(program,"uRadiusX",effect.params[0]*effect.pixelScale);
                p.uniform(program,"uRadiusY",effect.params[1]*effect.pixelScale);
                p.uniform(program,"uAngle",effect.params[2]);p.uniform(program,"uBias",effect.params[3]);
            }
            p.uniform(program,"uRadius",std::clamp(effect.params[1]*effect.pixelScale,0.f,512.f));
            p.uniform(program,"uStrength",effect.params[0]);p.uniform(program,"uThreshold",effect.params[2]);
            p.uniform(program,"uKnee",effect.params[3]);p.uniform(program,"uMix",effect.mix);
            p.uniform(program,"uColourRetention",effect.params[4]);p.uniform(program,"uGlowOnly",effect.params[5]);
            p.gl.Uniform3fv(p.location(program,"uTint"),1,effect.color.data());
        }
        p.draw();
    }
    return true;
}
#include "VisualizerCompoundCacheGpu.inl"
#include "VisualizerEffectRegion.inl"

bool VisualizerRenderTargets::endMask(const viz::LayerMask& mask,int x,int y,int width,int height) {
    auto& p=*m;if(p.stack.size()<2) return false;
    const State saved=p.stack.back();p.stack.pop_back();
    const size_t slot=p.groupStack.back();p.groupStack.pop_back();
    saved.restore(p.gl);Restore restore(p.gl,saved);
    const auto input=p.groups[slot];const int w=input.width,h=input.height;
    const bool direct=mask.feather==0;
    for(int i=0;i<(direct?1:3);++i) if(!p.target(p.maskScratch[i],w,h)) return false;
    p.gl.BindFramebuffer(GL_READ_FRAMEBUFFER,saved.draw);
    p.gl.ActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,p.maskScratch[0].texture);
    glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,w,h);
    glDisable(GL_SCISSOR_TEST);glViewport(0,0,w,h);
    for(int stage=0;stage<(direct?1:3);++stage) {
    const int pass=direct?3:stage;
    const int key=direct?-1100-mask.mode:-1000-mask.mode*3-pass;
    const auto cached=p.programs.find(key);
    const GLuint shader=cached!=p.programs.end()?cached->second:p.program(key,fx::specializedMaskShader(mask.mode,pass));
    if(!shader)return false;
    p.gl.UseProgram(shader);
    p.gl.Uniform2f(p.location(shader,"uResolution"),float(w),float(h));
    p.gl.Uniform2f(p.location(shader,"uCanvasOrigin"),float(x),float(y));
    p.gl.Uniform2f(p.location(shader,"uCanvasSize"),float(width),float(height));
    p.gl.Uniform2f(p.location(shader,"uCenter"),mask.centerX,mask.centerY);
    p.gl.Uniform2f(p.location(shader,"uSize"),mask.width,mask.height);
    p.uniform(shader,"uRotation",mask.rotation);p.uniform(shader,"uFeather",mask.feather);
    p.uniform(shader,"uAmount",std::clamp(mask.amount,0.f,1.f));
    p.uniform(shader,"uInvert",mask.inverted ? 1.f : 0.f);
    p.sampler(shader,"uDestination",1,p.maskScratch[0].texture);
        p.gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,(direct || pass==2) ? saved.draw : p.maskScratch[pass+1].fbo);
        p.sampler(shader,"uTexture",0,(direct || pass==0) ? input.texture : p.maskScratch[pass].texture);
        p.draw();
    }
    return true;
}
}
