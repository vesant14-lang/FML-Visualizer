#pragma once
#include "../fml_core/VisualPatterns.hpp"
#include "../../third_party/json.hpp"
#include <set>
#include <stdexcept>

namespace fml::viz {
inline nlohmann::json patternsJson(const PatternProject& project) {
    nlohmann::json out = {{"version",1},{"patterns",nlohmann::json::array()},
        {"tracks",nlohmann::json::array()},{"clips",nlohmann::json::array()}};
    for (const auto& p : project.patterns) {
        nlohmann::json row = {{"id",p.id},{"name",p.name},{"group",p.group},{"source",p.source},
            {"color",p.color},{"lengthMs",p.lengthMs},{"lanes",p.lanes},{"events",nlohmann::json::array()}};
        for (const auto& e : p.events) row["events"].push_back({{"id",e.id},{"atMs",e.atMs},
            {"durationMs",e.durationMs},{"velocity",e.velocity},{"lane",e.lane}});
        out["patterns"].push_back(row);
    }
    for (const auto& t : project.tracks) out["tracks"].push_back({{"id",t.id},{"name",t.name},{"enabled",t.enabled}});
    for (const auto& c : project.clips) out["clips"].push_back({{"id",c.id},{"patternId",c.patternId},
        {"trackId",c.trackId},{"startMs",c.startMs},{"lengthMs",c.lengthMs},{"timeScale",c.timeScale},
        {"velocity",c.velocity},{"loop",c.loop}});
    return out;
}
// Construct a candidate, validate every reference, then return it. Never repair
// an absent pattern by silently substituting another source of beats.
inline PatternProject readPatternsJson(const nlohmann::json& in) {
    if (!in.is_object() || in.value("version",0) != 1) throw std::runtime_error("Version de patterns no compatible");
    PatternProject result;
    std::set<int> ids;
    const auto identity = [&](const nlohmann::json& row) {
        const int id = row.at("id").get<int>();
        if (id <= 0 || id >= 1000000000 || !ids.insert(id).second) throw std::runtime_error("ID de pattern/evento repetido o invalido");
        result.nextId = std::max(result.nextId,id+1); return id;
    };
    const auto array = [&](const char* name,size_t limit) -> const nlohmann::json& {
        const auto& a = in.at(name);
        if (!a.is_array() || a.size()>limit) throw std::runtime_error("Coleccion de patterns invalida o demasiado grande");
        return a;
    };
    const auto number = [](const nlohmann::json& row,const char* key,double low,double high,double fallback) {
        const double n = row.value(key,fallback);
        if (!std::isfinite(n) || n<low || n>high) throw std::runtime_error(std::string("Valor de pattern invalido: ")+key);
        return n;
    };
    size_t eventCount = 0;
    for (const auto& row : array("patterns",1024)) {
        Pattern p; p.id=identity(row); p.name=row.value("name",std::string("Pattern"));
        p.group=row.value("group",std::string()); p.source=row.value("source",std::string());
        p.lengthMs=number(row,"lengthMs",1,PatternProject::maxTimeMs,2000);
        if (row.contains("lanes")) p.lanes=row.at("lanes").get<std::vector<std::string>>();
        if (p.lanes.empty() || p.lanes.size()>128) throw std::runtime_error("Filas de pattern invalidas");
        if (row.contains("color")) p.color=row.at("color").get<std::array<float,4>>();
        for (float& channel : p.color) { if (!std::isfinite(channel)) throw std::runtime_error("Color de pattern invalido"); channel=std::clamp(channel,0.0f,1.0f); }
        const auto& events=row.at("events");
        if (!events.is_array() || (eventCount+=events.size())>100000) throw std::runtime_error("Demasiados eventos de patterns");
        for (const auto& raw : events) {
            PatternEvent e; e.id=identity(raw);
            e.atMs=number(raw,"atMs",0,std::nextafter(p.lengthMs,0.0),0);
            e.durationMs=number(raw,"durationMs",0,p.lengthMs-e.atMs,0);
            e.velocity=static_cast<float>(number(raw,"velocity",0,1,1));
            e.lane=raw.value("lane",0);
            if (e.lane<0 || e.lane>=static_cast<int>(p.lanes.size())) throw std::runtime_error("Evento con fila ausente");
            p.events.push_back(e);
        }
        PatternProject::sortEvents(p); result.patterns.push_back(p);
    }
    for (const auto& row : array("tracks",1024)) {
        PatternTrack t; t.id=identity(row); t.name=row.value("name",std::string("Track"));
        t.enabled=row.value("enabled",true); result.tracks.push_back(t);
    }
    for (const auto& row : array("clips",4096)) {
        PatternClip c; c.id=identity(row); c.patternId=row.at("patternId").get<int>(); c.trackId=row.at("trackId").get<int>();
        if (!result.pattern(c.patternId) || !result.track(c.trackId)) throw std::runtime_error("Clip de pattern con recurso o track ausente");
        c.startMs=number(row,"startMs",0,PatternProject::maxTimeMs-1,0);
        c.lengthMs=number(row,"lengthMs",1,PatternProject::maxTimeMs-c.startMs,2000);
        c.timeScale=number(row,"timeScale",0.01,100,1);
        c.velocity=static_cast<float>(number(row,"velocity",0,1,1)); c.loop=row.value("loop",true);
        result.clips.push_back(c);
    }
    return result;
}
} // namespace fml::viz
