#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualMaskProperties.hpp"
#include <algorithm>
#include <cmath>
namespace fml {
VisualizerEditor::ParameterAudioScope::ParameterAudioScope(VisualizerEditor& e,VisualizerHost& h):editor(e),previous(e.m_parameterAudioHost) {
    e.m_parameterAudioHost=&h;if(!h.audioAnalysisRevision)e.m_parameterBandCache.clear();
}
VisualizerEditor::ParameterAudioScope::~ParameterAudioScope(){
    if(!editor.m_parameterAudioHost || !editor.m_parameterAudioHost->audioAnalysisRevision)editor.m_parameterBandCache.clear();
    editor.m_parameterAudioHost=previous;
}
bool VisualizerEditor::usesExtendedControls() const {
    for(const auto& e:m_masterEffects)if(!e.parameterAudio.empty())return true;
    for(const auto& l:m_layers){if(viz::videoTimeConfigured(l.videoTime) || !l.parameterAudio.empty())return true;
        for(const auto& e:l.effects)if(!e.parameterAudio.empty())return true;}
    return false;
}
float VisualizerEditor::modulateParameter(const std::vector<viz::ParameterAudio>& links,int property,float base,float at) const {
    if(!m_parameterAudioHost || (!m_parameterAudioHost->renderAudioMix && !m_parameterAudioHost->spectrumBands))return base;
    for(const auto& p:links)if(p.enabled && p.property==property) {
        Layer source;source.spectrumSourceMode=p.sourceMode;source.spectrumSourceIds=p.sourceIds;source.spectrumSourceGains=p.sourceGains;
        const int rate=m_parameterAudioHost->audioSampleRate?m_parameterAudioHost->audioSampleRate():48000;
        const double upper=std::clamp(rate*.45,100.,16000.);
        // Host fallback may return fewer bands: build its selection once for
        // each actual size, not once for every sample of the envelope.
        size_t selectedSize=size_t(-1);std::vector<size_t> selected;
        int nearest=0;
        const auto sample=[&](double time) {
            // Share the spectrum across linked parameters; no audio gain or
            // transport mutations. Ten-ms sampling grid plus exact final time.
            const auto bands=spectrumSourceBands(*m_parameterAudioHost,source,time,32);float energy=0;int count=0;
            if(p.lowHz>upper)return 0.f;
            if(selectedSize!=bands.size()) {
                selectedSize=bands.size();selected.clear();
                for(size_t i=0;i<bands.size();++i) {
                    const double hz=45.*std::pow(upper/45.,double(i)/std::max<size_t>(1,bands.size()-1));
                    if(hz>=p.lowHz && hz<=p.highHz)selected.push_back(i);
                }
                if(selected.empty() && !bands.empty()) {
                    const double center=std::sqrt(double(p.lowHz)*p.highHz);
                    nearest=std::clamp(int(std::lround(std::log(center/45.)/std::log(upper/45.)*(bands.size()-1))),0,int(bands.size()-1));
                }
            }
            for(size_t i:selected){energy+=bands[i]*bands[i];++count;}
            // Narrow custom bands sample the closest bin rather than silently
            // doing nothing when no bin centre falls inside the selected range.
            if(!count && !bands.empty()) {
                return bands[nearest];
            }
            return count?std::sqrt(energy/count):0.f;
        };
        float response=viz::parameterEnvelope(p,at,sample);if(p.inverted)response=1-response;
        const float value=base+p.amount*response;
        return std::clamp(std::isfinite(value)?value:base,p.minimum,p.maximum);
    }
    return base;
}
void VisualizerEditor::drawParameterAudio(std::vector<viz::ParameterAudio>& links,Layer* layer,Effect* effect) {
    if(!ImGui::CollapsingHeader(uiText("Audio to parameter"),links.empty()?0:ImGuiTreeNodeFlags_DefaultOpen))return;
    ImGui::PushID("parameter-audio");
    std::vector<FxParamSpec> options;
    if(effect) {
        for(int i=0;i<int(EffectProperty::Count);++i) {
            const auto p=static_cast<EffectProperty>(i);
            if(continuousEffectProperty(effect->type,p))if(const auto* spec=fxSpecFor(effect->type,p))options.push_back(*spec);
        }
    } else if(layer) {
        for(auto p:{LayerProperty::X,LayerProperty::Y,LayerProperty::ScaleX,LayerProperty::ScaleY,LayerProperty::Rotation,
            LayerProperty::Opacity,LayerProperty::ColorR,LayerProperty::ColorG,LayerProperty::ColorB,LayerProperty::ColorA,
            LayerProperty::TiltX,LayerProperty::TiltY,LayerProperty::Depth}) {
            float low=-10000,high=10000;
            if(p==LayerProperty::ScaleX || p==LayerProperty::ScaleY){low=.01f;high=20;}
            if(p>=LayerProperty::Opacity && p<=LayerProperty::ColorA){low=0;high=1;}
            if(p==LayerProperty::TiltX || p==LayerProperty::TiltY){low=-89;high=89;}
            options.push_back({static_cast<EffectProperty>(int(p)),propertyLabel(p),.01f,low,high,"%.3f"});
        }
    }
    if(layer && layer->mask.mode && layer->type!=LayerType::Audio && !layer->audioGroup) {
        for(int i=layer->mask.mode>=3?0:5;i<7;++i) {
            const auto& p=viz::maskProperties()[i];
            options.push_back({static_cast<EffectProperty>(int(LayerProperty::MaskCenterX)+i),p.name,p.step,p.minimum,p.maximum,p.format});
        }
    }
    if(options.empty()){ImGui::PopID();return;}
    auto chosen=std::find_if(options.begin(),options.end(),[&](const auto& p){return int(p.property)==m_parameterAudioProperty;});
    if(chosen==options.end()){chosen=options.begin();m_parameterAudioProperty=int(chosen->property);}
    const auto label=[](const char* s){ImGui::TextWrapped("%s",uiText(s));ImGui::SetNextItemWidth(-1.f);};
    label("Target parameter");
    if(ImGui::BeginCombo("##property",uiText(chosen->label))) {
        for(auto& p:options) {
            const bool linked=std::any_of(links.begin(),links.end(),[&](const auto& l){return l.property==int(p.property) && l.enabled;});
            const std::string name=std::string(linked?"[A] ":"")+uiText(p.label);
            if(ImGui::Selectable(name.c_str(),int(p.property)==m_parameterAudioProperty)){m_parameterAudioProperty=int(p.property);chosen=options.begin()+(&p-options.data());}
        }ImGui::EndCombo();
    }
    auto found=std::find_if(links.begin(),links.end(),[&](const auto& p){return p.property==m_parameterAudioProperty;});
    bool enabled=found!=links.end() && found->enabled;
    bool changed=false;
    if(ImGui::Checkbox(uiText("Link parameter to audio"),&enabled)) {
        if(found==links.end() && enabled) {
            viz::ParameterAudio p;p.property=m_parameterAudioProperty;p.minimum=chosen->min;p.maximum=chosen->max;
            p.amount=std::min(40.f,(p.maximum-p.minimum)*.1f);links.push_back(p);found=links.end()-1;
        }
        if(found!=links.end())found->enabled=enabled;
        if(effect && enabled)prepareEffectPropertyAnimation(*effect,chosen->property);
        changed=true;
    }
    if(found!=links.end() && enabled) {
        auto& p=*found;
        const char* sources[]={"Master mix","One audio file","Two audio files"};
        label("Audio source");if(ImGui::BeginCombo("##parameter-source",uiText(sources[p.sourceMode]))) {
            for(int i=0;i<3;++i)if(ImGui::Selectable(uiText(sources[i]),i==p.sourceMode)){p.sourceMode=i;changed=true;}ImGui::EndCombo();
        }
        for(int slot=0;slot<p.sourceMode;++slot) {
            ImGui::PushID(slot);const int selected=layerIndexById(p.sourceIds[slot]);
            label(slot==0?"Audio file 1":"Audio file 2");
            if(ImGui::BeginCombo("##source",selected>=0?m_layers[selected].name.c_str():uiText("Select an audio source..."))) {
                for(const auto& source:m_layers)if(feedsAudio(source)){ImGui::PushID(source.id);
                    if(ImGui::Selectable(source.name.c_str(),source.id==p.sourceIds[slot])){p.sourceIds[slot]=source.id;changed=true;}ImGui::PopID();}
                ImGui::EndCombo();
            }
            changed|=ImGui::SliderFloat(uiText("Analysis weight"),&p.sourceGains[slot],0,2,"%.2fx");
            if(selected<0 || !feedsAudio(m_layers[selected]))ImGui::TextWrapped("%s",uiText("Missing or unselected source: this input is silent, not Master."));
            ImGui::PopID();
        }
        const auto drag=[&](const char* name,float& v,float step,float low,float high,const char* fmt) {
            ImGui::PushID(name);label(name);const bool edited=ImGui::DragFloat("##v",&v,step,low,high,fmt,ImGuiSliderFlags_AlwaysClamp);ImGui::PopID();return edited;
        };
        label("Frequency band");
        const char* keys[]={"Full spectrum","Bass","Midrange","Treble","Custom band"};
        int band=p.lowHz==45 && p.highHz==16000?0:p.lowHz==45 && p.highHz==250?1:p.lowHz==250 && p.highHz==4000?2:p.lowHz==4000 && p.highHz==16000?3:4;
        if(ImGui::BeginCombo("##band",uiText(keys[band]))) {
            const float limits[][2]={{45,16000},{45,250},{250,4000},{4000,16000},{100,1000}};
            for(int i=0;i<5;++i)if(ImGui::Selectable(uiText(keys[i]),i==band)){p.lowHz=limits[i][0];p.highHz=limits[i][1];changed=true;}
            ImGui::EndCombo();
        }
        changed|=drag("Modulation amount",p.amount,.01f,-100000,100000,"%.3f");
        changed|=drag("Response smoothing (ms)",p.releaseMs,1,0,2000,"%.0f");
        if(ImGui::TreeNode(uiText("Detailed audio response"))) {
            changed|=drag("Low frequency (Hz)",p.lowHz,1,45,15999,"%.0f");
            changed|=drag("High frequency (Hz)",p.highHz,1,p.lowHz+1,16000,"%.0f");p.highHz=std::max(p.highHz,p.lowHz+1);
            changed|=drag("Detection threshold",p.threshold,.005f,0,.99f,"%.3f");
            changed|=drag("Audio gain",p.gain,.01f,0,20,"%.2f");
            changed|=drag("Attack (ms)",p.attackMs,1,0,2000,"%.0f");
            changed|=drag("Output minimum",p.minimum,.01f,chosen->min,chosen->max,"%.3f");
            changed|=drag("Output maximum",p.maximum,.01f,p.minimum,chosen->max,"%.3f");p.maximum=std::max(p.maximum,p.minimum);
            changed|=ImGui::Checkbox(uiText("Invert audio response"),&p.inverted);
            ImGui::TreePop();
        }
        const float at=m_playheadMs;
        const float base=effect?evaluateEffectPropertyBase(*effect,chosen->property,at):sampleProperty(*layer,static_cast<LayerProperty>(p.property),at);
        const float final=modulateParameter(links,p.property,base,at);
        ImGui::Text("%s: %.3f  +  %.3f  =  %.3f",uiText("Base / audio / result"),base,final-base,final);
        ImGui::ProgressBar(std::clamp((final-p.minimum)/std::max(.0001f,p.maximum-p.minimum),0.f,1.f),{-1,6},"");
        ImGui::TextWrapped("%s",uiText("Audio adds to existing keyframes. Other rhythm controls still apply; disable them to use this link alone."));
        if(ImGui::SmallButton(uiText("Remove audio link"))){links.erase(found);changed=true;}
    }
    if(changed)markDirty();ImGui::PopID();
}
}
