#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace fml::viz {

// Document-local time, not an audio player or an FNF chart. MIDI/analysis can
// supply these events without the evaluator knowing where they came from.
struct PatternEvent {
    int id = 0;
    double atMs = 0, durationMs = 0;
    float velocity = 1;
    int lane = 0;
};
struct Pattern {
    int id = 0;
    std::string name = "Pattern", group, source;
    std::array<float, 4> color{{0.30f, 0.74f, 0.90f, 1}};
    double lengthMs = 2000;
    std::vector<PatternEvent> events;
    std::vector<std::string> lanes{"Kick","Snare","Hi-hat","Pulse","Flash","Shake","Zoom","Custom"};
};
struct PatternTrack {
    int id = 0;
    std::string name = "Track";
    bool enabled = true;
};
struct PatternClip {
    int id = 0, patternId = -1, trackId = -1;
    double startMs = 0, lengthMs = 2000, timeScale = 1;
    float velocity = 1;
    bool loop = true;
};
struct PatternHit {
    bool valid = false;
    double atMs = 0, durationMs = 0;
    float velocity = 0;
    int eventId = -1, clipId = -1;
};
struct PatternProject {
    int nextId = 1;
    std::vector<Pattern> patterns;
    std::vector<PatternTrack> tracks;
    std::vector<PatternClip> clips;
    static constexpr double maxTimeMs = 86400000.0;

    template<class T> static T* find(std::vector<T>& values, int id) {
        auto it = std::find_if(values.begin(), values.end(), [=](const T& v){ return v.id == id; });
        return it == values.end() ? nullptr : &*it;
    }
    template<class T> static const T* find(const std::vector<T>& values, int id) {
        auto it = std::find_if(values.begin(), values.end(), [=](const T& v){ return v.id == id; });
        return it == values.end() ? nullptr : &*it;
    }
    Pattern* pattern(int id) { return find(patterns, id); }
    const Pattern* pattern(int id) const { return find(patterns, id); }
    PatternTrack* track(int id) { return find(tracks, id); }
    const PatternTrack* track(int id) const { return find(tracks, id); }
    PatternClip* clip(int id) { return find(clips, id); }
    const PatternClip* clip(int id) const { return find(clips, id); }
    static void sortEvents(Pattern& p) {
        std::sort(p.events.begin(), p.events.end(), [](const auto& a, const auto& b) {
            return a.atMs == b.atMs ? a.id < b.id : a.atMs < b.atMs;
        });
    }
    size_t eventCount() const {
        size_t total=0;
        for (const auto& p : patterns) total+=p.events.size();
        return total;
    }
    int addPattern(const std::string& name, double length) {
        if (patterns.size() >= 1024) return -1;
        Pattern p; p.id = nextId++; p.name = name;
        p.lengthMs = std::clamp(std::isfinite(length) ? length : 2000, 1.0, maxTimeMs);
        patterns.push_back(p); return p.id;
    }
    int addTrack() {
        if (tracks.size() >= 1024) return -1;
        PatternTrack t; t.id = nextId++; t.name += " " + std::to_string(tracks.size()+1);
        tracks.push_back(t); return t.id;
    }
    int addEvent(int patternId, double at, float velocity = 1, double duration = 0, int lane = 0) {
        auto* p = pattern(patternId);
        if (!p || !std::isfinite(at) || !std::isfinite(velocity) || !std::isfinite(duration) ||
            at < 0 || at >= p->lengthMs || lane < 0 || lane >= static_cast<int>(p->lanes.size()) || eventCount() >= 100000) return -1;
        PatternEvent e; e.id = nextId++; e.atMs = at;
        e.durationMs = std::clamp(duration, 0.0, p->lengthMs-at);
        e.velocity = std::clamp(velocity, 0.0f, 1.0f);
        e.lane = lane;
        p->events.push_back(e); sortEvents(*p); return e.id;
    }
    int place(int patternId, int trackId, double at) {
        const auto* p = pattern(patternId);
        if (!p || !track(trackId) || !std::isfinite(at) || clips.size() >= 4096) return -1;
        PatternClip c; c.id = nextId++; c.patternId = patternId; c.trackId = trackId;
        c.startMs = std::clamp(at, 0.0, maxTimeMs-1); c.lengthMs = std::min(p->lengthMs,maxTimeMs-c.startMs);
        clips.push_back(c); return c.id;
    }
    int duplicatePattern(int id) {
        const auto* p = pattern(id); if (!p || patterns.size() >= 1024 || eventCount()+p->events.size()>100000) return -1;
        Pattern copy = *p; copy.id = nextId++; copy.name += " copy";
        for (auto& e : copy.events) e.id = nextId++;
        patterns.push_back(copy); return copy.id;
    }
    int duplicateClip(int id) {
        const auto* c = clip(id); if (!c || clips.size() >= 4096 || c->startMs+c->lengthMs >= maxTimeMs) return -1;
        PatternClip copy = *c; copy.id = nextId++;
        copy.startMs += copy.lengthMs; copy.lengthMs = std::min(copy.lengthMs,maxTimeMs-copy.startMs);
        clips.push_back(copy); return copy.id;
    }
    int makeUnique(int clipId) {
        auto* c = clip(clipId); if (!c) return -1;
        const int id = duplicatePattern(c->patternId);
        if (id >= 0) c->patternId = id;
        return id;
    }
    void removeClip(int id) {
        clips.erase(std::remove_if(clips.begin(), clips.end(), [=](const auto& c){return c.id == id;}),clips.end());
    }
    // Pure random-access lookup. No event expansion proportional to clip length,
    // no replay state. An impulse tail may outlive its clip; no new hit may.
    PatternHit latest(int patternId, double atMs, int lane = -1) const {
        PatternHit best;
        const auto* p = pattern(patternId);
        if (!p || p->events.empty() || !std::isfinite(atMs)) return best;
        for (const auto& c : clips) {
            const auto* t = track(c.trackId);
            if (c.patternId != patternId || !t || !t->enabled || c.velocity <= 0 ||
                c.timeScale <= 0 || c.lengthMs <= 0 || atMs < c.startMs) continue;
            const double elapsed = std::min(atMs-c.startMs, std::nextafter(c.lengthMs, 0.0));
            const double source = elapsed / c.timeScale;
            double cycle = c.loop ? std::floor(source/p->lengthMs) : 0;
            double local = c.loop ? source-cycle*p->lengthMs : std::min(source,std::nextafter(p->lengthMs,0.0));
            for (int attempt=0; attempt<2 && cycle>=0; ++attempt) {
                auto end = std::upper_bound(p->events.begin(), p->events.end(), local,
                    [](double time,const PatternEvent& e){return time < e.atMs;});
                bool found = false;
                while (end != p->events.begin()) {
                    const auto& e = *--end;
                    if (e.velocity <= 0 || e.atMs >= p->lengthMs || (lane >= 0 && e.lane != lane)) continue;
                    const double hit = c.startMs+(cycle*p->lengthMs+e.atMs)*c.timeScale;
                    if (hit > atMs || hit >= c.startMs+c.lengthMs) continue;
                    if (found && hit < best.atMs) break;
                    const float velocity = e.velocity*c.velocity;
                    if (!best.valid || hit > best.atMs || (hit == best.atMs && velocity > best.velocity))
                        best = {true,hit,e.durationMs*c.timeScale,velocity,e.id,c.id};
                    found = true;
                }
                if (found || !c.loop) break;
                --cycle; local = std::nextafter(p->lengthMs,0.0);
            }
        }
        return best;
    }
};
} // namespace fml::viz
