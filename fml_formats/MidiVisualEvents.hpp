#pragma once

#include "../fml_core/Diagnostics.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace fml {

// Event exchange only: no synthesizer, executable MIDI messages, FLP plugins,
// or changes to song charts. Independent of the visualizer's UI and pattern IDs.
struct MidiVisualNote {
    double startMs=0,durationMs=0;
    float velocity=1;
    int pitch=0,channel=0,program=0;
};
struct MidiVisualTrack {
    std::string name,instrument;
    std::vector<MidiVisualNote> notes;
};
struct MidiVisualData {
    std::vector<MidiVisualTrack> tracks;
    std::vector<std::string> warnings;
    double durationMs=0;
    bool hasTempo=false;
    int ppqn=0;
};
namespace midi_visual_detail {
struct Reader {
    const std::vector<unsigned char>& data;
    std::size_t at=0,end=0;
    bool ok=true;
    bool has(std::size_t n) const { return at<=end && n<=end-at; }
    unsigned char byte() { if (!has(1)) { ok=false; return 0; } return data[at++]; }
    std::uint32_t be(int n) { std::uint32_t x=0; while(n--) x=(x<<8)|byte(); return x; }
    std::uint32_t vlq() {
        std::uint32_t x=0;
        for (int i=0;i<4;++i) { auto b=byte(); x=(x<<7)|(b&127); if (!(b&128)) return x; }
        ok=false; return 0;
    }
    bool skip(std::size_t n) { if (!has(n)) { ok=false; return false; } at+=n; return true; }
};
struct RawNote { std::uint64_t start=0,end=0; int track=0,pitch=0,channel=0,program=0; unsigned char velocity=0; };
struct Tempo { std::uint64_t tick=0; std::uint32_t micros=500000; double ms=0; };
inline std::string text(const std::vector<unsigned char>& data,std::size_t start,std::size_t size) {
    std::string out;
    for (std::size_t i=0;i<std::min<std::size_t>(size,256);++i) {
        const auto c=data[start+i]; if (c>=32 && c!=127) out+=static_cast<char>(c);
    }
    return out;
}
}

