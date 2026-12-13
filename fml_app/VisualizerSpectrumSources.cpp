#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualSpectrumAnalysis.hpp"
#include <algorithm>
#include <cmath>

namespace fml {
// Use the same offline mixer as export, with a private gain vector. This never
// changes playback gains or transport, including while inspecting a paused frame.
std::vector<float> VisualizerEditor::spectrumSourcePcm(VisualizerHost& host,const Layer& layer,double center,double span) const {
    const int rate=host.audioSampleRate ? host.audioSampleRate() : 48000;
    const int channels=host.audioChannels ? host.audioChannels() : 2;
    if(!host.renderAudioMix || rate<8000 || rate>192000 || channels<1 || channels>8 || !std::isfinite(center) || !std::isfinite(span)) return {};
    const size_t frames=std::clamp<size_t>(size_t(std::clamp(span,1.,500.)*rate/1000.+.5),1,96000);
    std::vector<float> mono(frames,0),weights(m_audioTrackNames.size(),layer.spectrumSourceMode==0 ? 1.f : 0.f);
    if(layer.spectrumSourceMode) for(int slot=0;slot<std::clamp(layer.spectrumSourceMode,1,2);++slot) {
        const int i=layerIndexById(layer.spectrumSourceIds[slot]);
        if(i<0 || !feedsAudio(m_layers[i])) continue;
        const int track=m_layers[i].audioTrack;
        // Selecting the same file twice does not double its level.
        if(track>=0 && size_t(track)<weights.size()) weights[track]=std::max(weights[track],layer.spectrumSourceGains[slot]);
    }
    if(weights.empty() || std::none_of(weights.begin(),weights.end(),[](float w){return w>0;})) return mono;
    const double first=center-span*.5;
    std::vector<float> gains(weights.size()),pans(weights.size());std::vector<short> pcm;
    // ~1.3 ms at 48 kHz: envelopes are evaluated on document time, never on
    // the last playback position. Split blocks exactly at timeline boundaries.
    for(size_t begin=0;begin<frames;) {
        const double ms=first+double(begin)*1000/rate;
        if(ms<0) {++begin;continue;}
        size_t count=std::min<size_t>(64,frames-begin);
        for(const auto& l:m_layers) if(feedsAudio(l) || l.audioGroup) for(float edge:{l.startMs,l.endMs}) {
            if(edge>ms) count=std::min(count,std::max<size_t>(1,size_t(std::ceil((edge-ms)*rate/1000.))));
        }
        for(size_t t=0;t<weights.size();++t) {
            gains[t]=weights[t]*audioTrackGainAt(int(t),float(ms));
            pans[t]=audioTrackPanAt(int(t),float(ms));
        }
        pcm.clear();host.renderAudioMix(ms,count,gains,pans,pcm);
        const size_t available=std::min(count,pcm.size()/size_t(channels));
        for(size_t n=0;n<available;++n) {
            double sum=0;for(int c=0;c<channels;++c) sum+=pcm[n*channels+c];
            mono[begin+n]=float(sum/(32768.*channels));
        }
        begin+=count;
    }
    return mono;
}

std::vector<float> VisualizerEditor::spectrumSourceBands(VisualizerHost& host,const Layer& layer,double atMs,size_t count) const {
    count=std::clamp<size_t>(count,8,128);
    if(!std::isfinite(atMs))return std::vector<float>(count,0);
    const int rate=host.audioSampleRate ? host.audioSampleRate() : 48000;
    if(rate<8000 || rate>192000) return std::vector<float>(count,0);
    const bool cache=m_parameterAudioHost==&host && std::isfinite(layer.spectrumSourceGains[0]) && std::isfinite(layer.spectrumSourceGains[1]);
    const auto key=std::make_tuple(atMs,count,layer.spectrumSourceMode,layer.spectrumSourceMode?layer.spectrumSourceIds[0]:-1,
        layer.spectrumSourceMode==2?layer.spectrumSourceIds[1]:-1,layer.spectrumSourceMode?layer.spectrumSourceGains[0]:1.f,layer.spectrumSourceMode==2?layer.spectrumSourceGains[1]:1.f);
    if(cache) {
        m_parameterBandCache.validate(&host,m_effectHistoryRevision,host.audioAnalysisRevision?host.audioAnalysisRevision():0);
        const auto found=m_parameterBandCache.values.find(key);
        if(found!=m_parameterBandCache.values.end())return found->second;
    }
    if(!host.renderAudioMix) {
        auto result=layer.spectrumSourceMode==0 && host.spectrumBands?host.spectrumBands(atMs,count):std::vector<float>(count,0);
        if(cache)m_parameterBandCache.remember(key,result);return result;
    }
    const auto pcm=spectrumSourcePcm(host,layer,atMs,1024.*1000/rate);
    auto result=viz::analyzeSpectrum(pcm,rate,count);
    if(cache)m_parameterBandCache.remember(key,result);
    return result;
}

std::vector<float> VisualizerEditor::spectrumSourceWave(VisualizerHost& host,const Layer& layer,double atMs,double span,size_t columns) const {
    columns=std::clamp<size_t>(columns,1,4096);
    if(!host.renderAudioMix) return layer.spectrumSourceMode==0 && host.waveformWindow ? host.waveformWindow(atMs,span,columns) : std::vector<float>(columns,0);
    const auto pcm=spectrumSourcePcm(host,layer,atMs,span);
    std::vector<float> result(columns,0);if(pcm.empty()) return result;
    for(size_t col=0;col<columns;++col) {
        const size_t first=std::min(pcm.size()-1,col*pcm.size()/columns);
        const size_t end=std::min(pcm.size(),std::max(first+1,(col+1)*pcm.size()/columns));
        for(size_t n=first;n<end;++n) if(std::abs(pcm[n])>std::abs(result[col])) result[col]=pcm[n];
    }
    return result;
}

void VisualizerEditor::drawSpectrumSources(Layer& layer,VisualizerHost& host) {
    ImGui::SeparatorText(uiText("Audio source"));
    const std::string names[]={uiText("Master mix"),uiText("One audio file"),uiText("Two audio files")};
    const char* options[]={names[0].c_str(),names[1].c_str(),names[2].c_str()};
    bool changed=ImGui::Combo(uiText("Listen to"),&layer.spectrumSourceMode,options,3);
    for(int slot=0;slot<layer.spectrumSourceMode;++slot) {
        ImGui::PushID(slot);
        const int selected=layerIndexById(layer.spectrumSourceIds[slot]);
        const std::string label=selected>=0 && feedsAudio(m_layers[selected]) ? m_layers[selected].name : uiText("Select an audio source...");
        if(ImGui::BeginCombo(uiText(slot==0 ? "Audio file 1" : "Audio file 2"),label.c_str())) {
            for(const auto& source:m_layers) if(feedsAudio(source)) {
                ImGui::PushID(source.id);
                const bool active=source.id==layer.spectrumSourceIds[slot];
                if(ImGui::Selectable(source.name.c_str(),active)) {layer.spectrumSourceIds[slot]=source.id;changed=true;}
                if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",source.source.empty() ? source.name.c_str() : source.source.c_str());
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        if(selected<0 || !feedsAudio(m_layers[selected])) ImGui::TextWrapped("%s",uiText("Missing or unselected source: this input is silent, not Master."));
        changed|=ImGui::SliderFloat(uiText("Analysis weight"),&layer.spectrumSourceGains[slot],0,2,"%.2fx");
        ImGui::PopID();
    }
    ImGui::TextWrapped("%s",uiText("Sources are imported audio/video layers. Analysis follows each file's timeline edits, volume and mute. Weights affect this visualizer only, not the exported sound."));
    if(layer.spectrumSourceMode && !host.renderAudioMix) ImGui::TextWrapped("%s",uiText("This host cannot analyze separate audio sources."));
    if(changed) {
        layer.spectrumSmoothed.clear();layer.spectrumPeakLevel.clear();layer.spectrumLastMs=-1;
        spectrumTouched(layer);
    }
}
} // namespace fml
