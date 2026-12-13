#include "Visualizer.hpp"
#include "UiText.hpp"
#include "VisualizerWidgets.hpp"
#include "../fml_core/VisualParticleTriggers.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
namespace fml {
void VisualizerEditor::drawParticleControls(Effect& effect,float atMs) {
    const auto control=[&](EffectProperty p) {const auto* s=fxSpecFor(effect.type,p);if(s) effectPropertyDrag(effect,p,uiText(s->label),atMs,s->step,s->min,s->max,s->format);};
    if(ImGui::Checkbox(uiText("Particle emitter v2"),&effect.particleEngine)) markDirty();
    if(!effect.particleEngine) return;
    auto& design=effect.particleDesign;
    if(ImGui::Checkbox(uiText("Renewed particle appearance"),&design.enabled)) markDirty();
    if(ImGui::Checkbox(uiText("Continuous emission"),&effect.particleContinuous)) markDirty();
    control(EffectProperty::ParticleLife);control(EffectProperty::ParticleRadius);
    if(design.enabled) {
        const char* shapes[]={uiText("Soft light"),uiText("Spark"),uiText("Diamond")};
        ImGui::TextWrapped("%s",uiText("Particle appearance"));ImGui::SetNextItemWidth(-1);
        if(ImGui::Combo("##particle-shape",&design.shape,shapes,3)) markDirty();
        const char* emitters[]={uiText("Disc"),uiText("Ring"),uiText("Rectangle"),uiText("Line")};
        ImGui::TextWrapped("%s",uiText("Emitter shape"));ImGui::SetNextItemWidth(-1);
        if(ImGui::Combo("##emitter-shape",&design.emitterShape,emitters,4)) markDirty();
        if(ImGui::Checkbox(uiText("Colour over lifetime"),&design.colorOverLife)) markDirty();
        if(design.colorOverLife) {
            ImGui::TextWrapped("%s",uiText("End colour"));
            auto colour=particleDesignAt(effect,atMs).endColor;
            if(ImGui::ColorEdit4("##particle-end-color",colour.data(),ImGuiColorEditFlags_NoInputs))
                for(int c=0;c<4;++c) setEffectPropertyAt(effect,static_cast<EffectProperty>(int(EffectProperty::ParticleEndR)+c),atMs,colour[c]);
            if(ImGui::TreeNode(uiText("End colour curves"))) {
                for(int c=0;c<4;++c) control(static_cast<EffectProperty>(int(EffectProperty::ParticleEndR)+c));
                ImGui::TreePop();
            }
        }
        if(ImGui::CollapsingHeader(uiText("Particle motion and variation"))) {
            control(EffectProperty::ParticleSpeedVariation);
            control(EffectProperty::ParticleLifeVariation);
            control(EffectProperty::ParticleSizeVariation);
            control(EffectProperty::ParticleEndSize);
            control(EffectProperty::ParticleStretch);
            control(EffectProperty::ParticleSpin);
            control(EffectProperty::ParticleWind);
            control(EffectProperty::ParticleTurbulence);control(EffectProperty::ParticleTurbulenceHz);
            if(ImGui::Checkbox(uiText("Leave trail along emitter path"),&design.leaveTrail)) markDirty();
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText("New particles follow animated emitter offsets. Existing particles keep their birth position."));
        }
        if(ImGui::CollapsingHeader(uiText("Emission timing"))) {
            control(EffectProperty::ParticleDelay);
            control(EffectProperty::ParticleDuration);
            ImGui::TextWrapped("%s",uiText("Zero duration emits until the clip ends. Existing particles finish their lifetime."));
        }
    }
    if(ImGui::CollapsingHeader(uiText("Particle physics"))) {
        control(EffectProperty::ParticleDamping);
        ImGui::TextWrapped("%s",uiText("Random seed"));ImGui::SetNextItemWidth(-1);
        if(ImGui::InputInt("##particle-seed",&effect.particleSeed)) {effect.particleSeed=std::clamp(effect.particleSeed,0,1000000);markDirty();}
    }
    ImGui::TextWrapped("%s",uiText("Count means particles/second in continuous mode, particles/burst otherwise. Lifetime can overlap several beats."));
}

