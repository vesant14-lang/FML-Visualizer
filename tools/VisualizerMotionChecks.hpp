#pragma once
#include "../fml_core/VisualImpulse.hpp"
namespace fml {
int VisualizerEditor::motionEditingSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* name){log+=(ok ? "PASS: " : "FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    const auto near=[](double a,double b){return std::abs(a-b)<.001;};
    resetProject(10000,false);VisualizerHost host;
    for(auto type:{EffectType::Pulse,EffectType::CameraZoom}) {
        auto e=makeEffect(type,0,5000);e.params[0]=123;e.params[1]=-57;
        for(float degrees:{0.f,37.f,-450.f,720.f}) {
            if(type==EffectType::Pulse) e.params[10]=degrees;else e.params[2]=degrees;
            float x=0,y=0,scale=1,rotation=0,alpha=1;
            refinedMotion(e,1000,0,.1f,1,x,y,scale,rotation,alpha);
            const double r=rotation*.01745329252;
            check(near(x+scale*(std::cos(r)*123+std::sin(r)*57),123) &&
                near(y+scale*(std::sin(r)*123-std::cos(r)*57),-57),"zoom/rotation preserves requested pivot including multiple turns");
        }
    }
    auto zoom=makeEffect(EffectType::CameraZoom,0,5000);
    zoom.audioBand=EffectAudioBand::Off;
    zoom.keys={{paramProperty(2),0,0,0},{paramProperty(2),2000,720,0}};
    check(near(evaluateEffectProperty(zoom,paramProperty(2),1000),360),"rotation interpolates full turns rather than taking shortest angle");
    m_masterEffects={zoom};const auto document=serializeDocumentText();
    check(applyDocumentText(document) && near(evaluateEffectProperty(m_masterEffects[0],paramProperty(2),1500),540),"free numeric rotation survives save/load");
    auto pulse=makeEffect(EffectType::Pulse,250,5000);pulse.audioBand=EffectAudioBand::Off;pulse.beatSync=false;
    check(near(effectImpulse(host,pulse,250),0) && near(effectImpulse(host,pulse,295),1),"free pulse starts at its clip and reaches peak at attack");
    check(near(effectImpulse(host,pulse,655),0),"smooth pulse returns exactly to neutral");
    pulse.keys={{EffectProperty::Speed,250,1,0},{EffectProperty::Speed,5000,1,0}};
    check(near(effectImpulse(host,pulse,795),0),"free pulse respects animated speed");
    pulse.beatSync=true;pulse.startMs=0;pulse.keys.clear();pulse.attackMs=10;pulse.decayMs=1000;
    m_tempo={{0,120},{200,240}};
    check(near(sourceMsAtBeat(1),350) && near(sourceMsAtBeat(sourceBeatAtMs(300)),300),"tempo inverse handles a BPM change inside a beat");
    check(near(effectImpulse(host,pulse,300),viz::visualImpulse(300,10,1000,1,0,.65f,1.5f)),"pulse decay uses actual elapsed milliseconds across tempo changes");
    m_tempoManual=true;m_tempoManualBpm=120;m_tempoManualOffsetMs=250;
    check(near(sourceMsAtBeat(-.5),0) && near(sourceMsAtBeat(1),750),"manual BPM offset is preserved in pulse timing");
    pulse.startMs=400;
    check(near(effectImpulse(host,pulse,600),0),"pulse never inherits a hit before its clip");
    pulse.startMs=0;
    const float sample=effectImpulse(host,pulse,800);(void)effectImpulse(host,pulse,3000);
    check(near(effectImpulse(host,pulse,800),sample),"pulse seek is independent of playback history");
    if(report) *report=log;return failures;
}
}
