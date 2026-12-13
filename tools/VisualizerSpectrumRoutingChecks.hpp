#pragma once
namespace fml {
int VisualizerEditor::spectrumRoutingSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* name){log+=(ok ? "PASS: " : "FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    const auto energy=[](const auto& values){double e=0;for(auto v:values)e+=double(v)*v;return e;};
    resetProject(10000,false);addAudioTrack(0,"Low.wav");const int low=m_layers[0].id;
    addAudioTrack(1,"High.wav");const int high=m_layers[1].id;addSpectrum();
    const int spectrum=m_layers[m_selected].id;
    m_audioTrackNames={"Low.wav","High.wav"};
    VisualizerHost host;host.audioSampleRate=[]{return 48000;};host.audioChannels=[]{return 2;};
    host.renderAudioMix=[](double ms,size_t n,const auto& gains,const auto&,std::vector<short>& out) {
        out.resize(n*2);
        for(size_t i=0;i<n;++i) {
            const double seconds=ms*.001+double(i)/48000;
            const double v=.35*std::sin(seconds*220*6.283185307179586)*gains[0]+.25*std::sin(seconds*2000*6.283185307179586)*gains[1];
            out[i*2]=out[i*2+1]=short(std::clamp(v,-1.,1.)*32767);
        }
        return n;
    };
    auto& layer=m_layers[layerIndexById(spectrum)];layer.spectrumTilt=0;layer.spectrumSmoothing=0;
    const auto master=spectrumSourceBands(host,layer,500,48);
    layer.spectrumSourceMode=1;layer.spectrumSourceIds={{low,high}};
    const auto bass=spectrumSourceBands(host,layer,500,48);
    layer.spectrumSourceIds[0]=high;const auto treble=spectrumSourceBands(host,layer,500,48);
    check(energy(master)>0 && bass!=treble && energy(bass)>0 && energy(treble)>0,"independent source spectra have distinct content");
    check(std::max_element(bass.begin(),bass.end())-bass.begin()<std::max_element(treble.begin(),treble.end())-treble.begin(),"low and high tone peaks are in correct frequency bands");
    layer.spectrumSourceMode=2;layer.spectrumSourceIds={{low,high}};
    check(spectrumSourceBands(host,layer,500,48)==master,"two sources mixed as PCM equal master with the same tracks");
    layer.spectrumSourceGains[1]=0;check(spectrumSourceBands(host,layer,500,48)==bass,"source weight does not affect other sources");
    layer.spectrumSourceGains[1]=1;layer.spectrumSourceIds[1]=low;
    check(spectrumSourceBands(host,layer,500,48)==bass,"duplicate selected source is not amplified twice");
    layer.spectrumSourceMode=1;layer.spectrumSourceIds[0]=999999;
    check(energy(spectrumSourceBands(host,layer,500,48))==0,"missing selected source is silent, never silently master");
    layer.spectrumSourceIds[0]=low;m_layers[layerIndexById(low)].audioMuted=true;
    check(energy(spectrumSourceBands(host,layer,500,48))==0,"source mute is honored while paused");
    m_layers[layerIndexById(low)].audioMuted=false;m_layers[layerIndexById(low)].startMs=1000;
    check(energy(spectrumSourceWave(host,layer,500,42,128))==0,"waveform honors source clip window");
    m_layers[layerIndexById(low)].startMs=0;
    const auto wave=spectrumSourceWave(host,layer,500,42,128);
    check(*std::min_element(wave.begin(),wave.end())<0 && *std::max_element(wave.begin(),wave.end())>0,"waveform retains signed PCM, not reconstructed FFT");
    const auto saved=serializeDocumentText();check(nlohmann::json::parse(saved)["version"]==5,"explicit routing requires format v5");
    check(applyDocumentText(saved) && serializeDocumentText()==saved,"routing identities and weights survive save/reload");
    m_audioTrackNames={"Low.wav","High.wav"};auto& restored=m_layers[layerIndexById(spectrum)];
    check(spectrumSourceWave(host,restored,500,42,128)==wave,"reloaded routing produces identical waveform");
    measureSpectrum(host,restored,500);const auto paused=restored.spectrumSmoothed;
    measureSpectrum(host,restored,3000);measureSpectrum(host,restored,500);
    check(restored.spectrumSmoothed==paused,"seek and paused analysis are deterministic");
    VisualizerHost old;old.spectrumBands=[](double,size_t n){return std::vector<float>(n,.25f);};
    check(energy(spectrumSourceBands(old,restored,500,48))==0,"unsupported routed host does not substitute master");
    restored.spectrumSourceMode=0;check(spectrumSourceBands(old,restored,500,48)==std::vector<float>(48,.25f),"legacy master-only host remains supported");
    // A pair of opposite-phase sources must cancel before frequency analysis.
    host.renderAudioMix=[](double,size_t n,const auto& gains,const auto&,std::vector<short>& out){out.assign(n*2,short(8000*(gains[0]-gains[1])));return n;};
    restored.spectrumSourceMode=2;restored.spectrumSourceIds={{low,high}};
    check(energy(spectrumSourceBands(host,restored,500,48))==0,"two-source phase cancellation proves PCM mixing, not max of FFT bands");
    if(report)*report=log;return failures;
}
}
