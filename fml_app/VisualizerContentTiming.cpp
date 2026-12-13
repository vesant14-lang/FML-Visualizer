#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_render/SharedTimelineVideoPool.hpp"
#include "../../third_party/json.hpp"
#include <algorithm>
namespace fml {
void VisualizerEditor::freezeEffectTiming(Effect& e){if(!e.contentClock.fixed)e.contentClock.seed=e.id;e.contentClock.freeze(e.startMs,e.endMs);}
int VisualizerEditor::effectContentSeed(const Effect& e){return e.contentClock.fixed?e.contentClock.seed:e.id;}
float VisualizerEditor::effectPhaseTime(const Effect& e,float at){return e.contentClock.fixed?at-e.contentClock.start+e.contentClock.phaseBase:at;}
float VisualizerEditor::effectContentStart(const Effect& e){return e.contentClock.fixed?e.contentClock.start:e.startMs;}
float VisualizerEditor::effectContentEnd(const Effect& e){return e.contentClock.fixed?e.contentClock.end:e.endMs;}
void VisualizerEditor::freezeLayerTiming(Layer& l) {
    viz::freezeMotionEnvelope(l.clipMotion,l.startMs,l.endMs);
    const float a=l.compoundFixedEnvelope?l.compoundEnvelopeStartMs:l.startMs;
    const float b=l.compoundFixedEnvelope?l.compoundEnvelopeEndMs:l.endMs;
    if(l.fadeInMs>0 || l.fadeOutMs>0)l.videoFadeClock.freeze(a,b);
    if(l.audioFadeInMs>0 || l.audioFadeOutMs>0)l.audioFadeClock.freeze(a,b);
    for(auto& e:l.effects)freezeEffectTiming(e);
}
float VisualizerEditor::visibleFadeDuration(const Layer& l,bool audio,bool out) {
    const auto& clock=audio?l.audioFadeClock:l.videoFadeClock;
    const float start=clock.fixed?clock.start:l.compoundFixedEnvelope?l.compoundEnvelopeStartMs:l.startMs;
    const float end=clock.fixed?clock.end:l.compoundFixedEnvelope?l.compoundEnvelopeEndMs:l.endMs;
    const float duration=audio?(out?l.audioFadeOutMs:l.audioFadeInMs):(out?l.fadeOutMs:l.fadeInMs);
    return std::clamp(out?l.endMs-(end-duration):(start+duration)-l.startMs,0.f,l.endMs-l.startMs);
}
int VisualizerEditor::modernizationSelfCheck(std::string* report) {
    int failures=0;std::string log;const auto check=[&](bool ok,const char* name){log+=(ok?"PASS: ":"FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    VisualizerEditor e;e.resetProject(10000,false);e.m_fitDurationToContent=false;e.addText();
    auto& layer=e.m_layers[0];layer.startMs=1000;layer.endMs=5000;
    layer.tracks[int(LayerProperty::X)].keys={{1000,0,8,{{.2f,-.4f,.8f,1.4f}}},{5000,100,0}};
    layer.tracks[int(LayerProperty::Rotation)].keys={{1000,0,2},{5000,720,0}};
    layer.fadeInMs=2000;layer.fadeOutMs=1600;layer.fadeInCurve=2;layer.fadeOutCurve=3;
    layer.audioFadeInMs=1800;layer.audioFadeOutMs=1200;layer.audioFadeInCurve=1;
    auto pulse=e.makeEffect(EffectType::Pulse,1000,5000);pulse.keys={{EffectProperty::Amount,1000,0,8,{{.2f,-.4f,.8f,1.4f}}},{EffectProperty::Amount,5000,.15f,0}};layer.effects={pulse};
    const Layer original=layer;const auto originalDocument=e.serializeDocumentText();const int head=layer.id;e.resetHistory();
    check(e.splitLayerAt(0,2500),"ordinary clip splits without rebuilding animation segments");
    const int tail=e.m_layers[1].id;bool same=true;
    for(float at=1000;at<5000;at+=37.5f) {
        const auto& l=e.m_layers[e.layerIndexById(at<2500?head:tail)];
        same=same && std::abs(e.sampleProperty(l,LayerProperty::X,at)-e.sampleProperty(original,LayerProperty::X,at))<1e-5f &&
            std::abs(e.sampleProperty(l,LayerProperty::Rotation,at)-e.sampleProperty(original,LayerProperty::Rotation,at))<1e-5f &&
            std::abs(clipFade(l,at)-clipFade(original,at))<1e-6f && std::abs(audioFade(l,at)-audioFade(original,at))<1e-6f &&
            std::abs(e.evaluateEffectAmount(l.effects[0],at)-e.evaluateEffectAmount(original.effects[0],at))<1e-6f;
    }
    check(same,"cut preserves Bezier overshoot, easing, audio/video fades and effect curves at every sampled time");
    check(effectContentSeed(e.m_layers[1].effects[0])==original.effects[0].id && effectContentStart(e.m_layers[1].effects[0])==1000,"cut preserves noise seed and effect time origin");
    e.pushUndoSnapshot("Split");const auto split=e.serializeDocumentText();e.undo();check(e.serializeDocumentText()==originalDocument,"non-destructive cut undoes to original complete document");e.redo();check(e.serializeDocumentText()==split,"non-destructive cut redoes exactly");
    auto& moved=e.m_layers[e.layerIndexById(tail)];moved.startMs-=2500;moved.endMs-=2500;e.shiftLayerContent(moved,-2500);
    check(std::abs(e.sampleProperty(moved,LayerProperty::X,500)-e.sampleProperty(original,LayerProperty::X,3000))<1e-5f && std::abs(clipFade(moved,500)-clipFade(original,3000))<1e-6f,"moving a cut tail to zero retains hidden negative-time endpoints");
    check(effectPhaseTime(moved.effects[0],500)==3000,"moving a cut tail preserves the original free-running oscillator phase");
    auto encoded=e.serializeDocumentText();VisualizerEditor reopen;
    check(nlohmann::json::parse(encoded)["version"]==13 && reopen.applyDocumentText(encoded) && reopen.serializeDocumentText()==encoded,"content clocks and hidden keys survive v13 reopening");
    check(e.setClipFade(tail,false,false,300,0) && moved.videoFadeClock.start==moved.startMs && moved.audioFadeClock.start==-1500,"editing a cut video fade leaves its audio clock independent");
    e.applyDocumentText(originalDocument);e.freezeLayerTiming(e.m_layers[0]);e.setLayerStart(e.m_layers[0],1800);e.m_layers[0].endMs=4200;
    check(std::abs(clipFade(e.m_layers[0],2000)-clipFade(original,2000))<1e-6f && std::abs(audioFade(e.m_layers[0],4000)-audioFade(original,4000))<1e-6f,"trimming changes the visible window without stretching fades");
    e.applyDocumentText(originalDocument);e.resetHistory();e.selectLayer(0);e.m_dirty=true;e.m_multiLayers={head};
    const auto clean=e.serializeDocumentText();const auto selected=e.m_selected;const auto multi=e.m_multiLayers;const auto depth=e.m_undoStack.size();
    auto malformed=nlohmann::json::parse(clean);malformed["layers"][0]["effects"][0]["attackMs"]="broken";
    check(!e.applyDocumentText(malformed.dump()) && e.serializeDocumentText()==clean && e.m_dirty && e.m_selected==selected && e.m_multiLayers==multi && e.m_undoStack.size()==depth,"late effect parse failure preserves active document, dirty flag, selection and history");
    malformed=nlohmann::json::parse(clean);malformed["layers"][0]["endMs"]=0;
    check(!e.applyDocumentText(malformed.dump()) && e.serializeDocumentText()==clean,"late semantic range failure is atomic");
    malformed=nlohmann::json::parse(clean);malformed["layers"][0]["videoFadeClock"]={{"fixed",true},{"start",4},{"end",2}};
    check(!e.applyDocumentText(malformed.dump()) && e.serializeDocumentText()==clean,"invalid content clock is rejected before committing");
    malformed=nlohmann::json::parse(clean);malformed["canvas"]["width"]=90000;
    check(!e.applyDocumentText(malformed.dump()) && e.serializeDocumentText()==clean,"oversized canvas is rejected without replacing current work");
    check(!e.applyDocumentText("{broken") && e.serializeDocumentText()==clean,"syntax failure preserves current work");
    e.resetHistory();
    for(int i=0;i<30;++i){e.m_layers[0].x+=1;e.pushUndoSnapshot("Move");}
    check(e.m_undoStack.size()==30 && e.historyBytes()<clean.size()*3,"parameter operations use compact reversible patches instead of thirty document copies");
    const auto last=e.serializeDocumentText();for(int i=0;i<30;++i)e.undo();
    check(e.serializeDocumentText()==clean,"patch history undoes a complete sequence exactly");
    for(int i=0;i<30;++i)e.redo();check(e.serializeDocumentText()==last,"patch history redoes a complete sequence exactly");
    e.m_historyBudgetBytes=1024;e.trimHistory();check(e.historyBytes()<=1024,"history budget includes undo and redo storage");
    e.resetHistory();e.m_historyBudgetBytes=32*1024*1024;e.m_layers[0].x+=1;e.pushUndoSnapshot("Move");e.undo();e.m_layers[0].x+=2;e.pushUndoSnapshot("Branch");
    check(e.m_redoStack.empty(),"editing after undo discards the obsolete redo branch");
    e.resetHistory();const auto previousX=e.m_layers[0].x;e.m_layers[0].x+=10;e.pushUndoSnapshot("Move");
    e.m_layers[0].naturalWidth+=23;const auto rasterWidth=e.m_layers[0].naturalWidth;e.undo();
    check(e.m_layers[0].x==previousX && e.m_layers[0].naturalWidth==rasterWidth,"derived raster dimensions do not invalidate an unrelated undo operation");
    SharedTimelineVideoPool pool;pool.limit=4;pool.beginTick();
    auto* first=pool.acquire("missing-pool-fixture.mp4",0);bool sharing=first!=nullptr;
    for(int i=0;i<16;++i)sharing=sharing&&pool.acquire("missing-pool-fixture.mp4",0)==first;
    check(sharing && pool.slots.size()==1,"sixteen identical video requests share one reader and publication");
    auto* second=pool.acquire("missing-pool-fixture.mp4",1000);
    check(second && second!=first,"different video times use independent mailboxes");
    pool.acquire("missing-pool-fixture.mp4",2000);pool.acquire("missing-pool-fixture.mp4",3000);
    check(!pool.acquire("missing-pool-fixture.mp4",4000) && pool.slots.size()==4,"preview reader budget bounds worker creation");
    check(pool.acquire("missing-pool-fixture.mp4",5000,true)!=nullptr && pool.slots.size()==4,"offline requests reuse readers without dropping required frames");
    VisualizerEditor audio;audio.resetProject(4000,false);audio.addAudioTrack(0,"PCM fixture");
    audio.m_layers[0].startMs=0;audio.m_layers[0].endMs=4000;audio.m_layers[0].audioFadeInMs=2000;audio.m_layers[0].audioFadeOutMs=1000;audio.m_layers[0].audioFadeInCurve=2;audio.m_layers[0].audioFadeOutCurve=1;
    audio.m_layers[0].tracks[int(LayerProperty::Volume)].keys={{0,.2f,8,{{.2f,-.1f,.8f,1.1f}}},{4000,.8f,0}};
    std::vector<int16_t> reference;reference.reserve(192000);
    const auto sample=[&](float at){return int16_t(std::lround(std::sin(double(at)*.001*220*6.28318530718)*16000*audio.audioTrackGainAt(0,at)));};
    for(int i=0;i<192000;++i)reference.push_back(sample(float(i*1000./48000.)));
    audio.splitLayerAt(0,2000);bool identical=true;
    for(int i=0;i<192000;++i)if(reference[i]!=sample(float(i*1000./48000.))){identical=false;break;}
    check(identical,"all 192000 PCM samples retain exact gain across the audio cut");
    if(report)*report=log;return failures;
}
}
