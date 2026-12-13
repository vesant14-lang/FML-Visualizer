#include "TimelineVideo.hpp"
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace fml {
using Microsoft::WRL::ComPtr;
namespace {
std::string failure(const char* where, HRESULT hr) {
    char code[32]; std::snprintf(code, sizeof code, " (0x%08lX)", (unsigned long)hr);
    return std::string(where) + code;
}
}
struct TimelineVideoReader::Impl {
    bool com = false, mf = false, eof = false;
    ComPtr<IMFSourceReader> reader;
    TimelineVideoFrame current, next;
    double duration = 0, nominalMs = 40;
    double seekBaseMs = 0;
    int width = 0, height = 0;
    LONG stride = 0;
    ~Impl() {
        reader.Reset();
        if (mf) MFShutdown();
        if (com) CoUninitialize();
    }
    bool format(std::string& error) {
        ComPtr<IMFMediaType> type;
        HRESULT hr = reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &type);
        UINT32 w = 0, h = 0, n = 0, d = 0, pitch = 0;
        if (SUCCEEDED(hr)) hr = MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &w, &h);
        if (FAILED(hr) || !w || !h || w > 16384 || h > 16384 || uint64_t(w)*h > 67108864) {
            error = failure("Formato de video no valido", hr); return false;
        }
        width = w; height = h;
        if (SUCCEEDED(MFGetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, &n, &d)) && n && d)
            nominalMs = 1000.0*d/n;
        stride = SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &pitch))
            ? static_cast<LONG>(pitch) : width*4;
        return true;
    }
    bool read(TimelineVideoFrame& frame, std::string& error) {
        frame = {};
        for (int attempt = 0; attempt < 4096 && !eof; ++attempt) {
            DWORD flags = 0; LONGLONG time = 0;
            ComPtr<IMFSample> sample;
            HRESULT hr = reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0,
                                            nullptr, &flags, &time, &sample);
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR)) {
                error = failure("No se pudo decodificar el video", hr); return false;
            }
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                if (!format(error)) return false;
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) eof = true;
            if (!sample) continue;
            ComPtr<IMFMediaBuffer> buffer;
            hr = sample->ConvertToContiguousBuffer(&buffer);
            if (FAILED(hr)) { error = failure("Buffer de video", hr); return false; }
            BYTE* pixels = nullptr; LONG pitch = stride;
            ComPtr<IMF2DBuffer> twoD;
            const bool locked2D = SUCCEEDED(buffer.As(&twoD)) &&
                SUCCEEDED(twoD->Lock2D(&pixels, &pitch));
            DWORD bytes = 0;
            if (!locked2D) {
                hr = buffer->Lock(&pixels, nullptr, &bytes);
                if (FAILED(hr)) { error = failure("Lectura de pixeles", hr); return false; }
                if (uint64_t(std::abs(pitch))*height > bytes) {
                    buffer->Unlock(); error = "Buffer de video incompleto"; return false;
                }
                if (pitch < 0) pixels += static_cast<size_t>(-pitch)*(height-1);
            }
            frame.width = width; frame.height = height;
            frame.fromMs = time/10000.0;
            LONGLONG sampleDuration = 0;
            frame.toMs = frame.fromMs + (SUCCEEDED(sample->GetSampleDuration(&sampleDuration)) &&
                sampleDuration > 0 ? sampleDuration/10000.0 : nominalMs);
            frame.durationMs = duration;
            frame.bgra.resize(static_cast<size_t>(width)*height*4);
            for (int y = 0; y < height; ++y)
                std::memcpy(frame.bgra.data() + static_cast<size_t>(y)*width*4,
                            pixels + static_cast<ptrdiff_t>(y)*pitch, static_cast<size_t>(width)*4);
            // RGB32's fourth byte is undefined, not alpha.
            for (size_t at = 3; at < frame.bgra.size(); at += 4) frame.bgra[at] = 255;
            if (locked2D) twoD->Unlock2D(); else buffer->Unlock();
            return true;
        }
        if (!eof) error = "El video no entrega fotogramas";
        return false;
    }
};
TimelineVideoReader::TimelineVideoReader() : m_impl(std::make_unique<Impl>()) {}
TimelineVideoReader::~TimelineVideoReader() = default;
bool TimelineVideoReader::open(const std::filesystem::path& path, std::string& error) {
    m_impl = std::make_unique<Impl>();
    auto& p = *m_impl; error.clear();
    const auto init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    p.com = SUCCEEDED(init);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) { error = failure("COM", init); return false; }
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) { error = failure("Lector de video de Windows", hr); return false; }
    p.mf = true;
    ComPtr<IMFAttributes> attributes;
    hr = MFCreateAttributes(&attributes, 2);
    if (SUCCEEDED(hr)) hr = attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    if (SUCCEEDED(hr)) hr = MFCreateSourceReaderFromURL(path.wstring().c_str(), attributes.Get(), &p.reader);
    if (SUCCEEDED(hr)) hr = p.reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (SUCCEEDED(hr)) hr = p.reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    ComPtr<IMFMediaType> type;
    if (SUCCEEDED(hr)) hr = MFCreateMediaType(&type);
    if (SUCCEEDED(hr)) hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (SUCCEEDED(hr)) hr = p.reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type.Get());
    if (FAILED(hr)) { error = failure("Windows no pudo abrir/decodificar este video", hr); return false; }
    PROPVARIANT value; PropVariantInit(&value);
    if (SUCCEEDED(p.reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &value)) &&
        value.vt == VT_UI8) p.duration = value.uhVal.QuadPart/10000.0;
    PropVariantClear(&value);
    return p.format(error);
}
bool TimelineVideoReader::frameAt(double ms, TimelineVideoFrame& frame, std::string& error) {
    auto& p = *m_impl; error.clear();
    if (!p.reader || !std::isfinite(ms)) { error = "Video no abierto o tiempo no valido"; return false; }
    ms = std::max(0.0, ms);
    if (p.duration > 0 && ms >= p.duration) { error = "El clip pide un instante fuera del video"; return false; }
    if (p.current.covers(ms)) { frame = p.current; return true; }
    if (p.current.bgra.empty() || ms < p.current.fromMs || ms > p.current.toMs + 1500) {
        PROPVARIANT target; PropVariantInit(&target); target.vt = VT_I8;
        // Decode a short preroll as seeking some MP4 demuxers directly to a
        // timestamp discards the frame whose interval contains that timestamp.
        p.seekBaseMs = std::max(0.0, ms-1000.0);
        target.hVal.QuadPart = static_cast<LONGLONG>(p.seekBaseMs*10000);
        const auto hr = p.reader->SetCurrentPosition(GUID_NULL, target);
        if (FAILED(hr)) { error = failure("No se pudo buscar en el video", hr); return false; }
        p.eof = false; p.current = {}; p.next = {};
    }
    // Read one frame ahead: real timestamps handle VFR and differing export FPS.
    for (int count = 0; count < 20000; ++count) {
        if (p.current.bgra.empty()) {
            if (!p.read(p.current, error)) break;
        }
        if (p.next.bgra.empty() && !p.eof) {
            if (!p.read(p.next, error) && !error.empty()) return false;
        }
        if (!p.next.bgra.empty()) p.current.toMs = p.next.fromMs;
        else if (p.eof && p.duration > p.current.fromMs) p.current.toMs = p.duration;
        // Some containers begin after t=0; that first frame covers the initial gap.
        if (ms < p.current.fromMs && p.seekBaseMs == 0) p.current.fromMs = 0;
        if (p.current.covers(ms)) { frame = p.current; return true; }
        if (p.next.bgra.empty() || ms < p.current.fromMs) break;
        p.current = std::move(p.next); p.next = {};
    }
    if (error.empty()) error = "No se encontro el fotograma de " + std::to_string(ms) +
        " ms (disponible " + std::to_string(p.current.fromMs) + ".." +
        std::to_string(p.current.toMs) + " ms)";
    return false;
}