inline Result<MidiVisualData> parseMidiVisualEvents(const std::vector<unsigned char>& bytes,double defaultBpm=120) {
    using namespace midi_visual_detail;
    auto fail=[](const std::string& why) { return Result<MidiVisualData>::fail(why); };
    if (bytes.size()>32u*1024u*1024u) return fail("MIDI demasiado grande (limite 32 MiB).");
    if (bytes.size()<14 || std::string(bytes.begin(),bytes.begin()+4)!="MThd")
        return fail("No es un MIDI estandar. Exporta el Piano roll como .mid; no se leen proyectos .flp.");
    if (!std::isfinite(defaultBpm) || defaultBpm<10 || defaultBpm>1000) return fail("Tempo inicial no valido.");
    Reader file{bytes,4,bytes.size()};
    const auto headerSize=file.be(4);
    if (headerSize<6 || !file.has(headerSize)) return fail("Cabecera MIDI truncada.");
    const auto format=file.be(2),trackCount=file.be(2),division=file.be(2);
    if (format>1) return fail("MIDI formato 2 contiene secuencias independientes. Exporta formato 0 o 1.");
    if (trackCount<1 || trackCount>1024 || (format==0 && trackCount!=1)) return fail("Numero de pistas MIDI no valido.");
    if (division&0x8000) return fail("Division SMPTE no soportada: exporta con ticks por negra (PPQN).");
    if (division==0) return fail("El MIDI declara cero ticks por negra.");
    file.skip(headerSize-6);
    MidiVisualData out; out.ppqn=static_cast<int>(division);
    out.tracks.resize(trackCount);
    std::vector<RawNote> notes;
    std::vector<Tempo> tempos{{0,static_cast<std::uint32_t>(60000000/defaultBpm),0}};
    std::uint64_t lastTick=0;
    std::size_t eventCount=0,unfinished=0,unmatched=0,controllers=0;
    for (std::uint32_t track=0;track<trackCount;) {
        if (!file.has(8)) return fail("Falta una pista MIDI declarada.");
        const auto chunk=file.be(4),length=file.be(4);
        if (!file.has(length)) return fail("Pista MIDI truncada.");
        const auto end=file.at+length;
        if (chunk!=0x4d54726b) { file.skip(length); continue; } // legal unknown chunk
        Reader r{bytes,file.at,end}; file.at=end;
        auto& target=out.tracks[track]; target.name="Track "+std::to_string(track+1);
        std::array<int,16> programs{};
        std::map<int,std::deque<std::size_t>> active;
        std::uint64_t tick=0; unsigned char running=0; bool ended=false;
        while (r.at<r.end && !ended) {
            if (++eventCount>500000) return fail("MIDI excede 500000 eventos.");
            tick+=r.vlq();
            // Bound all subsequent arithmetic, even for malicious delta streams.
            if (tick>10000000000ULL || !r.ok || !r.has(1)) return fail("Delta MIDI invalido o incompleto.");
            unsigned char status=bytes[r.at];
            if (status&128) { r.byte(); running=status<0xf0 ? status : 0; }
            else { if (!running) return fail("Running status MIDI sin mensaje de canal previo."); status=running; }
            if (status==0xff) {
                const auto type=r.byte(); const auto size=r.vlq();
                if (!r.ok || !r.has(size)) return fail("Metaevento MIDI truncado.");
                if (type==0x51) {
                    if (size!=3) return fail("Tempo MIDI con longitud invalida.");
                    const auto value=(std::uint32_t(bytes[r.at])<<16)|(std::uint32_t(bytes[r.at+1])<<8)|bytes[r.at+2];
                    if (!value) return fail("Tempo MIDI igual a cero.");
                    tempos.push_back({tick,value,0}); out.hasTempo=true;
                } else if (type==3) target.name=text(bytes,r.at,size);
                else if (type==4) target.instrument=text(bytes,r.at,size);
                else if (type==0x2f) { if (size!=0) return fail("Final de pista MIDI invalido."); ended=true; }
                r.skip(size);
            } else if (status==0xf0 || status==0xf7) {
                const auto size=r.vlq();
                if (!r.ok || !r.skip(size)) return fail("SysEx MIDI truncado.");
            } else if (status>=0x80 && status<0xf0) {
                const int kind=status&0xf0,channel=status&15;
                const auto a=r.byte(); const auto b=(kind==0xc0 || kind==0xd0) ? 0 : r.byte();
                if (!r.ok || a>127 || b>127) return fail("Datos de canal MIDI invalidos.");
                const int key=channel*128+a;
                if (kind==0x90 && b>0) {
                    if (notes.size()>=100000) return fail("MIDI excede 100000 notas.");
                    active[key].push_back(notes.size());
                    notes.push_back({tick,tick,static_cast<int>(track),a,channel,programs[channel],static_cast<unsigned char>(b)});
                } else if (kind==0x80 || (kind==0x90 && b==0)) {
                    auto found=active.find(key);
                    if (found==active.end() || found->second.empty()) ++unmatched;
                    else { notes[found->second.front()].end=tick; found->second.pop_front(); }
                } else if (kind==0xc0) programs[channel]=a;
                else if (kind==0xb0) ++controllers;
            } else return fail("Estado MIDI no valido para un archivo SMF.");
        }
        if (!r.ok) return fail("Pista MIDI incompleta.");
        for (const auto& pair:active) for (const auto index:pair.second) { notes[index].end=tick; ++unfinished; }
        if (!ended) out.warnings.push_back("Track "+std::to_string(track+1)+": sin marcador de final; se uso el fin del bloque.");
        lastTick=std::max(lastTick,tick); ++track;
    }
    std::stable_sort(tempos.begin(),tempos.end(),[](const auto& a,const auto& b){return a.tick<b.tick;});
    std::vector<Tempo> map;
    for (const auto& t:tempos) {
        if (!map.empty() && map.back().tick==t.tick) { map.back().micros=t.micros; continue; }
        Tempo point=t;
        if (!map.empty()) { const auto& last=map.back(); point.ms=last.ms+(t.tick-last.tick)*double(last.micros)/(division*1000.); }
        map.push_back(point);
    }
    const auto milliseconds=[&](std::uint64_t tick) {
        auto it=std::upper_bound(map.begin(),map.end(),tick,[](auto t,const Tempo& p){return t<p.tick;});
        if (it!=map.begin()) --it;
        return it->ms+(tick-it->tick)*double(it->micros)/(division*1000.);
    };
    out.durationMs=milliseconds(lastTick);
    if (out.durationMs>86400000.) return fail("MIDI supera 24 horas; divide la secuencia antes de importar.");
    for (const auto& n:notes) {
        MidiVisualNote v; v.startMs=milliseconds(n.start); v.durationMs=milliseconds(n.end)-v.startMs;
        v.channel=n.channel; v.program=n.program; v.pitch=n.pitch; v.velocity=n.velocity/127.f;
        out.tracks[n.track].notes.push_back(v);
    }
    if (unfinished) out.warnings.push_back(std::to_string(unfinished)+" notas sin cierre: duracion limitada al fin de su pista.");
    if (unmatched) out.warnings.push_back(std::to_string(unmatched)+" cierres de nota sin inicio omitidos.");
    if (controllers) out.warnings.push_back("Controladores (pedal, etc.) no se convierten: se importan ataques, duraciones de nota y velocity.");
    if (!out.hasTempo) out.warnings.push_back("Sin tempo declarado: se usa el BPM inicial elegido (120 por defecto).");
    return Result<MidiVisualData>::ok(std::move(out));
}
} // namespace fml
