#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualClassicFx.hpp"
#include "../fml_core/VisualImpulse.hpp"
#include <cmath>
#include <algorithm>
namespace fml {
double VisualizerEditor::sourceMsAtBeat(double target) const {
    if(m_tempoManual) return m_tempoManualOffsetMs+target*60000./std::max(1.f,m_tempoManualBpm);
    double beat=0,start=0;float bpm=100;
    for(const auto& change:m_tempo) {
        if(change.timeMs<=.0001) {if(change.bpm>0) bpm=change.bpm;continue;}
        const double next=beat+(change.timeMs-start)*std::max(1.f,bpm)/60000.;
        if(target<=next) break;
        beat=next;start=change.timeMs;if(change.bpm>0) bpm=change.bpm;
    }
    return start+(target-beat)*60000./std::max(1.f,bpm);
}
float VisualizerEditor::effectImpulse(VisualizerHost& host, const Effect& effect,
                                      float atMs) {
    if(effect.refined && (atMs<effect.startMs || atMs>=effect.endMs)) return 0;
    double sinceMs = 0.0;
    float eventVelocity = 1.0f;
    // Si hay carril, manda el carril. Es lo unico que cambia: el ataque, la
    // caida y la puerta de audio siguen siendo exactamente los de siempre, asi
    // que un carril no inventa una forma nueva de sonar, solo dice CUANDO.
    if (effect.patternId >= 0) {
        const auto hit = m_patterns.latest(effect.patternId, atMs, effect.patternLane);
        if (!hit.valid || (effect.refined && hit.atMs<effectContentStart(effect))) return 0.0f;
        sinceMs = atMs-hit.atMs;
        eventVelocity = hit.velocity;
    } else if (const TriggerLane* lane = triggerLaneById(effect.triggerLaneId)) {
        const float last = lastTriggerAt(*lane, atMs);
        // Antes del primer disparo no ha sonado nada, asi que el efecto esta
        // EN REPOSO. Devolver la envolvente desde cero lo dejaria a mitad de
        // una caida que nunca empezo.
        if (last < 0.0f || (effect.refined && last<effectContentStart(effect))) return 0.0f;
        sinceMs = static_cast<double>(atMs) - static_cast<double>(last);
    } else if (effect.beatSync) {
        const double cycle = std::max(0.0625f, effect.beatsPerCycle);
        const double position =
            (sourceBeatAtMs(atMs) + effect.phaseBeats) / cycle;
        sinceMs = (position - std::floor(position)) * cycle *
                  sourceBeatLengthMs(atMs);
        if(effect.refined) {
            const double hit=sourceMsAtBeat(std::floor(position)*cycle-effect.phaseBeats);
            if(hit<effectContentStart(effect)-.001) return 0;
            sinceMs=std::max(0.,static_cast<double>(atMs)-hit);
        }
    } else {
        const float speed=effect.refined ? evaluateEffectProperty(effect,EffectProperty::Speed,atMs) : effect.speed;
        const double period = 1000.0 / std::max(0.05f, speed);
        sinceMs = std::fmod(std::max(0.0, static_cast<double>(atMs)-(effect.refined ? effectContentStart(effect) : 0)), period);
    }

    // Ataque lineal corto y caida EXPONENCIAL. Una caida recta se lee como una
    // rampa que baja, no como algo que ha sido golpeado; la exponencial es lo
    // que le da el «tac». El -3.2 deja la cola en un 4 % al cumplirse `decayMs`,
    // que es donde deja de verse.
    const float attack = std::max(1.0f, evaluateEffectProperty(effect,EffectProperty::Attack,atMs));
    const float decay = std::max(1.0f, evaluateEffectProperty(effect,EffectProperty::Decay,atMs));
    const bool pulse=effect.type==EffectType::Pulse;
    const float envelope=viz::visualImpulse(sinceMs,attack,decay,
        pulse ? static_cast<int>(std::round(evaluateEffectProperty(effect,paramProperty(2),atMs))) : effect.refined ? 1 : 0,
        pulse ? evaluateEffectProperty(effect,paramProperty(3),atMs) : 0,
        pulse ? evaluateEffectProperty(effect,paramProperty(4),atMs) : 0,
        pulse ? evaluateEffectProperty(effect,paramProperty(5),atMs) : 1);

    // El audio decide CUANTO, no SI. El suelo `1 - peso` es lo que evita que un
    // compas flojo se coma el golpe entero.
    float height = 1.0f;
    // Se pide el nivel PRIMERO -es lo que refresca el analisis de este
    // instante- y despues se mira si trajo algo: al reves, la bandera seria la
    // del fotograma anterior.
    if (effect.audioBand != EffectAudioBand::Off) {
        const float level = effectAudioLevel(host, effect.audioBand, atMs);
        if (!m_effectAudioHasSignal) return envelope * eventVelocity;
        const float threshold = std::clamp(evaluateEffectProperty(effect,EffectProperty::AudioThreshold,atMs), 0.0f, 0.95f);
        const float above = std::clamp(
            (level - threshold) / std::max(0.05f, 1.0f - threshold), 0.0f, 1.0f);
        const float weight = std::clamp(evaluateEffectProperty(effect,EffectProperty::AudioWeight,atMs), 0.0f, 1.0f);
        height = (1.0f - weight) +
                 weight * above * std::max(0.0f, evaluateEffectProperty(effect,EffectProperty::AudioGain,atMs));
    }
    return envelope * height * eventVelocity;
}

float VisualizerEditor::drivenEffectAmount(VisualizerHost& host,
                                            const Effect& effect,
                                            float atMs) {
    // El impulso tiene envolvente propia en tiempo y su propia forma de meter
    // el audio, asi que no pasa por el producto de siempre. Los demas efectos
    // -que son ondas continuas y no golpes- si.
    const float gain=refinedClipGain(effect,atMs);
    if (effect.type == EffectType::Pulse || effect.patternId >= 0 || effect.triggerLaneId>=0 ||
        (effect.refined && effect.beatSync && effect.waveform==EffectWaveform::BeatKick))
        return gain * evaluateEffectAmount(effect, atMs) *
               effectImpulse(host, effect, atMs);
    return gain * evaluateEffectAmount(effect, atMs) *
           effectRhythmDrive(effect, atMs) *
           effectAudioDrive(host, effect, atMs);
}

float VisualizerEditor::drivenEffectUnit(VisualizerHost& host, const Effect& effect, float atMs) {
    // El mismo producto que drivenEffectAmount, sin la cantidad. Se calcula
    // aparte y no dividiendo: una cantidad en cero -zoom quieto, solo
    // rotacion- no tiene cociente.
    const float gain=refinedClipGain(effect,atMs);
    if (effect.type == EffectType::Pulse || effect.patternId >= 0 || effect.triggerLaneId>=0 ||
        (effect.refined && effect.beatSync && effect.waveform==EffectWaveform::BeatKick))
        return gain * effectImpulse(host, effect, atMs);
    return gain * effectRhythmDrive(effect, atMs) * effectAudioDrive(host, effect, atMs);
}

float VisualizerEditor::motionRotationDeg(const Effect& effect, float atMs) const {
    if (effect.type == EffectType::CameraZoom) return evaluateEffectProperty(effect, paramProperty(2), atMs);
    if (effect.type == EffectType::Pulse) return evaluateEffectProperty(effect, paramProperty(10), atMs);
    return 0.0f;
}

float VisualizerEditor::refinedClipGain(const Effect& e,float at) const {
    if(!e.refined) return 1;
    return fx::classicClipGain(at,effectContentStart(e),effectContentEnd(e),evaluateEffectProperty(e,paramProperty(6),at),
        evaluateEffectProperty(e,paramProperty(7),at),evaluateEffectProperty(e,paramProperty(8),at));
}
void VisualizerEditor::refinedMotion(const Effect& e,float at,float phase,float amount,float unit,float& x,float& y,float& scale,float& rotation,float& opacity) const {
    const auto p=[&](int i){return evaluateEffectProperty(e,paramProperty(i),at);};
    const float time=(at-effectContentStart(e))*.001f;
    switch(e.type) {
    case EffectType::Shake: {
        const float organic=std::clamp(p(9),0.f,1.f);const int seed=static_cast<int>(p(10));
        const double tick=time*evaluateEffectProperty(e,EffectProperty::Speed,at);
        x=amount*p(0)*(std::sin(phase*1.17f)*(1-organic)+fx::organicNoise(tick,seed)*organic);
        y=amount*p(1)*(std::cos(phase*.83f)*(1-organic)+fx::organicNoise(tick*.91,seed+7919)*organic);
        rotation=fx::organicNoise(tick*.73,seed+37)*p(11)*std::min(1.f,std::abs(amount)/8);break;
    }
    case EffectType::Pulse: {
        const float limit=std::max(.01f,p(9));scale=std::max(.05f,1+std::clamp(amount,-limit,limit));
        // La rotacion late con el mismo impulso que la escala.
        rotation=p(10)*unit;break;
    }
    case EffectType::CameraZoom: {
        // La rotacion sigue al zoom: su compas, su audio y sus fundidos; y en
        // el descubrimiento automatico, la misma curva (de cero a sus grados).
        float drive=unit;
        if(p(9)>.5f) {const float t=std::clamp((at-effectContentStart(e))/std::max(1.f,effectContentEnd(e)-effectContentStart(e)),0.f,1.f);const float eased=t*(1-p(11))+fx::smoothUnit(t)*p(11);
            amount=(p(10)*(1-eased)+evaluateEffectAmount(e,at)*eased)*refinedClipGain(e,at);drive=eased*refinedClipGain(e,at);}
        scale=std::max(.05f,1+amount);rotation=p(2)*drive;break;
    }
    case EffectType::Spin: {
        rotation=p(9)>.5f ? time*evaluateEffectProperty(e,EffectProperty::Speed,at)*amount : std::sin(phase)*amount;
        const float r=rotation*.01745329252f;x=p(10)*(1-std::cos(r))+p(11)*std::sin(r);y=p(11)*(1-std::cos(r))-p(10)*std::sin(r);break;
    }
    case EffectType::Flicker: {
        const float wave=.5f+.5f*std::sin(phase);const float irregular=.5f+.5f*fx::organicNoise(time*evaluateEffectProperty(e,EffectProperty::Speed,at),effectContentSeed(e));
        const float signal=wave*(1-p(11))+irregular*p(11),duty=std::clamp(p(9),.05f,.95f),soft=std::max(.005f,p(10)*.5f);
        opacity=1-std::clamp(amount*(e.beatSync || e.patternId>=0 || e.triggerLaneId>=0 ? 1 : fx::smoothUnit((signal-(1-duty-soft))/(2*soft))),0.f,1.f);break;
    }
    default:break;
    }
    if(e.type==EffectType::Pulse || e.type==EffectType::CameraZoom) {
        // p - sR(p) keeps the requested pivot fixed under BOTH scale and roll.
        const float r=rotation*.01745329252f,c=std::cos(r),s=std::sin(r);
        x=p(0)-scale*(c*p(0)-s*p(1));
        y=p(1)-scale*(s*p(0)+c*p(1));
    }
}
}
