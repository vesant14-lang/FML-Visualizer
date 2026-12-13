#pragma once
#include "../fml_formats/VisualParticleJson.hpp"
namespace fml {
int VisualizerEditor::particleEditingSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* name){log+=(ok ? "PASS: " : "FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    resetProject(10000,false);
    auto e=makeEffect(EffectType::BeatParticles,0,10000);
    e.audioBand=EffectAudioBand::Off;e.beatSync=false;e.particleLife=1;
    e.params[0]=8;e.params[1]=0;e.params[2]=1;e.params[3]=0;e.params[4]=0;e.params[5]=1;
    e.particleRadius=0;e.particleDamping=0;e.particleDesign.enabled=true;
    const int pattern=m_patterns.addPattern("Particle hits",2000),track=m_patterns.addTrack();
    m_patterns.addEvent(pattern,50,1);m_patterns.addEvent(pattern,350,.5f);
    m_patterns.place(pattern,track,0);e.patternId=pattern;
    auto points=evaluateParticles(e,500);
    check(points.size()==16,"particle trigger bursts overlap instead of deleting the preceding tail");
    check(points.size()==16 && points[0].alpha<points[8].alpha,"trigger velocity modulates its own burst");
    const auto beforeChord=m_patterns;
    m_patterns.addEvent(pattern,350,.75f,0,1);
    check(evaluateParticles(e,500).size()==24,"simultaneous particle triggers retain each burst");
    m_patterns=beforeChord;
    const auto beforeDense=m_patterns;
    for(int i=0;i<80;++i) m_patterns.addEvent(pattern,400+i,1);
    check(evaluateParticles(e,500).size()==656,"dense particle triggers are not truncated at 64 bursts");
    m_patterns=beforeDense;
    e.particleDesign.enabled=false;
    check(evaluateParticles(e,500).size()==8,"v2 documents preserve latest-hit-only particle appearance");
    e.particleDesign.enabled=true;e.startMs=400;
    check(evaluateParticles(e,500).empty(),"pattern hits before effect start cannot emit particles");
    e.startMs=0;e.particleDesign.delay=.1f;e.particleDesign.duration=.2f;
    check(evaluateParticles(e,500).empty(),"trigger emission delay and duration reject out-of-window hits");
    e.particleDesign.delay=0;e.particleDesign.duration=0;e.patternId=-1;
    e.particleContinuous=true;e.params[0]=4;
    e.keys={{paramProperty(10),0,0,0},{paramProperty(10),1000,100,0}};
    e.particleDesign.leaveTrail=false;
    points=evaluateParticles(e,750);
    check(points.size()==4 && std::abs(points.back().x-75)<.001f,"following emitter moves older particles with current animated offset");
    e.particleDesign.leaveTrail=true;points=evaluateParticles(e,750);
    check(points.size()==4 && std::abs(points.back().x)<.001f && std::abs(points.front().x-75)<.001f,
        "trail samples each particle birth offset without playback history");
    const auto replay=evaluateParticles(e,750);(void)evaluateParticles(e,2500);
    check(evaluateParticles(e,750).back().x==replay.back().x,"particle trail seek is reproducible");
    e.particleDesign.shape=2;e.particleDesign.emitterShape=1;e.particleDesign.stretch=3;
    e.particleDesign.colorOverLife=true;e.particleDesign.endColor={{.2f,.4f,1,.25f}};
    e.particleDesign.wind=100;e.particleDesign.spin=90;
    m_masterEffects={e};const auto document=serializeDocumentText();
    VisualizerEditor loaded;
    check(loaded.applyDocumentText(document) && loaded.serializeDocumentText()==document,
        "particle design and existing keys survive full document roundtrip");
    const auto originalDesign=viz::particleDesignJson(e.particleDesign);
    check(viz::particleDesignJson(loaded.m_masterEffects.front().particleDesign)==originalDesign,
        "particle appearance, motion, end colour and trail persist");
    auto old=nlohmann::json::parse(document);old["masterEffects"][0].erase("particleDesign");
    check(loaded.applyDocumentText(old.dump()) && !loaded.m_masterEffects.front().particleDesign.enabled,
        "missing particle design never silently upgrades an old project");
    auto unknown=nlohmann::json::parse(document);unknown["masterEffects"][0]["particleDesign"]["version"]=99;
    check(!viz::readParticleDesign(unknown["masterEffects"][0]).enabled,"unknown particle design version stays disabled");
    resetHistory();m_masterEffects.front().particleDesign.wind=300;markDirty();pushUndoSnapshot("Particle wind");
    undo();check(m_masterEffects.front().particleDesign.wind==100,"undo restores particle design without dropping keys");
    uint64_t revision=m_effectHistoryRevision;double requested=-1;VisualizerHost host;
    host.seek=[&](double at){requested=at;};m_playheadMs=500;seekTimeline(host,600);
    check(requested==600 && m_effectHistoryRevision==revision+1,"short explicit seek invalidates feedback history");
    revision=m_effectHistoryRevision;seekTimeline(host,500);
    check(m_effectHistoryRevision==revision,"seeking to unchanged frame retains paused feedback");
    if(report) *report=log;return failures;
}
}
