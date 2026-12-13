#pragma once
#include "../fml_app/VisualizerWidgets.hpp"
namespace fml {
int VisualizerEditor::hoverPreviewSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* name){log+=(ok ? "PASS: " : "FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    const auto near=[](float a,float b){return std::abs(a-b)<.001f;};
    viz::HoverClock clock;
    check(near(clock.sample(1,1,40),0) && near(clock.sample(1,2,40.25),250),"hover clock advances with a stationary transport");
    check(near(clock.sample(1,3,40.5),500),"hover clip start is stable, not rebuilt relative to the sample");
    check(near(clock.sample(2,4,40.6),0),"changing effects resets their audition clock");
    check(near(clock.sample(2,7,41),0),"leaving and reentering restarts the audition");
    check(near(clock.sample(2,8,101.125),125),"long hover keeps bounded time precision");
    resetProject(10000,false);addText();addText();m_selected=0;m_selectedEffectId=-1;
    auto& layer=m_layers[0];const int owner=layer.id;
    const int x=int(LayerProperty::X),sx=int(LayerProperty::ScaleX);
    PropertyKey from{0,120,0},to{2000,800,0};
    layer.tracks[x].keys={from,to};m_playheadMs=500;
    const std::string document=serializeDocumentText();const bool dirty=m_dirty;
    const size_t undo=m_undoStack.size();const float stored=sampleProperty(layer,LayerProperty::X,500);
    const auto begin=[&] {
        ImGui_ImplOpenGL3_NewFrame();auto& io=ImGui::GetIO();io.DisplaySize={1000,700};io.DeltaTime=1.f/60;io.MousePos={110,110};
        ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({500,400});
        ImGui::Begin("Hover model checks");ImGui::SetCursorScreenPos({100,100});ImGui::InvisibleButton("preset",{200,32});
    };
    const auto end=[] {ImGui::End();ImGui::Render();};
    begin();requestCurveHover(owner,-1,x,from,to,2);
    check(curveHoverActive(),"curve audition targets the selected object under the preset");
    check(near(sampleProperty(layer,LayerProperty::X,500),stored),"inspector sampling remains unchanged outside monitor render");
    m_curvePreviewRendering=true;
    const float phase=viz::curveHoverPhase(ImGui::GetTime());
    const float expected=sampleCurveTrack({{0,120,2,from.curve},{1,800,0}},phase,120);
    check(near(evaluateLayer(layer,500).x,expected),"object render uses real key values and hovered easing");
    check(near(sampleProperty(m_layers[1],LayerProperty::X,500),staticProperty(m_layers[1],LayerProperty::X)),"other objects do not animate");
    from.value=3;to.value=1;requestCurveHover(owner,-1,sx,from,to,8);
    check(near(sampleProperty(layer,LayerProperty::ScaleX,500),sampleProperty(layer,LayerProperty::ScaleY,500)),"linked scale previews both axes");
    check(sampleProperty(layer,LayerProperty::ScaleX,500)<=3.1f,"descending custom curve keeps its direction");
    m_curvePreviewRendering=false;
    const auto previous=m_curveHover;
    requestCurveHover(owner,-1,int(LayerProperty::Volume),from,to,0);
    check(m_curveHover.property==previous.property,"hover never auditions audio volume");
    ImGui::GetIO().MousePos={700,600};check(!curveHoverActive(),"leaving the preset stops monitor preview immediately");
    ImGui::GetIO().MousePos={110,110};++m_effectHistoryRevision;
    check(!curveHoverActive(),"document edits invalidate an old hover");--m_effectHistoryRevision;
    m_selected=1;check(!curveHoverActive(),"selection changes invalidate an old hover");m_selected=0;
    end();begin();check(curveHoverActive(),"monitor before inspector can consume the previous frame's request");end();
    begin();check(!curveHoverActive(),"closed preset expires even if pointer stays in its old rectangle");end();
    check(document==serializeDocumentText() && dirty==m_dirty && undo==m_undoStack.size() && m_playheadMs==500,
        "hover changes neither document, dirty flag, undo history nor playhead");
    begin();
    Effect e=makeEffect(EffectType::CameraZoom,0,10000);m_masterEffects={e};m_selected=-1;m_selectedEffectId=e.id;
    from={0,0,0};to={1000,.3f,0};requestCurveHover(-1,e.id,int(EffectProperty::Amount),from,to,3);
    m_curvePreviewRendering=true;float expectedEffect=sampleCurveTrack({{0,0,3,from.curve},{1,.3f,0}},viz::curveHoverPhase(ImGui::GetTime()),0);
    check(curveHoverActive() && near(evaluateEffectAmount(m_masterEffects[0],500),expectedEffect),"MASTER effect curve uses the same temporary mechanism");
    m_curvePreviewRendering=false;check(near(evaluateEffectAmount(m_masterEffects[0],500),e.amount),"MASTER effect restores without touching its keys");end();
    VisualizerHost host;
    for(auto type:{EffectType::Pulse,EffectType::BeatParticles,EffectType::Liquid,EffectType::TubeTV}) {
        auto sample=hoverEffectSample(type);
        check(sample.startMs==0 && sample.audioBand==EffectAudioBand::Off && !sample.beatSync && sample.patternId<0,
            "animated sample is independent of song position, tempo and audio");
    }
    auto pulse=hoverEffectSample(EffectType::Pulse);
    check(std::abs(drivenEffectAmount(host,pulse,45)-drivenEffectAmount(host,pulse,450))>.001f,
        "paused Pulse audition actually changes strength");
    if(report) *report=log;return failures;
}
}
