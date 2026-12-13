#include "Visualizer.hpp"
#include "UiText.hpp"
#include <cmath>
#include <chrono>
#include "VisualizerPreviewQuality.hpp"

namespace fml {
VisualizerEditor::Effect VisualizerEditor::hoverEffectSample(EffectType type) const {
    Effect sample=fxOf(type).defaults;
    sample.type=type;sample.id=-10000-static_cast<int>(type);
    sample.startMs=0;sample.endMs=60001;
    // Audition motion even without audio, outside the song or while paused.
    sample.audioBand=EffectAudioBand::Off;sample.patternId=-1;sample.triggerLaneId=-1;
    sample.patternLinks.clear();sample.keys.clear();sample.beatSync=false;
    return sample;
}

void VisualizerEditor::requestCurveHover(int owner,int effect,int property,
        const PropertyKey& from,const PropertyKey& to,int easing) {
    if(to.atMs<=from.atMs || !std::isfinite(from.value) || !std::isfinite(to.value) ||
       ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    // Never audition volume by changing live audio. This is a visual preview.
    if(effect<0 && property==static_cast<int>(LayerProperty::Volume)) return;
    m_curveHover.owner=owner;m_curveHover.effect=effect;m_curveHover.property=property;
    m_curveHover.from=from;m_curveHover.from.easing=easing;m_curveHover.to=to;
    m_curveHover.frame=ImGui::GetFrameCount();m_curveHover.revision=m_effectHistoryRevision;
    m_curveHover.minimum=ImGui::GetItemRectMin();m_curveHover.maximum=ImGui::GetItemRectMax();
}

bool VisualizerEditor::curveHoverActive() const {
    if(!ImGui::GetCurrentContext() || m_curveHover.property<0 ||
       m_curveHover.revision!=m_effectHistoryRevision) return false;
    const int age=ImGui::GetFrameCount()-m_curveHover.frame;
    if(age<0 || age>1 || ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
       ImGui::IsKeyPressed(ImGuiKey_Escape,false)) return false;
    // The inspector may be drawn after the monitor. Accept one frame, but stop
    // immediately when the pointer leaves the preset, not after a timed delay.
    if(!ImGui::IsMouseHoveringRect(m_curveHover.minimum,m_curveHover.maximum,false)) return false;
    const int owner=m_selected>=0 && m_selected<int(m_layers.size()) ? m_layers[m_selected].id : -1;
    return owner==m_curveHover.owner &&
        (m_curveHover.effect<0 ? m_selectedEffectId<0 : m_selectedEffectId==m_curveHover.effect);
}

bool VisualizerEditor::curveHoverValue(int owner,int effect,int property,float& value) const {
    if(!m_curvePreviewRendering || effect!=m_curveHover.effect) return false;
    if(effect<0 && owner!=m_curveHover.owner) return false;
    bool matches=property==m_curveHover.property;
    if(!matches && effect<0 && m_selected>=0 && m_selected<int(m_layers.size()) && m_layers[m_selected].scaleLinked) {
        const int x=static_cast<int>(LayerProperty::ScaleX),y=static_cast<int>(LayerProperty::ScaleY);
        matches=(property==x && m_curveHover.property==y) || (property==y && m_curveHover.property==x);
    }
    if(!matches) return false;
    const float phase=viz::curveHoverPhase(ImGui::GetTime());
    auto from=m_curveHover.from,to=m_curveHover.to;from.atMs=0;to.atMs=1;
    value=sampleCurveTrack({from,to},phase,from.value);
    return std::isfinite(value);
}

void VisualizerEditor::composeMonitorPreview(VisualizerHost& host,ImDrawList* draw,
        const ImVec2& origin,float fit,float atMs,std::vector<CanvasHit>* hits,CanvasSelection* selection) {
    struct Restore {bool& flag;bool previous;~Restore(){flag=previous;}} restore{m_curvePreviewRendering,m_curvePreviewRendering};
    m_curvePreviewRendering=curveHoverActive();
    struct MonitorScope {bool& flag;bool old;~MonitorScope(){flag=old;}} monitor{m_monitorRendering,m_monitorRendering};
    m_monitorRendering=true;
    if(composeCutPreview(host,draw,origin,fit))return;
    if(host.renderer && m_requestedTextureBudgetMiB>0){host.renderer->setImageResidencyBudget(size_t(m_requestedTextureBudgetMiB)*1024*1024);m_requestedTextureBudgetMiB=0;}
    const auto began=std::chrono::steady_clock::now();const size_t first=m_layerPostContexts.size();
    m_previewPassCount=0;
    m_previewWidth=m_previewQuality?m_previewWidth:0;
    if(!composeQualityPreview(host,draw,origin,fit,atMs,hits,selection)) {
        composeLayers(host,draw,origin,fit,atMs,hits,selection);
        if(!m_orderedEffects) appendPostProcessCallback(host,draw,origin,fit,atMs,m_previewPostCallback);
    }
    if(m_curvePreviewRendering) draw->AddText({origin.x+8,origin.y+8},IM_COL32(255,221,142,255),
        uiText("Temporary curve preview on selected object"));
    m_previewPrepareMs=std::chrono::duration<float,std::milli>(std::chrono::steady_clock::now()-began).count();
    if(host.renderer)m_previewTelemetry=host.renderer->previewTelemetry();
    if(m_previewQuality==4 && !m_export.running && host.playing && host.playing()) {
        // Consume each delayed GPU measurement once, and never at a different size.
        const bool fresh=m_previewTelemetry.sample!=m_previewGpuSample &&
            m_previewTelemetry.width==m_previewWidth && m_previewTelemetry.height==m_previewHeight;
        m_adaptivePreview.observe(m_previewPrepareMs,fresh?m_previewTelemetry.gpuMs:0);
        m_previewGpuSample=m_previewTelemetry.sample;
    }
    m_previewPassCount+=m_layerPostContexts.size()-first;
}
bool VisualizerEditor::previewAllowsEffect(const Effect& effect) const {
    return !m_monitorRendering || m_export.running || m_previewEffectMode==0 || (m_previewEffectMode==2 && effect.id==m_selectedEffectId);
}
void VisualizerEditor::drawPreviewTools(GlRenderer* renderer) {
    const char* quality[]={"Preview: fit","Preview: full","Preview: half","Preview: quarter","Preview: automatic"};
    ImGui::SetNextItemWidth(155);
    if(ImGui::BeginCombo("##previewQuality",uiText(quality[m_previewQuality]))) {
        for(int i=0;i<5;++i)if(ImGui::Selectable(uiText(quality[i]),m_previewQuality==i)){m_previewQuality=i;m_adaptivePreview.reset();++m_effectHistoryRevision;}
        ImGui::EndCombo();
    }
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",uiText("Preview resolution only. Full is limited to 4096 pixels on the longest side; export settings are unchanged."));
    if(m_previewQuality==4 && ImGui::IsItemHovered())ImGui::SetTooltip("%s",uiText("Adaptive preview: 320-1280 px while playing, up to 1280 px paused. Target FPS is not guaranteed. Export is unchanged."));
    ImGui::SameLine();
    const char* modes[]={"All effects","Before / bypass FX","Only selected effect"};
    ImGui::SetNextItemWidth(185);
    if(ImGui::BeginCombo("##monitorFx",uiText(modes[m_previewEffectMode]))) {
        for(int i=0;i<3;++i)if(ImGui::Selectable(uiText(modes[i]),m_previewEffectMode==i))m_previewEffectMode=i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();if(ImGui::SmallButton(uiText("Preview diagnostics")))ImGui::OpenPopup("##previewDiagnostics");
    if(ImGui::BeginPopup("##previewDiagnostics")) {
        if(renderer) {
            const auto cache=renderer->compoundCacheStats();bool enabled=cache.enabled;
            if(ImGui::Checkbox(uiText("Group and compound GPU cache"),&enabled))renderer->enableCompoundCache(enabled);
            ImGui::Text("%s: %.1f / 64 MiB (%zu / 8)",uiText("Group cache storage"),cache.bytes/1048576.,cache.entries);
            ImGui::Text("%s: %llu / %llu",uiText("Cache hits / misses"),
                static_cast<unsigned long long>(cache.hits),static_cast<unsigned long long>(cache.misses));
            if(ImGui::Button(uiText("Clear group cache")))renderer->invalidateCompoundCache();
            ImGui::TextWrapped("%s",uiText("Reuses identical group and nested compound contents after two matching renders. Animation stays live. Feedback, masks and unsupported callbacks bypass caching. Session setting; no project changes or disk bake."));
            ImGui::Separator();
        }
        ImGui::Text("%s: %.2f ms",uiText("CPU frame preparation"),m_previewPrepareMs);
        ImGui::Text("%s: %zu",uiText("Render callback stages"),m_previewPassCount);
        ImGui::Text("%s: %d x %d",uiText("Monitor render size"),m_previewWidth,m_previewHeight);
        ImGui::TextWrapped("GPU: %s",m_previewTelemetry.renderer.c_str());
        ImGui::TextWrapped("OpenGL: %s",m_previewTelemetry.version.c_str());
        if(m_previewQuality && m_previewTelemetry.sample)ImGui::Text("%s: %.2f ms (%d x %d)",uiText("GPU monitor (delayed)"),m_previewTelemetry.gpuMs,m_previewTelemetry.width,m_previewTelemetry.height);
        else ImGui::TextDisabled("%s",uiText("GPU timing unavailable or awaiting a monitor sample."));
        ImGui::Text("%s: %.1f / %.1f MiB",uiText("Image texture cache"),m_previewTelemetry.textureBytes/1048576.,m_previewTelemetry.textureBudget/1048576.);
        int cacheMiB=int(m_previewTelemetry.textureBudget/1048576);
        if(ImGui::SliderInt(uiText("Image cache budget (MiB)"),&cacheMiB,128,2048))m_requestedTextureBudgetMiB=cacheMiB;
        ImGui::TextWrapped("%s",uiText("Cache memory excludes effect targets and driver allocations. CPU and GPU overlap; do not add their times. GPU timing excludes UI and export."));
        int target=m_adaptivePreview.targetFps==60?1:0;
        if(ImGui::Combo(uiText("Adaptive preview target"),&target,"30 FPS\0" "60 FPS\0")){m_adaptivePreview.targetFps=target?60:30;m_adaptivePreview.reset();}
        if(ImGui::Button(uiText("Reset adaptive preview")))m_adaptivePreview.reset();
        int bloom=0,feedback=0,modulated=0;
        const auto count=[&](const auto& effects){for(const auto& e:effects)if(e.enabled && m_playheadMs>=e.startMs && m_playheadMs<e.endMs){
            bloom+=e.type==EffectType::Bloom || e.type==EffectType::Glow;feedback+=e.type==EffectType::Feedback;
            modulated+=!e.parameterAudio.empty() && (e.beatSync || e.audioBand!=EffectAudioBand::Off || !e.keys.empty());}};
        count(m_masterEffects);for(const auto& l:m_layers)if(l.visible && m_playheadMs>=l.startMs && m_playheadMs<l.endMs)count(l.effects);
        if(bloom>1)ImGui::TextWrapped("%s",uiText("Several glow effects are active: check for unintended stacked bloom."));
        if(feedback)ImGui::TextWrapped("%s",uiText("Feedback uses frame history; compare playback and export when tuning trails."));
        if(modulated)ImGui::TextWrapped("%s",uiText("Some effects combine audio links with keys or rhythm. Their contributions accumulate."));
        ImGui::EndPopup();
    }
    if(m_previewEffectMode)ImGui::TextDisabled("%s",uiText(m_previewEffectMode==2 && m_selectedEffectId<0?"Select an effect to isolate it in the preview.":"Temporary FX comparison; saved settings and export are unchanged."));
}
}
