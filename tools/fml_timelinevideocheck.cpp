#include "../fml_render/TimelineVideo.hpp"
#include "fml_timelinevideopolicycheck.hpp"
#include "../fml_app/Mp4Writer.hpp"
#include <iostream>
#include <cmath>
#include <algorithm>
#include <chrono>
#include <thread>
#define NOMINMAX
#include <windows.h>

int main(int argc, char** argv) {
    if (timelineVideoPolicyCheck()) return 30;
    if (argc == 2 && std::string(argv[1]) == "--policy") return 0;
    if (argc >= 3 && std::string(argv[1]) == "--media") {
        for (int index=2; index<argc; ++index) {
            fml::TimelineVideo reader(std::filesystem::u8path(argv[index]));
            fml::TimelineVideoFrame first, frame; std::string error;
            if (!reader.frameAt(0,first,error)) { std::cerr<<argv[index]<<": "<<error<<"\n";return 20; }
            const double duration=first.durationMs;
            if (duration<=0) return 21;
            int checked=0;
            for (int pass=0;pass<3;++pass) for (double fraction : {0.,.25,.5,.75,.99,0.,.6,.1}) {
                const double ms=duration*fraction;
                if (!reader.frameAt(ms,frame,error) || !frame.covers(ms)) {
                    std::cerr<<argv[index]<<" at "<<ms<<": "<<error<<"\n";return 22;
                }
                ++checked;
            }
            std::cout<<argv[index]<<": "<<checked<<" timestamp checks, duration="<<duration<<" ms OK\n";
        }
        return 0;
    }
    if (argc != 2) { std::cerr << "Pass a NEW scratch directory\n"; return 2; }
    const auto dir = std::filesystem::u8path(argv[1]);
    if (std::filesystem::exists(dir)) { std::cerr << "Will not overwrite test files\n"; return 2; }
    std::filesystem::create_directories(dir);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string error;
    fml::Mp4Settings settings; settings.width = 96; settings.height = 64; settings.fps = 30;
    fml::Mp4Writer writer;
    if (!writer.open(dir/"source.mp4", settings, error)) { std::cerr << error; return 3; }
    std::vector<unsigned char> rgba(96*64*4,255);
    for (int i=0; i<60; ++i) {
        // Solid frame value encodes its source index; upper/lower colors test orientation.
        for (int y=0;y<64;++y) for (int x=0;x<96;++x) {
            const auto at=(y*96+x)*4;
            rgba[at] = static_cast<unsigned char>(20+i*3);
            rgba[at+1]=y<32?40:180; rgba[at+2]=60;
        }
        if (!writer.writeFrameRgba(rgba.data(),error)) { std::cerr<<error;return 4; }
    }
    if (!writer.finish(error)) { std::cerr<<error;return 5; }
    fml::TimelineVideoReader reader;
    if (!reader.open(dir/"source.mp4",error)) { std::cerr<<error;return 6; }
    int failures=0, checked=0;
    auto check = [&](double ms, const fml::TimelineVideoFrame& f) {
        ++checked;
        int index=std::min(59, static_cast<int>(std::floor(ms*30/1000+0.00001)));
        const int red=f.bgra[(16*96+16)*4+2];
        const int topGreen=f.bgra[(16*96+16)*4+1], bottomGreen=f.bgra[(48*96+16)*4+1];
        if (!f.covers(ms) || std::abs(red-(20+index*3))>5 || bottomGreen-topGreen<100) {
            ++failures;std::cerr<<"wrong frame at "<<ms<<" red="<<red<<" interval="<<f.fromMs<<","<<f.toMs<<"\n";
        }
    };
    for (int repeat=0; repeat<3; ++repeat) {
        for (int i=0;i<120;++i) {
            const double ms=i*1000.0/60; fml::TimelineVideoFrame f;
            if (!reader.frameAt(ms,f,error)) { std::cerr<<ms<<": "<<error; return 7; }
            check(ms,f);
        }
    }
    for (double ms : {1000.,200.,1800.,0.,750.,500.,1500.,250.}) {
        fml::TimelineVideoFrame f;
        if (!reader.frameAt(ms,f,error)) { std::cerr<<error;return 8; } check(ms,f);
    }
    // Export a trimmed source at a DIFFERENT fps, then decode the written MP4.
    settings.fps=60;
    if (!writer.open(dir/"export.mp4",settings,error)) return 9;
    for (int i=0;i<60;++i) {
        fml::TimelineVideoFrame f;
        if (!reader.frameAt(500+i*1000.0/60,f,error)) return 10;
        rgba=f.bgra;
        for (size_t p=0;p<rgba.size();p+=4) std::swap(rgba[p],rgba[p+2]);
        if (!writer.writeFrameRgba(rgba.data(),error)) return 11;
    }
    if (!writer.finish(error)) return 12;
    fml::TimelineVideoReader output;
    if (!output.open(dir/"export.mp4",error)) return 13;
    for (double ms : {0.,250.,500.,750.}) {
        fml::TimelineVideoFrame f;
        if (!output.frameAt(ms,f,error)) return 14;
        int expected=20+static_cast<int>((ms+500)*30/1000)*3;
        if (std::abs(int(f.bgra[(16*96+16)*4+2])-expected)>6) ++failures;
    }
    // Exercise the same coalescing worker used by preview/export.
    fml::TimelineVideo async(dir/"source.mp4");
    for (double ms : {1500.,0.,500.,1900.,0.,1000.}) {
        fml::TimelineVideoFrame f;
        async.request(1234); async.request(ms);
        if (!async.frameAt(ms,f,error)) { std::cerr<<error;return 15; }
        check(ms,f);
    }
    fml::TimelineVideoFrame invalid;
    if (reader.frameAt(2100,invalid,error) || error.empty()) ++failures;
    // A seek can invalidate a cached interval even at the identical timestamp.
    async.request(1000, true);
    if (!async.frameAt(1000,invalid,error)) { std::cerr<<error;return 31; }
    check(1000,invalid);
    async.request(100, true);
    if (!async.frameAt(100,invalid,error)) { std::cerr<<error;return 32; }
    check(100,invalid);
    if (async.frameAt(2100,invalid,error) || !invalid.bgra.empty()) ++failures;

    // Filename replacement owns a fresh worker, even when both files have an
    // interval beginning at zero (the GPU upload stamp must reset as well).
    auto replacement=std::make_unique<fml::TimelineVideo>(dir/"source.mp4");
    if (!replacement->frameAt(0,invalid,error)) return 33;
    const int oldRed=invalid.bgra[(16*96+16)*4+2];
    replacement=std::make_unique<fml::TimelineVideo>(dir/"export.mp4");
    if (!replacement->frameAt(0,invalid,error)) return 34;
    if (std::abs(int(invalid.bgra[(16*96+16)*4+2])-65)>6 ||
        std::abs(int(invalid.bgra[(16*96+16)*4+2])-oldRed)<30) ++failures;

    // Real worker wiring: permanent open errors must be visible immediately
    // after submitting a newer request, without waiting for its completion.
    fml::TimelineVideo missing(dir/"does-not-exist.mp4");
    if (missing.frameAt(0,invalid,error) || error.empty()) return 35;
    const std::string openError=error;
    for (double ms : {16.,32.,1000.,0.,16.}) {
        missing.request(ms);
        std::string persistent;
        if (!missing.unavailable(&persistent) || persistent!=openError ||
            missing.latest(invalid,error) || error!=openError || !invalid.bgra.empty()) ++failures;
    }
    std::cout<<"timeline video: "<<checked<<" frame checks, trimmed 60fps MP4 checked, failures="<<failures<<"\n";
    return failures?1:0;
}
