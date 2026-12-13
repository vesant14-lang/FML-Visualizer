#pragma once
#include "../fml_render/GlRenderer.hpp"
#include "../fml_core/VisualPreviewResolution.hpp"
#include "../fml_render/ImGuiStagedTextures.hpp"
#include "../../third_party/imgui/imgui_impl_opengl3.h"
namespace fml {
// Included by the monitor module; separate from the editor's main translation unit.
bool VisualizerEditor::composeQualityPreview(VisualizerHost& host,ImDrawList* draw,
        const ImVec2& origin,float fit,float atMs,std::vector<CanvasHit>* hits,CanvasSelection* selection) {
    if(!m_previewQuality || !host.renderer || m_export.running || !m_orderedEffects)return false;
    const bool playing=host.playing && host.playing();
    if(playing!=m_previewWasPlaying){m_adaptivePreview.reset();m_previewWasPlaying=playing;}
    const float boundedFit=m_previewQuality==4
        ? std::min({fit,1.f,float(playing?m_adaptivePreview.longestSide():1280)/std::max({1,m_canvasWidth,m_canvasHeight})})
        : viz::previewRenderFit(m_previewQuality,playing,fit,m_canvasWidth,m_canvasHeight);
    const int width=std::max(1,int(std::round(m_canvasWidth*boundedFit)));
    const float renderFit=float(width)/std::max(1,m_canvasWidth);
    const int height=std::max(1,int(std::round(m_canvasHeight*renderFit)));
    if(width!=m_previewWidth || height!=m_previewHeight)m_adaptivePreview.resized();
    m_previewWidth=width;m_previewHeight=height;
    const size_t first=m_layerPostContexts.size();
    const bool oldFailed=m_postprocessFailed;m_postprocessFailed=false;
    ImDrawList list(ImGui::GetDrawListSharedData());list._ResetForNewFrame();
    list.PushTextureID(ImGui::GetIO().Fonts->TexRef);list.PushClipRect({0,0},{float(width),float(height)},false);
    // Flatten the monitor over its opaque backdrop only; exported alpha stays untouched.
    list.AddRectFilled({0,0},{float(width),float(height)},IM_COL32(int(m_background[0]*255),int(m_background[1]*255),int(m_background[2]*255),255));
    std::vector<CanvasHit> localHits;CanvasSelection localSelection;
    composeLayers(host,&list,{0,0},renderFit,atMs,hits?&localHits:nullptr,selection?&localSelection:nullptr,width,height);
    list.PopClipRect();list.PopTextureID();
    ImDrawData data;data.Clear();data.Valid=true;data.DisplayPos={0,0};data.DisplaySize={float(width),float(height)};data.FramebufferScale={1,1};
    data.Textures=&ImGui::GetPlatformIO().Textures;data.AddDrawList(&list);
    unsigned int texture=0;
    if(host.renderer->beginOffscreenFrame(width,height)) {
        prepareStagedTextures(list);
        host.renderer->beginMonitorTiming(width,height);
        ImGui_ImplOpenGL3_RenderDrawData(&data);texture=host.renderer->endMonitorFrame();
    }
    const bool failed=m_postprocessFailed;m_postprocessFailed=oldFailed;
    m_previewPassCount+=m_layerPostContexts.size()-first;
    m_layerPostContexts.resize(first);
    if(!texture || failed)return false;
    draw->AddImage((ImTextureID)(intptr_t)texture,origin,{origin.x+m_canvasWidth*fit,origin.y+m_canvasHeight*fit},{0,1},{1,0});
    const float scale=fit/renderFit;
    const auto point=[&](ImVec2 p){return ImVec2(origin.x+p.x*scale,origin.y+p.y*scale);};
    // Conjugate parent transforms into monitor coordinates, not document coordinates.
    const auto toScreen=viz::Affine2D::around(0,0,origin.x,origin.y,scale,scale,0);
    const auto inverse=toScreen.inverse();
    for(auto& h:localHits){h.minimum=point(h.minimum);h.maximum=point(h.maximum);h.pivot=point(h.pivot);if(inverse)h.parentTransform=toScreen*h.parentTransform*(*inverse);}
    if(hits)*hits=std::move(localHits);
    if(selection) {
        auto& s=localSelection;s.center=point(s.center);s.position=point(s.position);s.rotateHandle=point(s.rotateHandle);
        for(auto& p:s.corners)p=point(p);for(auto& p:s.sides)p=point(p);
        // Handles are screen-space affordances; keep their 26px offset at any quality.
        const ImVec2 offset(s.rotateHandle.x-s.sides[0].x,s.rotateHandle.y-s.sides[0].y);
        const float length=std::sqrt(offset.x*offset.x+offset.y*offset.y);
        if(length>.001f)s.rotateHandle={s.sides[0].x+offset.x*26.f/length,s.sides[0].y+offset.y*26.f/length};
        s.unitW*=scale;s.unitH*=scale;if(inverse)s.parentTransform=toScreen*s.parentTransform*(*inverse);
        *selection=s;
    }
    return true;
}
}
