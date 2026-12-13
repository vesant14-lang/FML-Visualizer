#pragma once
#include "../fml_render/TimelineVideo.hpp"
#include <iostream>

// No decoder, clocks, sleeps, GL or host: drive the actual worker mailbox in
// a prescribed completion order, including work overtaken by a seek.
inline int timelineVideoPolicyCheck() {
    using fml::TimelineVideoFrame;
    using fml::video_detail::Requests;
    int failures = 0, checked = 0;
    const auto check = [&](bool ok, const char* label) {
        ++checked;
        if (!ok) { ++failures; std::cerr << "video policy: " << label << "\n"; }
    };
    const auto decoded = [](double from, double to, unsigned char marker = 1) {
        TimelineVideoFrame f; f.width = f.height = 1;
        f.fromMs = from; f.toMs = to; f.durationMs = 10000;
        f.bgra = {marker, 0, 0, 255}; return f;
    };
    TimelineVideoFrame frame; std::string error;
    {
        Requests mailbox;mailbox.opened(true,{});mailbox.request(0);
        mailbox.complete(mailbox.wanted,decoded(0,34,17),{});
        TimelineVideoFrame snapshot;uint64_t revision=0;
        check(mailbox.latestIfChanged(snapshot,revision,error) && snapshot.bgra[0]==17,"first cached publication copies pixels");
        // Sentinel tests the no-copy contract directly, not allocator reuse.
        snapshot.bgra[0]=99;
        check(mailbox.latestIfChanged(snapshot,revision,error) && snapshot.bgra[0]==99,"unchanged poll does not recopy pixels");
        mailbox.complete(mailbox.wanted,decoded(0,34,18),{});
        check(mailbox.latestIfChanged(snapshot,revision,error) && snapshot.bgra[0]==18,"same timestamp new publication refreshes cached pixels");
        const auto stale=mailbox.wanted;mailbox.request(0,true);
        check(!mailbox.latestIfChanged(snapshot,revision,error) && snapshot.bgra.empty(),"seek invalidates retained preview pixels");
        mailbox.complete(stale,decoded(0,34,19),{});
        check(!mailbox.latestIfChanged(snapshot,revision,error),"cached preview rejects stale generation");
        mailbox.complete(mailbox.wanted,decoded(0,34,20),{});
        check(mailbox.latestIfChanged(snapshot,revision,error) && snapshot.bgra[0]==20,"cached preview recovers in new generation");
        snapshot={};check(mailbox.latestIfChanged(snapshot,revision,error) && snapshot.bgra[0]==20,"discarded caller storage is repopulated");
        mailbox.opened(false,"test failure");
        check(!mailbox.latestIfChanged(snapshot,revision,error) && snapshot.bgra.empty() && error=="test failure","open failure clears retained pixels and exposes diagnostic");
    }
    Requests lag; lag.opened(true, {});
    // Model a 30fps decoder consistently two frames behind. No frame ever
    // covers the advancing playhead, including the first post-open result.
    for (int i = 0; i < 6; ++i) {
        const double from = i * 100.0;
        lag.request(from);
        const auto decoding = lag.wanted;
        lag.request(from + 1000.0 / 60);
        lag.request(from + 2000.0 / 30);
        check(lag.wanted.generation == 1, "continuous playback keeps its seek generation");
        lag.complete(decoding, decoded(from, from + 1000.0 / 30), {});
        check(lag.latest(frame, error) && frame.usableAt(lag.wanted.ms, true),
              "lagged current-generation playback must recover");
        check(!frame.usableAt(lag.wanted.ms, false), "paused/offline cannot accept lag");
    }
    check(frame.usableAt(frame.toMs + 249.999, true), "lag just below bound");
    check(!frame.usableAt(frame.toMs + 250, true), "lag at bound rejected");
    check(!frame.usableAt(frame.fromMs - 1, true), "future frame rejected");
    check(frame.usableAt(frame.fromMs, false), "exact inclusive start");
    check(!frame.usableAt(frame.toMs, false), "exact exclusive end");
    frame.durationMs = frame.toMs + 10;
    check(!frame.usableAt(frame.durationMs, true), "lag cannot extend past medium end");

    Requests seek; seek.opened(true, {}); seek.request(1000);
    auto preSeek = seek.wanted;
    seek.complete(preSeek, decoded(1000, 1034, 7), {});
    seek.request(1100); preSeek = seek.wanted; // now in flight
    seek.request(100); const auto postSeek = seek.wanted;
    check(!seek.latest(frame, error) && frame.bgra.empty(), "backseek invalidates published frame");
    seek.complete(preSeek, decoded(1100, 1134, 7), "old decode error");
    check(!seek.latest(frame, error) && error.empty(), "backseek rejects in-flight old frame/error");
    seek.request(167);
    seek.complete(postSeek, decoded(100, 134, 8), {});
    check(seek.latest(frame, error) && frame.bgra[0] == 8 && frame.usableAt(167, true),
          "backseek recovers from lag with latest generation");
    check(!frame.usableAt(167, false), "post-seek lag is not an exact offline frame");
    const auto forwardOld = seek.wanted;
    seek.request(2000, true); const auto forwardNew = seek.wanted;
    seek.complete(forwardOld, decoded(167, 201), {});
    check(!seek.latest(frame, error), "forward seek rejects old completion");
    seek.request(2067);
    seek.complete(forwardNew, decoded(2000, 2034, 9), {});
    check(seek.latest(frame, error) && frame.usableAt(2067, true), "forward seek lag recovers");
    const auto sameTimeOld = seek.wanted;
    seek.request(2067, true);
    seek.complete(sameTimeOld, decoded(2067, 2101), {});
    check(!seek.latest(frame, error), "same-time explicit invalidation rejects old completion");
    const auto exact = seek.wanted;
    check(!seek.request(2067), "unchanged paused request coalesces");
    seek.complete(exact, decoded(2067, 2101, 10), {});
    check(seek.latest(frame, error) && frame.usableAt(2067, false), "paused exact completion accepted");
    seek.request(2068, true);
    check(!seek.latest(frame, error), "seek invalidates even overlapping cached interval");

    Requests failure; failure.request(0);
    const auto opening = failure.wanted;
    failure.opened(false, "unsupported native codec");
    for (double ms : {16., 32., 1000., 0., 16.}) {
        failure.request(ms);
        // Opening completion can trail an arbitrary number of new requests.
        failure.complete(opening, {}, {});
        check(failure.openFailed && !failure.latest(frame, error) && error == "unsupported native codec",
              "terminal open failure persists while requests advance/seek");
    }
    Requests pending; pending.request(0);
    check(!pending.openFailed && !pending.latest(frame, error) && error.empty(),
          "opening/pending is not a fallback condition");
    pending.opened(true, {});
    pending.complete(pending.wanted, {}, "bad sample");
    check(!pending.openFailed && !pending.latest(frame, error) && error == "bad sample",
          "decode error does not switch playback clocks");
    pending.request(33);
    check(!pending.latest(frame, error) && error.empty(), "old request decode error suppressed");
    std::cout << "timeline video policy: " << checked << " checks, failures=" << failures << "\n";
    return failures;
}
