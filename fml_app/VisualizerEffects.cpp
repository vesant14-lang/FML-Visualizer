#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../fml_core/VisualSoftFilters.hpp"
#include <algorithm>
#include <cmath>
#include "../../third_party/imgui/imgui_internal.h"
namespace fml {
void VisualizerEditor::seekTimeline(VisualizerHost& host,double atMs) {
    if(!host.seek || !std::isfinite(atMs)) return;
    if(std::abs(atMs-m_playheadMs)>.001) ++m_effectHistoryRevision;
    host.seek(atMs);
}
void VisualizerEditor::drawBloomMode(Effect& effect) {
    if(effect.type!=EffectType::Bloom) return;
    if(ImGui::Checkbox(uiText("Multipass Bloom"),&effect.bloomMultipass)) {
        if(effect.bloomMultipass) {effect.params[4]=1;effect.params[5]=0;}
        markDirty();
    }
    if(!effect.bloomMultipass) ImGui::TextWrapped("%s",uiText("Legacy Bloom kernel. Enable multipass explicitly to change the saved look."));
}
namespace {
float clamp01(float v) { return std::clamp(v,0.0f,1.0f); }
float mixFloat(float a,float b,float t) { return a+(b-a)*t; }
}
int VisualizerEditor::creativeIndexFor(EffectType type) {
    const int id=static_cast<int>(type);
    if(type>=EffectType::Bloom && type<=EffectType::Perspective) return id-static_cast<int>(EffectType::Bloom);
    if(type>=EffectType::Vibrance && type<=EffectType::Starburst) return 13+id-static_cast<int>(EffectType::Vibrance);
    return -1;
}
fx::CreativePass VisualizerEditor::creativePassFor(VisualizerHost& host,const Effect& effect,float atMs) {
    fx::CreativePass pass;
    const int index=creativeIndexFor(effect.type);
    if (index<0 || index>=static_cast<int>(fx::creativeCatalog().size()) ||
        !previewAllowsEffect(effect) || !effect.enabled || atMs<effect.startMs || atMs>=effect.endMs) return pass;
    pass.type=fx::creativeCatalog()[index].type;
    if(effect.type==EffectType::Bloom && !effect.bloomMultipass) pass.variant=-1;
    pass.mix=clamp01(drivenEffectAmount(host,effect,atMs));
    for (int i=0;i<6;++i) pass.params[i]=evaluateEffectProperty(effect,paramProperty(i),atMs);
    if(effect.type==EffectType::TubeTV)
        for(int i=0;i<6;++i) pass.detail[i]=evaluateEffectProperty(effect,paramProperty(6+i),atMs);
    std::copy_n(effectColorAt(effect,atMs).begin(),3,pass.color.begin());
    pass.time=std::max(0.f,atMs-effectContentStart(effect))*.001f;
    if (fx::creativeCatalog()[index].animated) pass.time*=evaluateEffectProperty(effect,EffectProperty::Speed,atMs);
    return pass;
}

bool VisualizerEditor::appendEffectPostPasses(VisualizerHost& host,const Effect& effect,float atMs,std::vector<fx::CreativePass>& passes) {
    const int index=creativeIndexFor(effect.type);
    if(index>=0 && index<static_cast<int>(fx::creativeCatalog().size())) {
        const auto pass=creativePassFor(host,effect,atMs); if(pass.active()) passes.push_back(pass); return true;
    }
    if(effect.refined && effect.type>=EffectType::Grain && effect.type<=EffectType::Mirror) {
        if(!previewAllowsEffect(effect) || !effect.enabled || atMs<effect.startMs || atMs>=effect.endMs) return true;
        fx::CreativePass pass;pass.type=fx::CreativeType::ClassicFinish;pass.variant=static_cast<float>(effect.type);
        pass.mix=refinedClipGain(effect,atMs);
        pass.params[0]=pass.mix>0 ? drivenEffectAmount(host,effect,atMs)/pass.mix : 0;
        for(int i=0;i<5;++i) pass.params[i+1]=evaluateEffectProperty(effect,paramProperty(i),atMs);
        pass.detail[0]=evaluateEffectProperty(effect,paramProperty(5),atMs);
        for(int i=0;i<3;++i) pass.detail[i+1]=evaluateEffectProperty(effect,paramProperty(9+i),atMs);
        pass.detail[4]=static_cast<float>(m_canvasWidth);pass.detail[5]=static_cast<float>(m_canvasHeight);
        pass.time=(atMs-effectContentStart(effect))*.001f*evaluateEffectProperty(effect,EffectProperty::Speed,atMs);
        pass.color={{effectColorAt(effect,atMs)[0],effectColorAt(effect,atMs)[1],effectColorAt(effect,atMs)[2]}};
        if(pass.active()) passes.push_back(pass);return true;
    }
    if((effect.type!=EffectType::Blur && effect.type!=EffectType::Glow) || evaluateEffectProperty(effect,paramProperty(5),atMs)<.5f) return false;
    if(!previewAllowsEffect(effect) || !effect.enabled || atMs<effect.startMs || atMs>=effect.endMs) return true;
    const float amount=drivenEffectAmount(host,effect,atMs);
    if(effect.type==EffectType::Blur) {
        if(effect.blurNormalized) {
            auto pass=fx::normalizedBlurPass(amount,evaluateEffectProperty(effect,paramProperty(0),atMs),
                evaluateEffectProperty(effect,paramProperty(1),atMs),evaluateEffectProperty(effect,paramProperty(2),atMs),
                evaluateEffectProperty(effect,paramProperty(3),atMs),effect.refined ? evaluateEffectProperty(effect,paramProperty(9),atMs) : 0.f);
            if(pass.active()) passes.push_back(pass);
            return true;
        }
        auto blur=fx::softBlurPasses(amount,evaluateEffectProperty(effect,paramProperty(0),atMs),
            evaluateEffectProperty(effect,paramProperty(1),atMs),evaluateEffectProperty(effect,paramProperty(2),atMs),
            evaluateEffectProperty(effect,paramProperty(3),atMs));
        if(effect.refined) for(auto& pass:blur) pass.params[2]=evaluateEffectProperty(effect,paramProperty(9),atMs);
        passes.insert(passes.end(),blur.begin(),blur.end());
    } else {
        // Audio/pattern envelope drives both reach and light, not radius alone.
        const float response=clamp01(amount/std::max(.0001f,std::abs(evaluateEffectAmount(effect,atMs))));
        auto glow=fx::softGlowPass(amount,evaluateEffectProperty(effect,paramProperty(0),atMs)*response,
            evaluateEffectProperty(effect,paramProperty(1),atMs),evaluateEffectProperty(effect,paramProperty(2),atMs),
            evaluateEffectProperty(effect,paramProperty(3),atMs),evaluateEffectProperty(effect,paramProperty(4),atMs),
            {{effectColorAt(effect,atMs)[0],effectColorAt(effect,atMs)[1],effectColorAt(effect,atMs)[2]}});
        if(effect.refined) {const float luma=glow.color[0]*.2126f+glow.color[1]*.7152f+glow.color[2]*.0722f;const float sat=evaluateEffectProperty(effect,paramProperty(9),atMs);for(auto& c:glow.color) c=std::clamp(luma+(c-luma)*sat,0.f,1.f);}
        if(glow.active()) passes.push_back(glow);
    }
    return true;
}

VisualizerEditor::PostProcessState VisualizerEditor::masterPostProcess(
        VisualizerHost& host, float atMs) {
    return effectsPostProcess(host,atMs,m_masterEffects.data(),m_masterEffects.size());
}

VisualizerEditor::PostProcessState VisualizerEditor::effectsPostProcess(
        VisualizerHost& host,float atMs,const Effect* effects,size_t count) {
    PostProcessState state;
    for (size_t i=0;i<count;++i) {
        const Effect& effect=effects[i];
        if (!previewAllowsEffect(effect) || !effect.enabled || atMs < effect.startMs || atMs >= effect.endMs)
            continue;
        if (appendEffectPostPasses(host,effect,atMs,state.creative)) {
            state.active|=!state.creative.empty();
            continue;
        }
        const float amount = drivenEffectAmount(host, effect, atMs);
        switch (effect.type) {
            case EffectType::Blur:
                state.blurPx += std::max(0.0f, amount);
                // Dos desenfoques se suman; el reparto por eje lo pone el
                // ultimo. Un reparto por muestra no existe en un solo pase.
                effectPair(effect, EffectProperty::ParameterA, EffectProperty::ParameterB,
                           atMs, state.blurX, state.blurY);
                state.active = true;
                break;
            case EffectType::Grain:
                state.grain = 1.0f - (1.0f - state.grain) *
                    (1.0f - clamp01(amount));
                state.grainSizePx = std::max(1.0f,
                    evaluateEffectProperty(effect, EffectProperty::ParameterA,
                                           atMs));
                state.timeSeconds = atMs * 0.001f * std::max(0.0f,
                    evaluateEffectProperty(effect, EffectProperty::Speed,
                                           atMs));
                state.active = true;
                break;
            case EffectType::ColorFilter: {
                const float mix = clamp01(amount);
                const float saturation = std::max(0.0f,
                    evaluateEffectProperty(effect, EffectProperty::ParameterA,
                                           atMs));
                const float contrast = std::max(0.0f,
                    evaluateEffectProperty(effect, EffectProperty::ParameterB,
                                           atMs));
                state.saturation *= mixFloat(1.0f, saturation, mix);
                state.contrast *= mixFloat(1.0f, contrast, mix);
                for (std::size_t channel = 0; channel < state.tint.size(); ++channel)
                    state.tint[channel] = mixFloat(state.tint[channel],
                                                   effectColorAt(effect,atMs)[channel], mix);
                state.tintMix = 1.0f - (1.0f - state.tintMix) * (1.0f - mix);
                state.active = true;
                break;
            }
            case EffectType::Vignette:
                state.vignette = std::max(state.vignette, clamp01(amount));
                state.vignetteSoftness = std::clamp(
                    evaluateEffectProperty(effect, EffectProperty::ParameterA,
                                           atMs), 0.05f, 0.95f);
                effectPair(effect, EffectProperty::ParameterB, paramProperty(2),
                           atMs, state.vignetteX, state.vignetteY);
                state.vignetteCenterX = evaluateEffectProperty(effect, paramProperty(3), atMs);
                state.vignetteCenterY = evaluateEffectProperty(effect, paramProperty(4), atMs);
                state.active = true;
                break;
            case EffectType::ChromaticAberration:
                state.chromaticPx += std::max(0.0f, amount);
                effectPair(effect, EffectProperty::ParameterA, EffectProperty::ParameterB,
                           atMs, state.chromaticX, state.chromaticY);
                state.active = true;
                break;
            case EffectType::CrtScanlines:
                state.scanlines = std::max(state.scanlines, clamp01(amount));
                state.scanlineSizePx = std::max(1.0f,
                    evaluateEffectProperty(effect, EffectProperty::ParameterA,
                                           atMs));
                effectPair(effect, EffectProperty::ParameterB, paramProperty(2),
                           atMs, state.scanlineH, state.scanlineV);
                state.scanlineOffsetX = evaluateEffectProperty(effect, paramProperty(3), atMs);
                state.scanlineOffsetY = evaluateEffectProperty(effect, paramProperty(4), atMs);
                state.active = true;
                break;
            case EffectType::Glitch:
                state.glitch = std::max(state.glitch, clamp01(amount));
                state.glitchBands = std::max(1.0f,
                    evaluateEffectProperty(effect, EffectProperty::ParameterA,
                                           atMs));
                // Cuantizado aqui y no en el shader: el instante manda, no el
                // reloj, y asi la preview y la exportacion dan lo mismo.
                state.glitchTime = atMs * 0.001f * std::max(0.0f,
                    evaluateEffectProperty(effect, EffectProperty::Speed, atMs));
                effectPair(effect, EffectProperty::ParameterB, paramProperty(2),
                           atMs, state.glitchX, state.glitchY);
                state.active = true;
                break;
            case EffectType::Pixelate:
                // El bloque mas grande manda: dos pixelados no se suman, se
                // pisan, igual que dos resoluciones de pantalla. Y con el
                // bloque va su eje.
                if (std::max(1.0f, amount) >= state.pixelSize) {
                    state.pixelSize = std::max(1.0f, amount);
                    effectPair(effect, EffectProperty::ParameterA, EffectProperty::ParameterB,
                               atMs, state.pixelX, state.pixelY);
                    state.pixelOffsetX = evaluateEffectProperty(effect, paramProperty(2), atMs);
                    state.pixelOffsetY = evaluateEffectProperty(effect, paramProperty(3), atMs);
                }
                state.active = true;
                break;
            case EffectType::Feedback:
                // La estela mas fuerte manda, como el resto de la familia: dos
                // estelas no son una estela mas larga.
                if (clamp01(amount) > state.feedbackAmount) {
                    state.feedbackAmount = clamp01(amount);
                    state.feedbackZoom = std::clamp(
                        evaluateEffectProperty(effect, EffectProperty::ParameterA,
                                               atMs), 0.5f, 2.0f);
                    // Los grados por FOTOGRAMA se convierten a radianes aqui:
                    // el shader gira la UV, no la imagen.
                    state.feedbackRotate = evaluateEffectProperty(
                        effect, EffectProperty::ParameterB, atMs) * 0.01745329252f;
                    if(effect.refined) {
                        state.feedbackHalfLife=evaluateEffectProperty(effect,paramProperty(9),atMs);
                        state.feedbackDriftX=evaluateEffectProperty(effect,paramProperty(10),atMs);
                        state.feedbackDriftY=evaluateEffectProperty(effect,paramProperty(11),atMs);
                        state.feedbackAtMs=atMs;state.feedbackKey=static_cast<uint64_t>(effect.id)+1;state.feedbackRevision=m_effectHistoryRevision;
                    }
                    effectPair(effect, paramProperty(2), paramProperty(3),
                               atMs, state.feedbackX, state.feedbackY);
                    state.active = true;
                }
                break;
            case EffectType::Mirror:
                // El mas fuerte manda, como el pixelado: dos espejos no son un
                // espejo mas doblado, son el mismo pliegue pedido dos veces. El
                // eje y el pliegue los pone ESE, para no mezclar el eje de uno
                // con la posicion del otro y acabar en un tercero que nadie
                // pidio.
                if (clamp01(amount) > state.mirrorAmount) {
                    state.mirrorAmount = clamp01(amount);
                    state.mirrorAxis = std::round(std::clamp(
                        evaluateEffectProperty(effect, EffectProperty::ParameterA,
                                               atMs), 0.0f, 2.0f));
                    state.mirrorCenter = std::clamp(
                        evaluateEffectProperty(effect, EffectProperty::ParameterB,
                                               atMs), 0.0f, 1.0f);
                    state.active = true;
                }
                break;
            default:
                break;
        }
    }
    return state;
}

void VisualizerEditor::beginLayerPostCallback(const ImDrawList*,const ImDrawCmd* command) {
    auto* ctx=static_cast<PostCallbackContext*>(command->UserCallbackData);
    ctx->isolated=ctx->renderer && ctx->renderer->beginVisualizerIsolation(ctx->viewportW,ctx->viewportH);
    if (!ctx->isolated && ctx->failed) *ctx->failed=true;
}
void VisualizerEditor::endLayerPostCallback(const ImDrawList* list,const ImDrawCmd* command) {
    auto* ctx=static_cast<PostCallbackContext*>(command->UserCallbackData);
    if (!ctx->isolated) return;
    postProcessDrawCallback(list,command);
    if(!ctx->renderer->endVisualizerIsolation(ctx->blendMode) && ctx->failed) *ctx->failed=true;
    ctx->isolated=false;
}

void VisualizerEditor::postProcessDrawCallback(const ImDrawList*,
                                                const ImDrawCmd* command) {
    if (!command || !command->UserCallbackData) return;
    const auto* context = static_cast<const PostCallbackContext*>(
        command->UserCallbackData);
    if (!context->renderer || !context->state.active) return;
    const bool region=context->mask.mode==3 || context->mask.mode==4;
    if(region && context->mask.amount<=0)return;
    if(region && !context->renderer->beginVisualizerEffectMask(context->x,context->y,context->width,context->height,context->viewportW,context->viewportH)) {
        if(context->failed)*context->failed=true;return;
    }
    GlRenderer::VisualizerPostProcess settings;
    settings.feedbackKey=context->state.feedbackKey;
    settings.feedbackRevision=context->state.feedbackRevision;
    settings.feedbackAtMs=context->state.feedbackAtMs;
    settings.preserveAlpha=context->state.preserveAlpha;
    settings.blurPx = context->state.blurPx;
    settings.grain = context->state.grain;
    settings.grainSizePx = context->state.grainSizePx;
    settings.timeSeconds = context->state.timeSeconds;
    settings.brightness = context->state.brightness;
    settings.contrast = context->state.contrast;
    settings.saturation = context->state.saturation;
    settings.tintR = context->state.tint[0];
    settings.tintG = context->state.tint[1];
    settings.tintB = context->state.tint[2];
    settings.tintMix = context->state.tintMix;
    settings.vignette = context->state.vignette;
    settings.vignetteSoftness = context->state.vignetteSoftness;
    settings.chromaticPx = context->state.chromaticPx;
    settings.scanlines = context->state.scanlines;
    settings.scanlineSizePx = context->state.scanlineSizePx;
    settings.glitch = context->state.glitch;
    settings.glitchBands = context->state.glitchBands;
    settings.glitchTime = context->state.glitchTime;
    settings.pixelSize = context->state.pixelSize;
    settings.mirrorAmount = context->state.mirrorAmount;
    settings.mirrorAxis = context->state.mirrorAxis;
    settings.mirrorCenter = context->state.mirrorCenter;
    settings.feedbackAmount = context->state.feedbackAmount;
    settings.feedbackZoom = context->state.feedbackZoom;
    settings.feedbackRotate = context->state.feedbackRotate;
    settings.feedbackHalfLife=context->state.feedbackHalfLife;
    settings.feedbackDriftX=context->state.feedbackDriftX;
    settings.feedbackDriftY=context->state.feedbackDriftY;
    settings.feedbackReset = context->state.feedbackReset;
    settings.blurX = context->state.blurX;
    settings.blurY = context->state.blurY;
    settings.chromaticX = context->state.chromaticX;
    settings.chromaticY = context->state.chromaticY;
    settings.glitchX = context->state.glitchX;
    settings.glitchY = context->state.glitchY;
    settings.pixelX = context->state.pixelX;
    settings.pixelY = context->state.pixelY;
    settings.vignetteX = context->state.vignetteX;
    settings.vignetteY = context->state.vignetteY;
    settings.scanlineH = context->state.scanlineH;
    settings.scanlineV = context->state.scanlineV;
    settings.feedbackX = context->state.feedbackX;
    settings.feedbackY = context->state.feedbackY;
    settings.pixelOffsetX = context->state.pixelOffsetX;
    settings.pixelOffsetY = context->state.pixelOffsetY;
    settings.scanlineOffsetX = context->state.scanlineOffsetX;
    settings.scanlineOffsetY = context->state.scanlineOffsetY;
    settings.vignetteCenterX = context->state.vignetteCenterX;
    settings.vignetteCenterY = context->state.vignetteCenterY;
    if (settings.active() && !context->renderer->applyVisualizerPostProcess(
        settings, context->x, context->y, context->width, context->height,
        context->viewportW, context->viewportH) && context->failed) *context->failed=true;
    for (const auto& pass : context->state.creative) {
        GlRenderer::VisualizerPostProcess filter;
        filter.creative=pass;
        if (!context->renderer->applyVisualizerPostProcess(filter,context->x,context->y,
            context->width,context->height,context->viewportW,context->viewportH) && context->failed)
            *context->failed=true;
    }
    if(region && !context->renderer->endVisualizerEffectMask(context->mask) && context->failed)*context->failed=true;
}

void VisualizerEditor::appendPostProcessCallback(
        VisualizerHost& host, ImDrawList* draw, const ImVec2& origin,
        float fit, float atMs, PostCallbackContext& context) {
    context = PostCallbackContext{};
    context.failed=&m_postprocessFailed;
    context.state = masterPostProcess(host, atMs);
    if(m_curvePreviewRendering) {
        context.state.feedbackKey^=(uint64_t{1}<<62);
        context.state.feedbackAtMs=static_cast<float>(ImGui::GetTime()*1000.);
    }
    if (!host.renderer || !context.state.active) return;
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    context.renderer = host.renderer;
    context.x = static_cast<int>(std::round(origin.x * scale.x));
    context.y = static_cast<int>(std::round(origin.y * scale.y));
    context.width = std::max(1, static_cast<int>(std::round(
        static_cast<float>(m_canvasWidth) * fit * scale.x)));
    context.height = std::max(1, static_cast<int>(std::round(
        static_cast<float>(m_canvasHeight) * fit * scale.y)));
    context.viewportW = std::max(1, static_cast<int>(std::round(
        ImGui::GetIO().DisplaySize.x * scale.x)));
    context.viewportH = std::max(1, static_cast<int>(std::round(
        ImGui::GetIO().DisplaySize.y * scale.y)));
    // Las cantidades de geometria se guardan en pixeles del lienzo. Preview y
    // exportacion las escalan igual que el resto de la composicion.
    const float pixelScale = std::max(0.01f, fit * (scale.x + scale.y) * 0.5f);
    for (auto& pass : context.state.creative) pass.pixelScale=pixelScale;
    context.state.blurPx *= pixelScale;
    context.state.grainSizePx = std::max(1.0f,
        context.state.grainSizePx * pixelScale);
    context.state.chromaticPx *= pixelScale;
    context.state.scanlineSizePx = std::max(1.0f,
        context.state.scanlineSizePx * pixelScale);
    // El bloque del pixelado tambien esta en pixeles del lienzo. Las bandas
    // del glitch NO: son un recuento, y su tiempo es tiempo.
    context.state.pixelSize = std::max(1.0f, context.state.pixelSize * pixelScale);
    // Las posiciones de los patrones tambien son pixeles del lienzo.
    context.state.pixelOffsetX *= pixelScale;
    context.state.pixelOffsetY *= pixelScale;
    context.state.scanlineOffsetX *= pixelScale;
    context.state.scanlineOffsetY *= pixelScale;
    context.state.vignetteCenterX *= pixelScale;
    context.state.vignetteCenterY *= pixelScale;
    // EL SALTO DEL CABEZAL. Un fotograma que no sigue al anterior -arrastrar el
    // cabezal, empezar de nuevo, saltar a un marcador- tiene que empezar con la
    // estela LIMPIA. Sin esto arrastra un manchon del sitio del que vienes, y
    // es el fallo clasico de un trail en un editor: en un juego no ocurre
    // porque el tiempo solo avanza. Un cuarto de segundo cubre de sobra un
    // fotograma real, incluso exportando a 12 fps.
    const float since = atMs - m_lastPostAtMs;
    context.state.feedbackReset = m_lastPostAtMs < 0.0f || since < 0.0f ||
                                  since > 250.0f;
    m_lastPostAtMs = atMs;
    draw->AddCallback(postProcessDrawCallback, &context);
    draw->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
}

// Dibuja la composicion y nada mas. `hits` y `selection` son opcionales: en
// pantalla se pasan para poder senalar y seleccionar con el raton, y al
// exportar se pasan nulos, porque el video no lleva ni cuadro de seleccion ni
// tiradores. Que el exportador y el lienzo compartan ESTA funcion es lo que
// garantiza que lo guardado sea lo que se ve: una segunda implementacion del
// dibujo se desincronizaria con la primera capa nueva que se anadiera.
void VisualizerEditor::configurePostContext(VisualizerHost& host,PostCallbackContext& context,
        const ImVec2& origin,float fit,int outputWidth,int outputHeight) {
    const ImVec2 fb=outputWidth>0 ? ImVec2(1,1) : ImGui::GetIO().DisplayFramebufferScale;
    context.renderer=host.renderer;context.failed=&m_postprocessFailed;
    context.x=static_cast<int>(std::round(origin.x*fb.x));context.y=static_cast<int>(std::round(origin.y*fb.y));
    context.width=std::max(1,static_cast<int>(std::round(m_canvasWidth*fit*fb.x)));
    context.height=std::max(1,static_cast<int>(std::round(m_canvasHeight*fit*fb.y)));
    context.viewportW=outputWidth>0 ? outputWidth : static_cast<int>(ImGui::GetIO().DisplaySize.x*fb.x);
    context.viewportH=outputHeight>0 ? outputHeight : static_cast<int>(ImGui::GetIO().DisplaySize.y*fb.y);
    const float scale=std::max(.001f,fit*(fb.x+fb.y)*.5f);
    auto& s=context.state;
    for(auto& pass:s.creative) pass.pixelScale=scale;
    s.blurPx*=scale;s.chromaticPx*=scale;
    s.grainSizePx=std::max(1.f,s.grainSizePx*scale);s.scanlineSizePx=std::max(1.f,s.scanlineSizePx*scale);
    s.pixelSize=std::max(1.f,s.pixelSize*scale);
    s.pixelOffsetX*=scale;s.pixelOffsetY*=scale;s.scanlineOffsetX*=scale;s.scanlineOffsetY*=scale;
    s.vignetteCenterX*=scale;s.vignetteCenterY*=scale;
    s.feedbackDriftX*=scale;s.feedbackDriftY*=scale;
}

void VisualizerEditor::appendOrderedEffects(VisualizerHost& host,ImDrawList* draw,const ImVec2& origin,
        float fit,float atMs,const std::vector<Effect>& effects,int owner,ImVec2 pivot,
        int outputWidth,int outputHeight,std::vector<CanvasHit>* hits,CanvasSelection* selection) {
    if(!host.renderer) { if(!effects.empty()) m_postprocessFailed=true;return; }
    const auto updateGeometry=[&](const fx::CreativePass& affine) {
        const float dx=affine.params[0]*fit,dy=affine.params[1]*fit,scale=affine.params[2],angle=affine.params[3];
        const ImVec2 p(origin.x+affine.params[4]*m_canvasWidth*fit,origin.y+affine.params[5]*m_canvasHeight*fit);
        const auto matrix=viz::Affine2D::around(p.x,p.y,dx,dy,scale,scale,angle);
        const float sn=std::sin(angle),cs=std::cos(angle);
        const auto move=[&](ImVec2 v) {
            const float x=(v.x-p.x)*scale,y=(v.y-p.y)*scale;
            return ImVec2(p.x+x*cs-y*sn+dx,p.y+x*sn+y*cs+dy);
        };
        if(hits) for(auto& hit:*hits) {
            const int id=m_layers[hit.index].id;
            if(owner>=0 && id!=owner && !descendantOf(id,owner)) continue;
            if(owner<0 || id!=owner) hit.parentTransform=matrix*hit.parentTransform;
            ImVec2 corners[]={move(hit.minimum),move({hit.maximum.x,hit.minimum.y}),move(hit.maximum),move({hit.minimum.x,hit.maximum.y})};
            hit.pivot=move(hit.pivot);
            hit.minimum=hit.maximum=corners[0];
            for(const auto& v:corners) {hit.minimum.x=std::min(hit.minimum.x,v.x);hit.minimum.y=std::min(hit.minimum.y,v.y);hit.maximum.x=std::max(hit.maximum.x,v.x);hit.maximum.y=std::max(hit.maximum.y,v.y);}
        }
        if(selection && selection->valid && (owner<0 || (m_selected>=0 && (m_layers[m_selected].id==owner || descendantOf(m_layers[m_selected].id,owner))))) {
            selection->center=move(selection->center);selection->position=move(selection->position);selection->rotateHandle=move(selection->rotateHandle);
            for(auto& v:selection->corners) v=move(v);
            for(auto& v:selection->sides) v=move(v);
            if(owner<0 || m_layers[m_selected].id!=owner) selection->parentTransform=matrix*selection->parentTransform;
            else {selection->radians+=angle;selection->scaleX*=scale;selection->scaleY*=scale;}
        }
    };
    for(const auto& effect:effects) {
        if(!previewAllowsEffect(effect) || !effect.enabled || atMs<effect.startMs || atMs>=effect.endMs) continue;
        if(effect.type==EffectType::BeatFlash || effect.type==EffectType::Ripple || effect.type==EffectType::BeatParticles) {
            if(owner<0) drawEffectGenerators(host,draw,origin,fit,atMs,&effect,1);
            else {
                // The owning layer/group is already isolated. Anchor generators
                // to its pivot; offsets and their keys remain document-local.
                Effect local=effect;
                const int xSlot=effect.type==EffectType::Ripple ? 3 : 10,ySlot=xSlot+1;
                const float dx=pivot.x-m_canvasWidth*.5f,dy=pivot.y-m_canvasHeight*.5f;
                local.params[xSlot]+=dx;local.params[ySlot]+=dy;
                for(auto& key:local.keys) {
                    if(key.property==paramProperty(xSlot)) key.amount+=dx;
                    if(key.property==paramProperty(ySlot)) key.amount+=dy;
                }
                drawEffectGenerators(host,draw,origin,fit,atMs,&local,1);
            }
            continue;
        }
        auto state=effectsPostProcess(host,atMs,&effect,1);
        const float amount=drivenEffectAmount(host,effect,atMs);
        const float unit=effect.type==EffectType::Pulse || effect.type==EffectType::CameraZoom ? drivenEffectUnit(host,effect,atMs) : 0.f;
        const float speed=evaluateEffectProperty(effect,EffectProperty::Speed,atMs);
        const float phase=effect.beatSync
            ? static_cast<float>((sourceBeatAtMs(atMs)+effect.phaseBeats)/std::max(.0625f,effect.beatsPerCycle)*6.2831853)
            : effectPhaseTime(effect,atMs)*.001f*speed*6.2831853f+effectContentSeed(effect)*.37f;
        fx::CreativePass affine;affine.type=fx::CreativeType::Affine;affine.mix=1;
        affine.params={{0,0,1,0,pivot.x/m_canvasWidth,pivot.y/m_canvasHeight}};affine.color={{1,1,1}};
        bool transform=true;
        switch(effect.type) {
            case EffectType::Shake:
                affine.params[0]=std::sin(phase*1.17f)*amount*std::max(0.f,evaluateEffectProperty(effect,EffectProperty::ParameterA,atMs));
                affine.params[1]=std::cos(phase*.83f)*amount*std::max(0.f,evaluateEffectProperty(effect,EffectProperty::ParameterB,atMs));break;
            case EffectType::Pulse:
            case EffectType::CameraZoom:
                affine.params[2]=std::max(.05f,1+amount);
                affine.params[3]=motionRotationDeg(effect,atMs)*unit*.01745329252f;
                affine.params[4]+=evaluateEffectProperty(effect,EffectProperty::ParameterA,atMs)/m_canvasWidth;
                affine.params[5]+=evaluateEffectProperty(effect,EffectProperty::ParameterB,atMs)/m_canvasHeight;break;
            case EffectType::Spin: affine.params[3]=std::sin(phase)*amount*.01745329252f;break;
            case EffectType::Flicker: affine.color[0]=1-clamp01(effect.beatSync ? amount : amount*(.5f+.5f*std::sin(phase)));break;
            default:transform=false;break;
        }
        if(transform && effect.refined) {
            float x=0,y=0,scale=1,rotation=0,opacity=1;refinedMotion(effect,atMs,phase,amount,unit,x,y,scale,rotation,opacity);
            affine.params={{x,y,scale,rotation*.01745329252f,pivot.x/m_canvasWidth,pivot.y/m_canvasHeight}};affine.color[0]=opacity;
        }
        if(transform) {state.creative.push_back(affine);state.active=true;updateGeometry(affine);}
        if(effect.type==EffectType::Glow && evaluateEffectProperty(effect,paramProperty(5),atMs)<.5f) {
            const auto glow=fx::softGlowPass(std::max(0.f,amount),1.f,.1f,.25f,1.f,1.f,{{effectColorAt(effect,atMs)[0],effectColorAt(effect,atMs)[1],effectColorAt(effect,atMs)[2]}});
            if(glow.active()) {state.creative.push_back(glow);state.active=true;}
        }
        if(!state.active) continue;
        state.preserveAlpha=true;
        state.feedbackKey=(static_cast<uint64_t>(static_cast<uint32_t>(owner+2))<<32) |
            static_cast<uint32_t>(effectContentSeed(effect));
        if(outputWidth>0) state.feedbackKey^=(uint64_t{1}<<63);
        state.feedbackRevision=m_effectHistoryRevision;state.feedbackAtMs=atMs;
        if(m_curvePreviewRendering || m_phasePreviewRendering) {
            state.feedbackKey^=(uint64_t{1}<<62);
            state.feedbackAtMs=static_cast<float>(ImGui::GetTime()*1000.);
        }
        m_layerPostContexts.emplace_back();auto& ctx=m_layerPostContexts.back();ctx.state=std::move(state);
        ctx.mask=effect.regionMask;
        configurePostContext(host,ctx,origin,fit,outputWidth,outputHeight);
        ctx.mask.feather*=ctx.width/float(std::max(1,m_canvasWidth));
        draw->AddCallback(postProcessDrawCallback,&ctx);draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
    }
}


} // namespace fml
