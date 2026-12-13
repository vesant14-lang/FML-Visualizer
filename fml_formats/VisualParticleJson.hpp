#pragma once
#include "../fml_core/VisualParticles.hpp"
#include "../../third_party/json.hpp"
namespace fml::viz {
inline nlohmann::json particleDesignJson(const ParticleDesign& design) {
    const auto d=sanitizeParticleDesign(design);
    return {{"version",1},{"enabled",d.enabled},{"shape",d.shape},{"emitterShape",d.emitterShape},
        {"speedVariation",d.speedVariation},{"lifeVariation",d.lifeVariation},{"sizeVariation",d.sizeVariation},
        {"endSize",d.endSize},{"stretch",d.stretch},{"spin",d.spin},{"wind",d.wind},{"delay",d.delay},
        {"duration",d.duration},{"turbulence",d.turbulence},{"turbulenceHz",d.turbulenceHz},{"leaveTrail",d.leaveTrail},{"colorOverLife",d.colorOverLife},{"endColor",d.endColor}};
}
inline ParticleDesign readParticleDesign(const nlohmann::json& owner) {
    ParticleDesign d;
    if(!owner.is_object() || !owner.contains("particleDesign") || !owner["particleDesign"].is_object()) return d;
    const auto& j=owner["particleDesign"];
    // Check types before conversion. In particular, null is not a missing key
    // to json::value(), and huge JSON numbers must be clamped BEFORE narrowing.
    const auto number=[](const nlohmann::json& value,double fallback,double low,double high) {
        if(!value.is_number()) return fallback;
        const double n=value.get<double>();
        return std::isfinite(n) ? std::clamp(n,low,high) : fallback;
    };
    const auto version=j.find("version");
    if(version==j.end() || !version->is_number() || version->get<double>()!=1.0) return d;
    const auto scalar=[&](const char* key,float fallback,double low,double high) {
        const auto it=j.find(key);
        return it==j.end() ? fallback : float(number(*it,fallback,low,high));
    };
    const auto integer=[&](const char* key,int fallback,int low,int high) {
        const auto it=j.find(key);
        return it==j.end() ? fallback : int(number(*it,fallback,low,high));
    };
    const auto boolean=[&](const char* key,bool fallback) {
        const auto it=j.find(key);
        return it!=j.end() && it->is_boolean() ? it->get<bool>() : fallback;
    };
    d.enabled=boolean("enabled",d.enabled);
    d.shape=integer("shape",d.shape,0,2);d.emitterShape=integer("emitterShape",d.emitterShape,0,3);
    d.speedVariation=scalar("speedVariation",d.speedVariation,0,1);
    d.lifeVariation=scalar("lifeVariation",d.lifeVariation,0,1);
    d.sizeVariation=scalar("sizeVariation",d.sizeVariation,0,1);
    d.endSize=scalar("endSize",d.endSize,0,4);d.stretch=scalar("stretch",d.stretch,1,12);
    d.spin=scalar("spin",d.spin,-720,720);d.wind=scalar("wind",d.wind,-2000,2000);
    d.delay=scalar("delay",d.delay,0,60);d.duration=scalar("duration",d.duration,0,60);
    d.turbulence=scalar("turbulence",0,0,400);d.turbulenceHz=scalar("turbulenceHz",1,.05,12);
    d.leaveTrail=boolean("leaveTrail",d.leaveTrail);d.colorOverLife=boolean("colorOverLife",d.colorOverLife);
    if(j.contains("endColor") && j["endColor"].is_array())
        for(size_t i=0;i<4 && i<j["endColor"].size();++i)
            d.endColor[i]=float(number(j["endColor"][i],d.endColor[i],0,1));
    return sanitizeParticleDesign(d);
}
}
