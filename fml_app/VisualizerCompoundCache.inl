// Compiled with VisualizerGroups.cpp. No OpenGL ownership in the editor.
#include "VisualizerCompoundCacheDraw.hpp"
#include "../fml_core/CreativePassTiming.hpp"
namespace fml {
namespace compound_cache_detail {
inline void noDraw(const ImDrawList*,const ImDrawCmd*){}
inline bool resetState(ImDrawCallback callback) {
    return callback && (callback==ImDrawCallback_ResetRenderState || callback==ImGui::GetPlatformIO().DrawCallback_ResetRenderState);
}
}
void VisualizerEditor::beginCompoundCache(ImDrawList* draw,PostCallbackContext& ctx,bool eligible) {
    if(!eligible || !ctx.renderer || !ctx.renderer->compoundCacheStats().enabled)return;
    ctx.compoundCache=std::make_shared<CompoundCacheDraw>();
    auto& work=*ctx.compoundCache;
    work.vertex=draw->VtxBuffer.Size;work.index=draw->IdxBuffer.Size;
    draw->AddCallback(beginCompoundCacheCallback,&ctx);
    draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
    work.first=draw->CmdBuffer.Size-1;
}
void VisualizerEditor::finishCompoundCache(ImDrawList* draw,PostCallbackContext& ctx) {
    if(!ctx.compoundCache)return;
    auto& work=*ctx.compoundCache;
    draw->AddDrawCmd();work.last=draw->CmdBuffer.Size-1;
    auto& key=work.key;bool valid=true;
    const auto bytes=[&](const void* p,size_t n){if(n>262144 || key.size()>262144-n){valid=false;return;}if(n)key.append(static_cast<const char*>(p),n);};
    const auto value=[&](const auto& v){bytes(&v,sizeof(v));};
    const auto owner=reinterpret_cast<uintptr_t>(this);value(owner);
    value(ctx.viewportW);value(ctx.viewportH);value(ctx.x);value(ctx.y);value(ctx.width);value(ctx.height);
    value(ImGui::GetIO().DisplaySize);value(ImGui::GetIO().DisplayFramebufferScale);
    value(ImGui::GetMainViewport()->Pos);value(m_monitorRendering);value(m_export.running);
    value(draw->VtxBuffer.Size-work.vertex);value(draw->IdxBuffer.Size-work.index);value(work.last-work.first);
    if(draw->VtxBuffer.Size>work.vertex)bytes(draw->VtxBuffer.Data+work.vertex,size_t(draw->VtxBuffer.Size-work.vertex)*sizeof(ImDrawVert));
    if(draw->IdxBuffer.Size>work.index)bytes(draw->IdxBuffer.Data+work.index,size_t(draw->IdxBuffer.Size-work.index)*sizeof(ImDrawIdx));
    const PostProcessState defaults;
    for(int i=work.first;valid && i<work.last;++i) {
        const auto& cmd=draw->CmdBuffer[i];
        const int callbackKind=!cmd.UserCallback?-1:compound_cache_detail::resetState(cmd.UserCallback)?0:
            cmd.UserCallback==beginLayerPostCallback?1:cmd.UserCallback==endLayerPostCallback?2:cmd.UserCallback==postProcessDrawCallback?3:
            cmd.UserCallback==beginCompoundCacheCallback?4:cmd.UserCallback==endCompoundCacheCallback?5:6;
        value(callbackKind);
        value(cmd.ElemCount);value(cmd.VtxOffset);value(cmd.IdxOffset);value(cmd.ClipRect);
        if(!cmd.UserCallback) {
            if(!cmd.ElemCount)continue;
            if(cmd.TexRef._TexData && cmd.TexRef._TexData->Status!=ImTextureStatus_OK){valid=false;break;}
            value(cmd.GetTexID());
            const auto font=ImGui::GetIO().Fonts->TexRef;
            if(cmd.GetTexID()==font.GetTexID()) {
                // Only the atlas white texel is stable; pending glyph/atlas
                // uploads and placeholder text must use the normal renderer.
                const auto white=ImGui::GetFontTexUvWhitePixel();
                for(unsigned j=0;j<cmd.ElemCount;++j) {
                    const auto v=cmd.VtxOffset+draw->IdxBuffer[cmd.IdxOffset+j];
                    if(v>=unsigned(draw->VtxBuffer.Size) || draw->VtxBuffer[v].uv.x!=white.x || draw->VtxBuffer[v].uv.y!=white.y){valid=false;break;}
                }
            } else if(!ctx.renderer->ownsCompoundTexture(static_cast<unsigned int>(cmd.GetTexID())))valid=false;
            continue;
        }
        if(compound_cache_detail::resetState(cmd.UserCallback)){value(int(0));continue;}
        if(callbackKind<1 || callbackKind>5 || !cmd.UserCallbackData){valid=false;break;}
        const auto& sub=*static_cast<const PostCallbackContext*>(cmd.UserCallbackData);
        if(sub.renderer!=ctx.renderer){valid=false;break;}
        if(sub.mask.mode){valid=false;break;} // Region mixing owns additional GPU snapshots.
        if(callbackKind==4 || callbackKind==5) {
            // Fold an already validated nested plan, never a pointer or hash.
            // Stateful/unknown children propagate rejection to every ancestor.
            if(!sub.compoundCache || !sub.compoundCache->ready){valid=false;break;}
            const auto& nested=sub.compoundCache->key;
            value(nested.size());bytes(nested.data(),nested.size());continue;
        }
        const auto& s=sub.state;
        // No legacy fused/stateful pass. In particular Feedback must execute
        // every frame, including while paused; never cache its history writes.
#define DEFAULT_FIELD(field) if(s.field!=defaults.field)valid=false
        DEFAULT_FIELD(blurPx);DEFAULT_FIELD(grain);DEFAULT_FIELD(brightness);
        DEFAULT_FIELD(contrast);DEFAULT_FIELD(saturation);DEFAULT_FIELD(tint);DEFAULT_FIELD(tintMix);
        DEFAULT_FIELD(vignette);DEFAULT_FIELD(chromaticPx);DEFAULT_FIELD(scanlines);DEFAULT_FIELD(glitch);
        DEFAULT_FIELD(pixelSize);DEFAULT_FIELD(mirrorAmount);DEFAULT_FIELD(feedbackAmount);
#undef DEFAULT_FIELD
        value(sub.x);value(sub.y);value(sub.width);value(sub.height);value(sub.viewportW);value(sub.viewportH);value(sub.blendMode);
        value(s.active);value(s.preserveAlpha);value(s.creative.size());
        for(const auto& pass:s.creative) {
            value(pass.type);value(pass.mix);value(pass.params);value(pass.detail);
            value(pass.variant);value(pass.color);value(pass.pixelScale);
            if(fx::creativePassReadsTime(pass))value(pass.time);
        }
    }
    work.ready=valid && work.last>work.first;
    if(work.ready)work.commands.assign(draw->CmdBuffer.Data+work.first,draw->CmdBuffer.Data+work.last);
    else key.clear();
    draw->AddCallback(endCompoundCacheCallback,&ctx);
    draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
}
void VisualizerEditor::beginCompoundCacheCallback(const ImDrawList* list,const ImDrawCmd* command) {
    auto& ctx=*static_cast<PostCallbackContext*>(command->UserCallbackData);
    auto& work=*ctx.compoundCache;
    if(!work.ready || !ctx.isolated || (ctx.failed && *ctx.failed))return;
    work.hit=ctx.renderer->restoreCompoundCache(work.key,ctx.viewportW,ctx.viewportH);
    if(!work.hit)return;
    auto& commands=const_cast<ImDrawList*>(list)->CmdBuffer;
    for(int i=work.first;i<work.last;++i){commands[i].ElemCount=0;commands[i].UserCallback=compound_cache_detail::noDraw;}
}
void VisualizerEditor::endCompoundCacheCallback(const ImDrawList* list,const ImDrawCmd* command) {
    auto& ctx=*static_cast<PostCallbackContext*>(command->UserCallbackData);
    auto& work=*ctx.compoundCache;
    if(work.hit) {
        auto& commands=const_cast<ImDrawList*>(list)->CmdBuffer;
        for(int i=work.first;i<work.last;++i)commands[i]=work.commands[size_t(i-work.first)];
        work.hit=false;
    } else if(work.ready && ctx.isolated && !(ctx.failed && *ctx.failed)) {
        ctx.renderer->storeCompoundCache(work.key,ctx.viewportW,ctx.viewportH);
    }
}
}
