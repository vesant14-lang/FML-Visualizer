#pragma once
#include "VisualParameterAudio.hpp"
#include "VisualVideoTime.hpp"
#include "../../third_party/json.hpp"
namespace fml::viz {
inline double controlNumber(const nlohmann::json& j,const char* key,double fallback,double low,double high) {
    fallback=std::clamp(fallback,low,high);
    const auto i=j.find(key);if(i==j.end() || !i->is_number())return fallback;
    const double n=i->get<double>();return std::isfinite(n)?std::clamp(n,low,high):fallback;
}
inline nlohmann::json parameterAudioJson(const std::vector<ParameterAudio>& links) {
    auto a=nlohmann::json::array();for(const auto& p:links)a.push_back({{"property",p.property},{"enabled",p.enabled},
        {"inverted",p.inverted},{"sourceMode",p.sourceMode},{"sourceIds",p.sourceIds},{"sourceGains",p.sourceGains},{"lowHz",p.lowHz},{"highHz",p.highHz},{"amount",p.amount},{"threshold",p.threshold},
        {"gain",p.gain},{"attackMs",p.attackMs},{"releaseMs",p.releaseMs},{"minimum",p.minimum},{"maximum",p.maximum}});return a;
}
inline std::vector<ParameterAudio> loadParameterAudio(const nlohmann::json& a) {
    std::vector<ParameterAudio> links;if(!a.is_array())return links;
    for(const auto& j:a) {if(!j.is_object() || links.size()>=64)continue;ParameterAudio p;
        p.property=int(controlNumber(j,"property",0,0,255));p.enabled=j.value("enabled",true);p.inverted=j.value("inverted",false);
        p.sourceMode=int(controlNumber(j,"sourceMode",0,0,2));
        for(int i=0;i<2;++i){
            if(j.contains("sourceIds") && j["sourceIds"].is_array() && j["sourceIds"].size()>size_t(i) && j["sourceIds"][i].is_number_integer())p.sourceIds[i]=int(std::clamp(j["sourceIds"][i].get<double>(),-1.,2147483646.));
            if(j.contains("sourceGains") && j["sourceGains"].is_array() && j["sourceGains"].size()>size_t(i) && j["sourceGains"][i].is_number()) {float gain=j["sourceGains"][i].get<float>();p.sourceGains[i]=std::isfinite(gain)?std::clamp(gain,0.f,2.f):1;}
        }
        p.lowHz=float(controlNumber(j,"lowHz",45,45,15999));p.highHz=float(controlNumber(j,"highHz",250,p.lowHz+1,16000));
        p.amount=float(controlNumber(j,"amount",.1,-100000,100000));p.threshold=float(controlNumber(j,"threshold",.05,0,.99));
        p.gain=float(controlNumber(j,"gain",2,0,20));p.attackMs=float(controlNumber(j,"attackMs",20,0,2000));
        p.releaseMs=float(controlNumber(j,"releaseMs",180,0,2000));p.minimum=float(controlNumber(j,"minimum",0,-100000,100000));
        p.maximum=float(controlNumber(j,"maximum",1,p.minimum,100000));
        if(std::none_of(links.begin(),links.end(),[&](const auto& x){return x.property==p.property;}))links.push_back(p);
    }return links;
}
inline nlohmann::json videoTimeJson(const VideoTime& v) {
    nlohmann::json j={{"enabled",v.enabled},{"mode",v.mode},{"anchorMs",v.anchorMs},{"sourceMs",v.sourceMs},
        {"inMs",v.inMs},{"outMs",v.outMs},{"freezeMs",v.freezeMs},{"rate",v.rate},
        {"keys",nlohmann::json::array()},{"cues",nlohmann::json::array()}};
    for(const auto& k:v.keys)j["keys"].push_back({{"atMs",k.atMs},{"rate",k.rate},{"easing",k.easing}});
    for(const auto& c:v.cues)j["cues"].push_back({{"atMs",c.atMs},{"sourceMs",c.sourceMs},{"name",c.name}});return j;
}
inline VideoTime loadVideoTime(const nlohmann::json& j) {
    VideoTime v;if(!j.is_object())return v;v.enabled=j.value("enabled",false);v.mode=int(controlNumber(j,"mode",0,0,2));
    v.anchorMs=controlNumber(j,"anchorMs",0,-86400000,86400000);v.sourceMs=controlNumber(j,"sourceMs",0,0,86400000);
    v.inMs=controlNumber(j,"inMs",0,0,86400000);v.outMs=controlNumber(j,"outMs",0,0,86400000);
    v.freezeMs=controlNumber(j,"freezeMs",0,0,86400000);v.rate=float(controlNumber(j,"rate",1,-8,8));
    if(j.contains("keys") && j["keys"].is_array())for(const auto& k:j["keys"])if(k.is_object() && v.keys.size()<256)
        v.keys.push_back({controlNumber(k,"atMs",0,-86400000,86400000),float(controlNumber(k,"rate",1,-8,8)),int(controlNumber(k,"easing",0,0,4))});
    if(j.contains("cues") && j["cues"].is_array())for(const auto& c:j["cues"])if(c.is_object() && v.cues.size()<256)
        v.cues.push_back({controlNumber(c,"atMs",0,-86400000,86400000),controlNumber(c,"sourceMs",0,0,86400000),c.value("name",std::string()).substr(0,240)});
    std::stable_sort(v.keys.begin(),v.keys.end(),[](const auto&a,const auto&b){return a.atMs<b.atMs;});
    // Equal-time entries use the last value; avoid zero-length integration segments.
    for(size_t i=1;i<v.keys.size();)if(v.keys[i].atMs==v.keys[i-1].atMs)v.keys.erase(v.keys.begin()+i-1);else ++i;
    std::stable_sort(v.cues.begin(),v.cues.end(),[](const auto&a,const auto&b){return a.atMs<b.atMs;});return v;
}
}
