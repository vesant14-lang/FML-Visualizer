#pragma once
#include <filesystem>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace fml {
// A frame owns its presentation interval. Repeating it at a higher export FPS
// is valid; reusing an arbitrary decoder counter from another seek is not.
struct TimelineVideoFrame {
    int width = 0, height = 0;
    double fromMs = 0, toMs = 0, durationMs = 0;
    std::vector<unsigned char> bgra;
    bool covers(double ms) const { return !bgra.empty() && ms >= fromMs && ms < toMs; }
    // Only current-generation frames may reach this predicate. Paused/offline
    // callers never enable lag; playback may hold a frame for less than 250ms.
    bool usableAt(double ms, bool allowPlaybackLag) const {
        return covers(ms) || (allowPlaybackLag && !bgra.empty() && toMs > fromMs &&
            ms >= toMs && ms - toMs < 250.0 && (durationMs <= 0 || ms < durationMs));
    }
};

namespace video_detail {
// Pure mailbox policy, shared by the worker and deterministic scheduling tests.
// The owner holds its mutex around every access. A ticket keeps the generation
// captured BEFORE decoding, even if a seek arrives while decoding is in flight.
struct Requests {
    struct Ticket { uint64_t id = 0, generation = 0; double ms = 0; } wanted;
    uint64_t completedId = 0, errorId = 0;
    uint64_t frameRevision = 0;
    TimelineVideoFrame frame;
    bool openFailed = false;
    std::string openError, decodeError;

    bool request(double ms, bool discontinuity = false) {
        discontinuity = discontinuity || !wanted.id || ms < wanted.ms;
        if (!discontinuity && wanted.id && wanted.ms == ms) return false;
        if (discontinuity) { ++wanted.generation; frame = {}; ++frameRevision; }
        ++wanted.id; wanted.ms = ms;
        return true;
    }
    void opened(bool success, std::string problem) {
        openFailed = !success;
        openError = success ? std::string{} : std::move(problem);
        if (openFailed) {frame = {}; ++frameRevision;}
    }
    void complete(Ticket ticket, TimelineVideoFrame result, std::string problem) {
        if (ticket.id > completedId) completedId = ticket.id;
        if (ticket.generation != wanted.generation || openFailed) return;
        if (result.covers(ticket.ms)) {frame = std::move(result); ++frameRevision;}
        if (ticket.id == wanted.id) {
            errorId = ticket.id; decodeError = std::move(problem);
        }
    }
    std::string error() const {
        return openFailed ? openError : errorId == wanted.id ? decodeError : std::string{};
    }
    bool latest(TimelineVideoFrame& result, std::string& problem) const {
        problem = error();
        if (openFailed || frame.bgra.empty()) { result = {}; return false; }
        result = frame; return true;
    }
    // Caller retains its own snapshot. Polling the same publication must not
    // copy megabytes of pixels again; seeks/errors still invalidate it.
    bool latestIfChanged(TimelineVideoFrame& result,uint64_t& revision,std::string& problem) const {
        problem=error();
        if(openFailed || frame.bgra.empty()){result={};revision=frameRevision;return false;}
        if(revision!=frameRevision || result.bgra.empty())result=frame;
        revision=frameRevision;return true;
    }
};
}

// Thread-confined, synchronous decoder. No playback clock, sound or window.
class TimelineVideoReader {
public:
    TimelineVideoReader();
    ~TimelineVideoReader();
    bool open(const std::filesystem::path& path, std::string& error);
    bool frameAt(double ms, TimelineVideoFrame& frame, std::string& error);
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// Preview requests coalesce on a worker; export waits for the requested frame.
// The reader, its COM apartment and its samples all belong to that worker.
class TimelineVideo {
public:
    explicit TimelineVideo(const std::filesystem::path& path);
    ~TimelineVideo();
    // Explicit discontinuities also invalidate an in-flight completion at the
    // same timestamp. Backward requests automatically start a new generation.
    void request(double ms, bool discontinuity = false);
    bool latest(TimelineVideoFrame& frame, std::string& error);
    bool latestIfChanged(TimelineVideoFrame& frame,uint64_t& revision,std::string& error);
    bool unavailable(std::string* openError = nullptr) const;
    bool frameAt(double ms, TimelineVideoFrame& frame, std::string& error);
private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
}
