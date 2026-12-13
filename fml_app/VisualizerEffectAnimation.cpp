#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
#include <cmath>

namespace fml {
const float* VisualizerEditor::extraEffectValue(const Effect& e,EffectProperty p) {
    switch(p) {
    case EffectProperty::ColorR:return &e.color[0];
    case EffectProperty::ColorG:return &e.color[1];
    case EffectProperty::ColorB:return &e.color[2];
    case EffectProperty::ColorA:return &e.color[3];
    case EffectProperty::Attack:return &e.attackMs;
    case EffectProperty::Decay:return &e.decayMs;
    case EffectProperty::AudioWeight:return &e.audioWeight;
    case EffectProperty::AudioGain:return &e.audioGain;
    case EffectProperty::AudioThreshold:return &e.audioThreshold;
    case EffectProperty::ParticleLife:return &e.particleLife;
    case EffectProperty::ParticleRadius:return &e.particleRadius;
    case EffectProperty::ParticleDamping:return &e.particleDamping;
    case EffectProperty::ParticleSpeedVariation:return &e.particleDesign.speedVariation;
    case EffectProperty::ParticleLifeVariation:return &e.particleDesign.lifeVariation;
    case EffectProperty::ParticleSizeVariation:return &e.particleDesign.sizeVariation;
    case EffectProperty::ParticleEndSize:return &e.particleDesign.endSize;
    case EffectProperty::ParticleStretch:return &e.particleDesign.stretch;
    case EffectProperty::ParticleSpin:return &e.particleDesign.spin;
    case EffectProperty::ParticleWind:return &e.particleDesign.wind;
    case EffectProperty::ParticleEndR:return &e.particleDesign.endColor[0];
    case EffectProperty::ParticleEndG:return &e.particleDesign.endColor[1];
    case EffectProperty::ParticleEndB:return &e.particleDesign.endColor[2];
    case EffectProperty::ParticleEndA:return &e.particleDesign.endColor[3];
    case EffectProperty::ParticleDelay:return &e.particleDesign.delay;
    case EffectProperty::ParticleDuration:return &e.particleDesign.duration;
    case EffectProperty::ParticleTurbulence:return &e.particleDesign.turbulence;
    case EffectProperty::ParticleTurbulenceHz:return &e.particleDesign.turbulenceHz;
    default:return nullptr;
    }
}
const std::vector<VisualizerEditor::FxParamSpec>& VisualizerEditor::extraEffectSpecs(EffectType type) {
    static const std::vector<FxParamSpec> all={
        {EffectProperty::ColorR,"Red",0.005f,0.f,1.f,"%.3f"},
        {EffectProperty::ColorG,"Green",0.005f,0.f,1.f,"%.3f"},
        {EffectProperty::ColorB,"Blue",0.005f,0.f,1.f,"%.3f"},
        {EffectProperty::ColorA,"Opacity",0.005f,0.f,1.f,"%.3f"},
        {EffectProperty::Attack,"Attack",1.f,1.f,2000.f,"%.0f ms"},
        {EffectProperty::Decay,"Decay",1.f,1.f,10000.f,"%.0f ms"},
        {EffectProperty::AudioWeight,"Audio drives size",0.01f,0.f,1.f,"%.2f"},
        {EffectProperty::AudioGain,"Audio gain",0.01f,0.f,8.f,"%.2fx"},
        {EffectProperty::AudioThreshold,"Audio threshold",0.005f,0.f,0.95f,"%.3f"},
        {EffectProperty::ParticleLife,"Lifetime (seconds)",0.01f,0.05f,10.f,"%.2f s"},
        {EffectProperty::ParticleRadius,"Emitter radius",1.f,0.f,2000.f,"%.0f px"},
        {EffectProperty::ParticleDamping,"Damping",0.01f,0.f,10.f,"%.2f"},
        {EffectProperty::ParticleSpeedVariation,"Speed variation",0.01f,0.f,1.f,"%.2f"},
        {EffectProperty::ParticleLifeVariation,"Lifetime variation",0.01f,0.f,1.f,"%.2f"},
        {EffectProperty::ParticleSizeVariation,"Size variation",0.01f,0.f,1.f,"%.2f"},
        {EffectProperty::ParticleEndSize,"End size",0.01f,0.f,4.f,"%.2fx"},
        {EffectProperty::ParticleStretch,"Particle stretch",0.01f,1.f,12.f,"%.2fx"},
        {EffectProperty::ParticleSpin,"Particle spin",1.f,-720.f,720.f,"%.0f deg/s"},
        {EffectProperty::ParticleWind,"Horizontal gravity",1.f,-2000.f,2000.f,"%.0f px/s2"},
        {EffectProperty::ParticleEndR,"End red",0.005f,0.f,1.f,"%.3f"},
        {EffectProperty::ParticleEndG,"End green",0.005f,0.f,1.f,"%.3f"},
        {EffectProperty::ParticleEndB,"End blue",0.005f,0.f,1.f,"%.3f"},
        {EffectProperty::ParticleEndA,"End opacity",0.005f,0.f,1.f,"%.3f"},
        {EffectProperty::ParticleDelay,"Emission delay",0.01f,0.f,60.f,"%.2f s"},
        {EffectProperty::ParticleDuration,"Emission duration",0.01f,0.f,60.f,"%.2f s"},
        {EffectProperty::ParticleTurbulence,"Turbulence displacement",1.f,0.f,400.f,"%.1f px"},
        {EffectProperty::ParticleTurbulenceHz,"Turbulence frequency",0.01f,.05f,12.f,"%.2f Hz"},
    };
    static const auto catalog=[] {
        std::vector<std::vector<FxParamSpec>> result(static_cast<int>(EffectType::Starburst)+1);
        for(const auto& fx:fxCatalog()) for(const auto& p:all) {
            const bool colour=p.property>=EffectProperty::ColorR && p.property<=EffectProperty::ColorA;
            const bool alpha=p.property==EffectProperty::ColorA;
            const bool generator=fx.type==EffectType::BeatFlash || fx.type==EffectType::Ripple || fx.type==EffectType::BeatParticles;
            if(colour && (!fx.colorLabel || creativeIndexFor(fx.type)>=0 || (alpha && !generator))) continue;
            if(p.property>=EffectProperty::ParticleLife && fx.type!=EffectType::BeatParticles) continue;
            result[static_cast<int>(fx.type)].push_back(p);
        }
        return result;
    }();
    return catalog[std::clamp(static_cast<int>(type),0,static_cast<int>(catalog.size())-1)];
}

bool VisualizerEditor::continuousEffectProperty(EffectType type,EffectProperty property) {
    if(!fxSpecFor(type,property)) return false;
    if(property==EffectProperty::Speed) return fxOf(type).freeSpeed;
    const int slot=paramIndexOf(property);
    if((type==EffectType::Mirror && (slot==0 || slot==2 || slot==9 || slot==11)) ||
       (type==EffectType::BlackBars && slot==0) || (type==EffectType::Pulse && slot==2) ||
       ((type==EffectType::Blur || type==EffectType::Glow) && slot==5) ||
       ((type==EffectType::Spin || type==EffectType::CameraZoom) && slot==9) ||
       (type==EffectType::Shake && slot==10) || (type==EffectType::Starburst && slot==3)) return false;
    return true;
}
std::array<float,4> VisualizerEditor::effectColorAt(const Effect& e,float at) const {
    auto colour=e.color;
    if(creativeIndexFor(e.type)>=0) {
        if(e.animateColor && fxOf(e.type).colorLabel)
            for(int c=0;c<3;++c) colour[c]=std::clamp(evaluateEffectProperty(e,paramProperty(9+c),at),0.f,1.f);
    } else for(int c=0;c<4;++c)
        colour[c]=std::clamp(evaluateEffectProperty(e,static_cast<EffectProperty>(int(EffectProperty::ColorR)+c),at),0.f,1.f);
    return colour;
}
viz::ParticleDesign VisualizerEditor::particleDesignAt(const Effect& e,float at) const {
    auto design=e.particleDesign;
    design.speedVariation=evaluateEffectProperty(e,EffectProperty::ParticleSpeedVariation,at);
    design.lifeVariation=evaluateEffectProperty(e,EffectProperty::ParticleLifeVariation,at);
    design.sizeVariation=evaluateEffectProperty(e,EffectProperty::ParticleSizeVariation,at);
    design.endSize=evaluateEffectProperty(e,EffectProperty::ParticleEndSize,at);
    design.stretch=evaluateEffectProperty(e,EffectProperty::ParticleStretch,at);
    design.spin=evaluateEffectProperty(e,EffectProperty::ParticleSpin,at);
    design.wind=evaluateEffectProperty(e,EffectProperty::ParticleWind,at);
    design.endColor[0]=evaluateEffectProperty(e,EffectProperty::ParticleEndR,at);
    design.endColor[1]=evaluateEffectProperty(e,EffectProperty::ParticleEndG,at);
    design.endColor[2]=evaluateEffectProperty(e,EffectProperty::ParticleEndB,at);
    design.endColor[3]=evaluateEffectProperty(e,EffectProperty::ParticleEndA,at);
    design.delay=evaluateEffectProperty(e,EffectProperty::ParticleDelay,at);
    design.duration=evaluateEffectProperty(e,EffectProperty::ParticleDuration,at);
    design.turbulence=evaluateEffectProperty(e,EffectProperty::ParticleTurbulence,at);
    design.turbulenceHz=evaluateEffectProperty(e,EffectProperty::ParticleTurbulenceHz,at);
    return viz::sanitizeParticleDesign(design);
}
bool VisualizerEditor::usesExtendedEffectCurves() const {
    const auto extended=[](const Effect& e) {
        for(const auto& k:e.keys) if(int(k.property)>=14) return true;
        for(const auto& l:e.patternLinks) if(l.property>=14) return true;
        return false;
    };
    for(const auto& e:m_masterEffects) if(extended(e)) return true;
    for(const auto& l:m_layers) for(const auto& e:l.effects) if(extended(e)) return true;
    for(const auto& c:m_automationClips) if(int(c.property)>=14) return true;
    return false;
}
void VisualizerEditor::drawEffectColorControls(Effect& e,float at) {
    const bool creative=creativeIndexFor(e.type)>=0;
    auto colour=effectColorAt(e,at);
    if(ImGui::ColorEdit3(uiText(fxOf(e.type).colorLabel),colour.data())) {
        for(int c=0;c<3;++c) {
            if(creative && !e.animateColor) e.color[c]=colour[c];
            else setEffectPropertyAt(e,creative ? paramProperty(9+c) :
                static_cast<EffectProperty>(int(EffectProperty::ColorR)+c),at,colour[c]);
        }
        markDirty();
    }
    if(creative && ImGui::Checkbox(uiText("Animate colour"),&e.animateColor)) {
        if(e.animateColor) for(int c=0;c<3;++c) {
            const auto p=paramProperty(9+c);
            if(std::none_of(e.keys.begin(),e.keys.end(),[&](const auto& k){return k.property==p;})) e.params[9+c]=e.color[c];
        }
        markDirty();
    }
    if((!creative || e.animateColor) && ImGui::TreeNode(uiText("Colour curves"))) {
        const int channels=!creative && (e.type==EffectType::BeatFlash || e.type==EffectType::Ripple || e.type==EffectType::BeatParticles) ? 4 : 3;
        for(int c=0;c<channels;++c) {
            const auto p=creative ? paramProperty(9+c) : static_cast<EffectProperty>(int(EffectProperty::ColorR)+c);
            const auto* spec=fxSpecFor(e.type,p);
            if(spec) effectPropertyDrag(e,p,uiText(spec->label),at,spec->step,spec->min,spec->max,spec->format);
        }
        const auto preset=[&](const char* label,std::array<float,3> rgb) {
            if(ImGui::SmallButton(uiText(label))) for(int c=0;c<3;++c)
                setEffectPropertyAt(e,creative ? paramProperty(9+c) : static_cast<EffectProperty>(int(EffectProperty::ColorR)+c),at,rgb[c]);
        };
        preset("Pink",{{1,.08f,.42f}});ImGui::SameLine();preset("Blue",{{.08f,.3f,1}});
        ImGui::TreePop();
    }
}
void VisualizerEditor::prepareEffectPropertyAnimation(Effect& e,EffectProperty p) {
    const int slot=paramIndexOf(p);
    if(creativeIndexFor(e.type)>=0 && fxOf(e.type).colorLabel && slot>=9 && slot<=11 && !e.animateColor) {
        for(int c=0;c<3;++c) if(std::none_of(e.keys.begin(),e.keys.end(),[&](const auto& k){return k.property==paramProperty(9+c);}))
            e.params[9+c]=e.color[c];
        e.animateColor=true;
    }
}
void VisualizerEditor::openEffectCurveDialog(EffectProperty p) {
    if(!selectedEffect()) return;
    if(!continuousEffectProperty(selectedEffect()->type,p)) p=EffectProperty::Amount;
    m_effectCurveDialogOpen=true;m_effectCurveDialogId=m_selectedEffectId;
    m_effectKeyframeProperty=static_cast<int>(p);
    const int owner=m_selected>=0 ? m_layers[m_selected].id : -1;
    // Select an endpoint so the easing choices are immediately available.
    const EffectKeyframe* last=nullptr;
    for(const auto& k:selectedEffect()->keys) if(k.property==p && (!last || k.atMs>last->atMs)) last=&k;
    m_selectedKeys.clear();if(last) m_selectedKeys.push_back({owner,m_selectedEffectId,int(p),last->atMs});
}
bool VisualizerEditor::createEffectTransition(Effect& e,EffectProperty p,int owner) {
    if(!continuousEffectProperty(e.type,p) || (owner>=0 && layerEditingLocked(owner)) ||
        !std::isfinite(e.startMs) || !std::isfinite(e.endMs) || e.endMs-e.startMs<=1) return false;
    int count=0;float only=0;
    for(const auto& k:e.keys) if(k.property==p) {++count;only=k.atMs;}
    if(count>=2) return false;
    prepareEffectPropertyAnimation(e,p);
    if(count==0) {
        e.keys.push_back({p,e.startMs,staticEffectProperty(e,p),0});
        e.keys.push_back({p,e.endMs,staticEffectProperty(e,p),0});
    } else {
        const float at=std::abs(only-e.endMs)>.5f ? e.endMs : e.startMs;
        e.keys.push_back({p,at,evaluateEffectPropertyBase(e,p,at),0});
    }
    std::stable_sort(e.keys.begin(),e.keys.end(),[](const auto& a,const auto& b){return a.atMs<b.atMs;});
    m_selectedKeys.clear();
    for(const auto& k:e.keys) if(k.property==p) m_selectedKeys={{owner,e.id,int(p),k.atMs}};
    markDirty();return true;
}
void VisualizerEditor::drawEffectCurveDialog(VisualizerHost& host) {
    if(!m_effectCurveDialogOpen) return;
    auto* effect=selectedEffect();
    if(!effect || effect->id!=m_effectCurveDialogId || !m_open) {m_effectCurveDialogOpen=false;return;}
    ImGui::SetNextWindowSize({760,540},ImGuiCond_FirstUseEver);
    const auto title=uiWindowTitle("Effect curves","effect-curves");
    if(ImGui::Begin(title.c_str(),&m_effectCurveDialogOpen)) {
        const int owner=m_selected>=0 ? m_layers[m_selected].id : -1;
        const bool locked=owner>=0 && layerEditingLocked(owner);
        auto p=static_cast<EffectProperty>(m_effectKeyframeProperty);
        if(!continuousEffectProperty(effect->type,p)) m_effectKeyframeProperty=0;
        p=static_cast<EffectProperty>(m_effectKeyframeProperty);
        ImGui::TextWrapped("%s",uiText("Choose a property, create two keys, then edit their values and the curve. Hover previews the selected object."));
        ImGui::BeginDisabled(locked);
        if(ImGui::Button(uiText("Create transition keys"))) createEffectTransition(*effect,p,owner);
        std::vector<EffectKeyframe*> keys;
        for(auto& key:effect->keys) if(key.property==p) keys.push_back(&key);
        std::sort(keys.begin(),keys.end(),[](const auto* a,const auto* b){return a->atMs<b->atMs;});
        if(keys.size()==2) if(const auto* spec=fxSpecFor(effect->type,p)) {
            for(int end=0;end<2;++end) {
                if(end) ImGui::SameLine();ImGui::SetNextItemWidth(140);
                float value=keys[end]->amount;
                const bool freeRotation=(effect->type==EffectType::CameraZoom && p==paramProperty(2)) ||
                    (effect->type==EffectType::Pulse && p==paramProperty(10));
                const char* label=uiText(end ? "End value" : "Start value");
                const bool changed=freeRotation ? ImGui::InputFloat(label,&value,1,15,spec->format) :
                    ImGui::DragFloat(label,&value,spec->step,spec->min,spec->max,spec->format);
                if(changed && std::isfinite(value))
                    setEffectPropertyAt(*effect,p,keys[end]->atMs,value);
            }
            if(keys[0]->amount==keys[1]->amount)
                ImGui::TextWrapped("%s",uiText("Equal values stay still. Change the start or end value to animate."));
        }
        ImGui::EndDisabled();
        if(effect->type==EffectType::BeatParticles && !effect->particleEngine)
            ImGui::TextWrapped("%s",uiText("Enable Particle emitter v2 for lifetime and physics curves."));
        if(effect->audioBand==EffectAudioBand::Off)
            ImGui::TextDisabled("%s",uiText("Audio curves require an audio reaction band."));
        drawAutomationGraph(host);
    }
    ImGui::End();
}
}