struct TimelineVideo::Impl {
    std::mutex mutex;
    std::condition_variable changed;
    bool stop = false, pending = false;
    video_detail::Requests requests;
    std::thread worker;
    explicit Impl(const std::filesystem::path& path) {
        worker = std::thread([this, path] {
            TimelineVideoReader reader;
            std::string openError;
            const bool opened = reader.open(path, openError);
            std::unique_lock<std::mutex> lock(mutex);
            requests.opened(opened, openError);
            changed.notify_all();
            while (!stop) {
                changed.wait(lock, [&] { return stop || pending; });
                if (stop) break;
                const auto ticket = requests.wanted; pending = false;
                lock.unlock();
                TimelineVideoFrame result; std::string problem = openError;
                if (opened) reader.frameAt(ticket.ms, result, problem);
                lock.lock();
                requests.complete(ticket, std::move(result), std::move(problem));
                changed.notify_all();
            }
        });
    }
    ~Impl() {
        { std::lock_guard<std::mutex> lock(mutex); stop = true; changed.notify_all(); }
        if (worker.joinable()) worker.join();
    }
    void requestLocked(double ms, bool discontinuity = false) {
        if (!requests.request(ms, discontinuity)) return;
        pending = !requests.openFailed; changed.notify_all();
    }
};
TimelineVideo::TimelineVideo(const std::filesystem::path& path) : m_impl(std::make_unique<Impl>(path)) {}
TimelineVideo::~TimelineVideo() = default;
void TimelineVideo::request(double ms, bool discontinuity) {
    std::lock_guard<std::mutex> lock(m_impl->mutex); m_impl->requestLocked(ms, discontinuity);
}
bool TimelineVideo::latest(TimelineVideoFrame& frame, std::string& error) {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->requests.latest(frame, error);
}
bool TimelineVideo::latestIfChanged(TimelineVideoFrame& frame,uint64_t& revision,std::string& error) {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->requests.latestIfChanged(frame,revision,error);
}
bool TimelineVideo::unavailable(std::string* openError) const {
    std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (openError && m_impl->requests.openFailed) *openError = m_impl->requests.openError;
    return m_impl->requests.openFailed;
}
bool TimelineVideo::frameAt(double ms, TimelineVideoFrame& frame, std::string& error) {
    auto& p = *m_impl;
    std::unique_lock<std::mutex> lock(p.mutex);
    frame = {};
    if (!std::isfinite(ms)) { error = "Tiempo de video no valido"; return false; }
    ms = std::max(0.0, ms);
    p.requestLocked(ms); const auto ticket = p.requests.wanted;
    if (!p.requests.openFailed && p.requests.frame.covers(ms)) {
        frame = p.requests.frame; error.clear(); return true;
    }
    if (!p.changed.wait_for(lock, std::chrono::seconds(10), [&] {
        return p.requests.openFailed || p.requests.completedId >= ticket.id ||
               p.requests.wanted.generation != ticket.generation;
    })) {
        error = "Tiempo de espera agotado al decodificar el video"; return false;
    }
    error = p.requests.error();
    if (p.requests.openFailed || p.requests.wanted.generation != ticket.generation ||
        !p.requests.frame.covers(ms)) {
        if (error.empty()) error = "El lector no entrego el fotograma solicitado";
        return false;
    }
    frame = p.requests.frame; return true;
}
}