std::vector<viz::ParticlePoint> VisualizerEditor::evaluateParticles(const Effect& effect,float atMs) const {
    if(!std::isfinite(atMs) || !effect.enabled || atMs<effect.startMs || atMs>=effect.endMs) return {};
    viz::ParticleSettings settings;
    const auto param=[&](int i){return evaluateEffectProperty(effect,paramProperty(i),atMs);};
    settings.rate=param(0);settings.speed=param(1)*m_canvasHeight*.25f;settings.size=param(2)*4;
    settings.spread=param(3)*.01745329252f;settings.gravity=param(4)*m_canvasHeight*.2f;settings.fade=param(5);
    settings.direction=-1.5707963f+param(9)*.01745329252f;settings.radius=evaluateEffectProperty(effect,EffectProperty::ParticleRadius,atMs);
    settings.life=evaluateEffectProperty(effect,EffectProperty::ParticleLife,atMs);
    settings.damping=evaluateEffectProperty(effect,EffectProperty::ParticleDamping,atMs);settings.continuous=effect.particleContinuous;
    settings.period=effect.beatSync ? float(sourceBeatLengthMs(atMs)*std::max(.0625f,effect.beatsPerCycle)*.001)
        : 1.f/std::max(.01f,evaluateEffectProperty(effect,EffectProperty::Speed,atMs));
    settings.seed=uint32_t(effect.particleSeed);settings.design=particleDesignAt(effect,atMs);
    std::vector<viz::ParticlePoint> result;
    const auto append=[&](float elapsed,float baseMs,float velocity) {
        for(auto p:viz::particlesAt(elapsed,settings)) {
            if(result.size()>=2048) break;
            const float sampleAt=settings.design.enabled && settings.design.leaveTrail ? baseMs+p.birthSeconds*1000.f : atMs;
            p.x+=evaluateEffectProperty(effect,paramProperty(10),sampleAt);
            p.y+=evaluateEffectProperty(effect,paramProperty(11),sampleAt);
            p.alpha*=velocity;result.push_back(p);
        }
    };
    if(effect.patternId<0 && effect.triggerLaneId<0) {
        append((atMs-effectContentStart(effect))*.001f,effectContentStart(effect),1);return result;
    }
    // Overlapping bursts by document time, never playback history.
    // Old v2 documents retain the latest-hit-only appearance.
    std::vector<viz::PatternHit> hits;
    if(settings.design.enabled && effect.patternId>=0) {
        const double first=std::max(double(effectContentStart(effect)+settings.design.delay*1000),double(atMs-settings.life*1000));
        const double last=settings.design.duration>0 ? std::min(double(atMs),std::nextafter(double(effectContentStart(effect)+(settings.design.delay+settings.design.duration)*1000),-std::numeric_limits<double>::infinity())) : double(atMs);
        hits=viz::particlePatternHits(m_patterns,effect.patternId,effect.patternLane,first,last);
    }
    float cursor=atMs;
    for(int batch=0;batch<(settings.design.enabled ? 2048 : 1) && result.size()<2048;++batch) {
        if(settings.design.enabled && effect.patternId>=0 && batch>=int(hits.size())) break;
        auto hit=settings.design.enabled && effect.patternId>=0 ? hits[batch] :
            m_patterns.latest(effect.patternId,cursor,effect.patternLane);
        if(effect.patternId<0) if(const auto* lane=triggerLaneById(effect.triggerLaneId)) {
            const float last=lastTriggerAt(*lane,cursor);
            hit.valid=last>=effectContentStart(effect);hit.atMs=last;hit.eventId=int(last);hit.velocity=1;
        }
        if(!hit.valid || hit.atMs<effectContentStart(effect) || atMs-hit.atMs>=settings.life*1000.f) break;
        const float elapsed=(atMs-float(hit.atMs))*.001f;
        const float sinceStart=(float(hit.atMs)-effectContentStart(effect))*.001f;
        const auto design=settings.design;
        const bool inWindow=!design.enabled || (sinceStart>=design.delay &&
            (design.duration<=0 || sinceStart<design.delay+design.duration));
        if(inWindow) {
            settings.continuous=false;settings.period=settings.life+1;
            settings.seed=uint32_t(effect.particleSeed)+uint32_t(hit.eventId);
            if(design.enabled) settings.seed+=uint32_t(std::max(0,hit.clipId))*747796405u+uint32_t(hit.atMs)*2891336453u;
            settings.design.delay=0;settings.design.duration=0;
            append(elapsed,float(hit.atMs),design.enabled ? std::clamp(hit.velocity,0.f,1.f) : 1.f);
            settings.design=design;
        }
        cursor=std::nextafter(float(hit.atMs),-std::numeric_limits<float>::infinity());
    }
    return result;
}

void VisualizerEditor::drawParticlesV2(VisualizerHost& host,ImDrawList* draw,const ImVec2& origin,float fit,float atMs,const Effect& effect) {
    const float amount=std::clamp(evaluateEffectAmount(effect,atMs)*effectAudioDrive(host,effect,atMs)*refinedClipGain(effect,atMs),0.f,1.f);
    if(amount<=0 || fit<=0) return;
    const auto design=particleDesignAt(effect,atMs);
    const auto startColour=effectColorAt(effect,atMs);
    const ImVec2 centre(origin.x+m_canvasWidth*.5f*fit,origin.y+m_canvasHeight*.5f*fit);
    for(const auto& p:evaluateParticles(effect,atMs)) {
        const ImVec2 point(centre.x+p.x*fit,centre.y+p.y*fit);
        auto colour=startColour;
        if(design.enabled && design.colorOverLife)
            for(int i=0;i<4;++i) colour[i]+=(design.endColor[i]-colour[i])*p.phase;
        ImVec4 c(colour[0],colour[1],colour[2],colour[3]*p.alpha*amount);
        const float radius=std::max(.25f,p.size*fit);
        if(!design.enabled) {draw->AddCircleFilled(point,radius,ImGui::ColorConvertFloat4ToU32(c),12);continue;}
        if(p.size<=0 || c.w<=.0001f) continue;
        if(design.shape==0) {
            for(int ring=5;ring>=1;--ring) {
                auto light=c;light.w*=.28f;
                draw->AddCircleFilled(point,radius*float(ring)/5.f,ImGui::ColorConvertFloat4ToU32(light),16);
            }
        } else {
            const float cs=std::cos(p.angle),sn=std::sin(p.angle);
            const auto vertex=[&](float x,float y){return ImVec2(point.x+x*cs-y*sn,point.y+x*sn+y*cs);};
            const float length=radius*design.stretch;
            if(design.shape==1) draw->AddQuadFilled(vertex(-length,-radius*.32f),vertex(length,-radius*.32f),
                vertex(length,radius*.32f),vertex(-length,radius*.32f),ImGui::ColorConvertFloat4ToU32(c));
            else draw->AddQuadFilled(vertex(-length,0),vertex(0,-radius),vertex(length,0),vertex(0,radius),ImGui::ColorConvertFloat4ToU32(c));
        }
    }
}
} // namespace fml
