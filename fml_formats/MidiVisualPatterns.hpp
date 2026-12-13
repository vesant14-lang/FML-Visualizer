#pragma once
#include "MidiVisualEvents.hpp"
#include "../fml_core/VisualPatterns.hpp"
#include <tuple>

namespace fml {
struct MidiVisualGroup {
    std::string name,source;
    std::vector<MidiVisualNote> notes;
};
inline std::vector<MidiVisualGroup> midiVisualGroups(const MidiVisualData& data) {
    std::vector<MidiVisualGroup> groups;
    std::map<std::tuple<int,int,int>,std::size_t> lookup;
    for (int track=0;track<static_cast<int>(data.tracks.size());++track) {
        const auto& t=data.tracks[track];
        for (const auto& n:t.notes) {
            const auto key=std::make_tuple(track,n.channel,n.program);
            auto found=lookup.find(key);
            if (found==lookup.end()) {
                MidiVisualGroup g;
                g.name=t.name+" / canal "+std::to_string(n.channel+1);
                if (!t.instrument.empty()) g.name+=" / "+t.instrument;
                g.source="track="+std::to_string(track+1)+";channel="+std::to_string(n.channel+1)+";program="+std::to_string(n.program+1);
                found=lookup.emplace(key,groups.size()).first; groups.push_back(std::move(g));
            }
            groups[found->second].notes.push_back(n);
        }
    }
    return groups;
}
struct MidiPatternOptions {
    double atMs=0;
    bool place=true,splitPitches=true,trimLeading=false;
    std::string source;
};
struct MidiPatternImport {
    viz::PatternProject project;
    std::vector<int> patterns;
    double endMs=0;
};
inline Result<MidiPatternImport> importMidiVisualPatterns(const viz::PatternProject& original,
        const MidiVisualData& data,const std::vector<unsigned char>& selected,const MidiPatternOptions& options) {
    const auto groups=midiVisualGroups(data);
    auto fail=[](const char* message) { return Result<MidiPatternImport>::fail(message); };
    if (!std::isfinite(options.atMs) || options.atMs<0 || options.atMs>=viz::PatternProject::maxTimeMs)
        return fail("Posicion de importacion fuera del documento.");
    MidiPatternImport result; result.project=original; result.endMs=options.atMs;
    std::size_t count=original.eventCount();
    double first=data.durationMs;
    for (std::size_t i=0;i<groups.size();++i) if (i<selected.size() && selected[i]) {
        count+=groups[i].notes.size();
        for (const auto& n:groups[i].notes) first=std::min(first,n.startMs);
    }
    if (count>100000) return fail("La importacion superaria 100000 eventos; selecciona menos pistas.");
    const double offset=options.trimLeading ? first : 0;
    for (std::size_t i=0;i<groups.size();++i) {
        if (i>=selected.size() || !selected[i] || groups[i].notes.empty()) continue;
        const auto& group=groups[i];
        double length=std::max(1.,data.durationMs-offset);
        for (const auto& n:group.notes) length=std::max(length,n.startMs-offset+std::max(.001,n.durationMs));
        if (length+options.atMs>viz::PatternProject::maxTimeMs) return fail("La secuencia supera el limite de 24 horas.");
        const int id=result.project.addPattern(group.name,length);
        auto* p=result.project.pattern(id);
        if (!p) return fail("Limite de patterns alcanzado; no se importo nada.");
        p->group="MIDI"; p->source=options.source+"#"+group.source;
        p->lanes.clear();
        std::map<int,int> lanes;
        if (options.splitPitches) {
            for (const auto& n:group.notes) lanes.emplace(n.pitch,0);
            for (auto& lane:lanes) { lane.second=static_cast<int>(p->lanes.size()); p->lanes.push_back("Nota MIDI "+std::to_string(lane.first)); }
        } else p->lanes.push_back("Eventos");
        // Bulk insertion, then one sort. Reusing addEvent per note would sort
        // the entire pattern repeatedly for long MIDI tracks.
        p->events.reserve(group.notes.size());
        for (const auto& n:group.notes) {
            viz::PatternEvent e; e.id=result.project.nextId++;
            e.atMs=n.startMs-offset; e.durationMs=n.durationMs; e.velocity=n.velocity;
            e.lane=options.splitPitches ? lanes[n.pitch] : 0;
            p->events.push_back(e);
        }
        viz::PatternProject::sortEvents(*p);
        result.patterns.push_back(id);
        if (options.place) {
            const int track=result.project.addTrack();
            if (track<0) return fail("Limite de tracks alcanzado; no se importo nada.");
            result.project.track(track)->name=group.name;
            const int clip=result.project.place(id,track,options.atMs);
            if (clip<0) return fail("Limite de instancias alcanzado; no se importo nada.");
            result.project.clip(clip)->loop=false;
            result.endMs=std::max(result.endMs,options.atMs+length);
        }
    }
    if (result.patterns.empty()) return fail("Selecciona al menos una pista con notas.");
    return Result<MidiPatternImport>::ok(std::move(result));
}
} // namespace fml
