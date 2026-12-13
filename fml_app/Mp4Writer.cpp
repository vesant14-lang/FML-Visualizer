#include "Mp4Writer.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace fml {
namespace {

// Media Foundation devuelve HRESULT en todo. Traducirlo a algo que se pueda
// leer en la interfaz importa: el fallo tipico -no hay codificador H.264, que
// pasa en las ediciones N de Windows sin el Media Feature Pack- da un codigo
// que no dice nada por si solo.
std::string describe(HRESULT hr, const char* step) {
    char code[32];
    std::snprintf(code, sizeof code, "0x%08lX", static_cast<unsigned long>(hr));
    std::string text = std::string(step) + " (" + code + ")";
    if (hr == MF_E_TOPO_CODEC_NOT_FOUND || hr == MF_E_INVALIDMEDIATYPE)
        text += ": este Windows no trae el codificador H.264. Suele ser una "
                "edicion N; se arregla instalando el Media Feature Pack.";
    return text;
}

template <typename T>
void release(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

}  // namespace

struct Mp4Writer::Impl {
    IMFSinkWriter* writer = nullptr;
    DWORD stream = 0;
    DWORD audioStream = 0;
    bool  audio = false;
    std::string audioProblem;
    std::uint64_t audioFrames = 0;
    Mp4Settings settings;
    bool mfStarted = false;
    bool open = false;
    int frames = 0;
    LONGLONG frameDurationHns = 0;
    // Buffer de conversion reutilizado. Reservarlo por fotograma en una
    // exportacion de miles seria trabajo tirado y fragmentacion gratis.
    std::vector<std::uint8_t> bgra;
};

Mp4Writer::Mp4Writer() : m_impl(std::make_unique<Impl>()) {}

Mp4Writer::~Mp4Writer() { abort(); }

bool Mp4Writer::isOpen() const { return m_impl && m_impl->open; }
int  Mp4Writer::framesWritten() const { return m_impl ? m_impl->frames : 0; }

bool Mp4Writer::open(const std::filesystem::path& destination,
                     const Mp4Settings& settings, std::string& error) {
    abort();
    Impl& impl = *m_impl;
    impl.settings = settings;
    // H.264 exige dimensiones pares: con un ancho impar el codificador acepta
    // el tipo y luego escupe basura, que es peor que rechazarlo aqui.
    impl.settings.width = std::max(2, settings.width & ~1);
    impl.settings.height = std::max(2, settings.height & ~1);
    impl.settings.fps = std::clamp(settings.fps, 1, 240);
    impl.frameDurationHns = 10000000LL / impl.settings.fps;

    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) { error = describe(hr, "MFStartup"); return false; }
    impl.mfStarted = true;

    std::error_code ec;
    std::filesystem::create_directories(destination.parent_path(), ec);

    IMFAttributes* attributes = nullptr;
    hr = MFCreateAttributes(&attributes, 1);
    if (SUCCEEDED(hr)) {
        // Deja que MF use transformaciones por hardware si las hay. En una
        // exportacion de miles de fotogramas la diferencia no es cosmetica.
        attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        attributes->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    }
    hr = MFCreateSinkWriterFromURL(destination.wstring().c_str(), nullptr,
                                   attributes, &impl.writer);
    release(attributes);
    if (FAILED(hr)) {
        error = describe(hr, "MFCreateSinkWriterFromURL");
        abort();
        return false;
    }

    // --- lo que sale: H.264 en MP4 ------------------------------------------
    IMFMediaType* out = nullptr;
    hr = MFCreateMediaType(&out);
    if (SUCCEEDED(hr)) hr = out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    if (SUCCEEDED(hr)) hr = out->SetUINT32(MF_MT_AVG_BITRATE,
                                           static_cast<UINT32>(
                                               std::max(200000, settings.bitrate)));
    if (SUCCEEDED(hr)) hr = out->SetUINT32(MF_MT_INTERLACE_MODE,
                                           MFVideoInterlace_Progressive);
    if (SUCCEEDED(hr)) hr = MFSetAttributeSize(out, MF_MT_FRAME_SIZE,
                                               impl.settings.width,
                                               impl.settings.height);
    if (SUCCEEDED(hr)) hr = MFSetAttributeRatio(out, MF_MT_FRAME_RATE,
                                                impl.settings.fps, 1);
    if (SUCCEEDED(hr)) hr = MFSetAttributeRatio(out, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (SUCCEEDED(hr)) hr = impl.writer->AddStream(out, &impl.stream);
    release(out);
    if (FAILED(hr)) {
        error = describe(hr, "AddStream");
        abort();
        return false;
    }

    // --- lo que entra: RGB32 sin comprimir ----------------------------------
    IMFMediaType* in = nullptr;
    hr = MFCreateMediaType(&in);
    if (SUCCEEDED(hr)) hr = in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (SUCCEEDED(hr)) hr = in->SetUINT32(MF_MT_INTERLACE_MODE,
                                          MFVideoInterlace_Progressive);
    if (SUCCEEDED(hr)) hr = MFSetAttributeSize(in, MF_MT_FRAME_SIZE,
                                               impl.settings.width,
                                               impl.settings.height);
    if (SUCCEEDED(hr)) hr = MFSetAttributeRatio(in, MF_MT_FRAME_RATE,
                                                impl.settings.fps, 1);
    if (SUCCEEDED(hr)) hr = MFSetAttributeRatio(in, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    if (SUCCEEDED(hr)) hr = impl.writer->SetInputMediaType(impl.stream, in, nullptr);
    release(in);
    if (FAILED(hr)) {
        error = describe(hr, "SetInputMediaType");
        abort();
        return false;
    }

    // --- audio opcional: AAC dentro del mismo contenedor -------------------
    // Se anade DESPUES del video y antes de `BeginWriting`, que es lo unico
    // que exige `IMFSinkWriter`. Si el sistema no trae codificador AAC se dice
    // y se sigue sin audio: un video mudo es peor que uno con sonido, pero
    // mucho mejor que ninguno.
    if (impl.settings.audioChannels > 0) {
        IMFMediaType* aac = nullptr;
        hr = MFCreateMediaType(&aac);
        if (SUCCEEDED(hr)) hr = aac->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        if (SUCCEEDED(hr)) hr = aac->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
        if (SUCCEEDED(hr)) hr = aac->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        if (SUCCEEDED(hr)) hr = aac->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,
            static_cast<UINT32>(impl.settings.audioSampleRate));
        if (SUCCEEDED(hr)) hr = aac->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,
            static_cast<UINT32>(impl.settings.audioChannels));
        if (SUCCEEDED(hr)) hr = aac->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,
            static_cast<UINT32>(impl.settings.audioBytesPerSecond));
        if (SUCCEEDED(hr)) hr = aac->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0);
        if (SUCCEEDED(hr)) hr = impl.writer->AddStream(aac, &impl.audioStream);
        release(aac);

        IMFMediaType* pcm = nullptr;
        if (SUCCEEDED(hr)) hr = MFCreateMediaType(&pcm);
        if (SUCCEEDED(hr)) hr = pcm->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        if (SUCCEEDED(hr)) hr = pcm->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        if (SUCCEEDED(hr)) hr = pcm->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        if (SUCCEEDED(hr)) hr = pcm->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND,
            static_cast<UINT32>(impl.settings.audioSampleRate));
        if (SUCCEEDED(hr)) hr = pcm->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS,
            static_cast<UINT32>(impl.settings.audioChannels));
        if (SUCCEEDED(hr)) hr = pcm->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT,
            static_cast<UINT32>(impl.settings.audioChannels * 2));
        if (SUCCEEDED(hr)) hr = pcm->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND,
            static_cast<UINT32>(impl.settings.audioSampleRate *
                                impl.settings.audioChannels * 2));
        if (SUCCEEDED(hr)) hr = pcm->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
        if (SUCCEEDED(hr))
            hr = impl.writer->SetInputMediaType(impl.audioStream, pcm, nullptr);
        release(pcm);
        if (FAILED(hr)) {
            // Sin codificador AAC se sigue: un video mudo es peor que uno con
            // sonido, pero infinitamente mejor que ninguno. Quien llama
            // pregunta por `hasAudioStream()` y lo cuenta.
            impl.audioProblem = describe(hr, "AddStream(audio)");
            impl.audio = false;
        } else {
            impl.audio = true;
        }
    }

    hr = impl.writer->BeginWriting();
    if (FAILED(hr)) {
        error = describe(hr, "BeginWriting");
        abort();
        return false;
    }
    impl.bgra.assign(static_cast<std::size_t>(impl.settings.width) *
                     impl.settings.height * 4u, 0);
    impl.open = true;
    impl.frames = 0;
    return true;
}

bool Mp4Writer::writeFrameRgba(const std::uint8_t* rgba, std::string& error) {
    Impl& impl = *m_impl;
    if (!impl.open || !rgba) { error = "el escritor no esta abierto"; return false; }
    const int width = impl.settings.width;
    const int height = impl.settings.height;
    const DWORD bytes = static_cast<DWORD>(impl.bgra.size());

    // RGBA -> BGRA. `MFVideoFormat_RGB32` es BGRA en memoria, no RGBA: sin este
    // intercambio el video sale con el rojo y el azul cambiados, que es un
    // fallo facil de mirar y no de deducir.
    for (std::size_t i = 0; i + 3 < impl.bgra.size(); i += 4) {
        impl.bgra[i + 0] = rgba[i + 2];
        impl.bgra[i + 1] = rgba[i + 1];
        impl.bgra[i + 2] = rgba[i + 0];
        impl.bgra[i + 3] = rgba[i + 3];
    }

    IMFMediaBuffer* buffer = nullptr;
    HRESULT hr = MFCreateMemoryBuffer(bytes, &buffer);
    if (FAILED(hr)) { error = describe(hr, "MFCreateMemoryBuffer"); return false; }
    BYTE* target = nullptr;
    hr = buffer->Lock(&target, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        // Stride NEGATIVO sobre la ultima fila: RGB32 se almacena de abajo
        // arriba, y nosotros recibimos de arriba abajo. Voltear aqui con
        // `MFCopyImage` es una sola pasada; hacerlo antes seria otra copia.
        const LONG stride = static_cast<LONG>(width) * 4;
        hr = MFCopyImage(target, stride,
                         impl.bgra.data() + static_cast<std::size_t>(height - 1) *
                             static_cast<std::size_t>(stride),
                         -stride, static_cast<DWORD>(stride),
                         static_cast<DWORD>(height));
        buffer->Unlock();
    }
    if (SUCCEEDED(hr)) hr = buffer->SetCurrentLength(bytes);

    IMFSample* sample = nullptr;
    if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer);
    if (SUCCEEDED(hr))
        hr = sample->SetSampleTime(impl.frameDurationHns *
                                   static_cast<LONGLONG>(impl.frames));
    if (SUCCEEDED(hr)) hr = sample->SetSampleDuration(impl.frameDurationHns);
    if (SUCCEEDED(hr)) hr = impl.writer->WriteSample(impl.stream, sample);
    release(sample);
    release(buffer);
    if (FAILED(hr)) { error = describe(hr, "WriteSample"); return false; }
    ++impl.frames;
    return true;
}

bool Mp4Writer::hasAudioStream() const { return m_impl && m_impl->audio; }
std::string Mp4Writer::audioProblem() const {
    return m_impl ? m_impl->audioProblem : std::string();
}

bool Mp4Writer::writeAudio(const short* interleaved, std::size_t frames,
                           std::string& error) {
    Impl& impl = *m_impl;
    if (!impl.open || !impl.audio) { error = "el escritor no tiene audio"; return false; }
    if (!interleaved || frames == 0) return true;
    const std::size_t samples = frames *
        static_cast<std::size_t>(impl.settings.audioChannels);
    const DWORD bytes = static_cast<DWORD>(samples * sizeof(short));

    IMFMediaBuffer* buffer = nullptr;
    HRESULT hr = MFCreateMemoryBuffer(bytes, &buffer);
    if (FAILED(hr)) { error = describe(hr, "MFCreateMemoryBuffer(audio)"); return false; }
    BYTE* target = nullptr;
    hr = buffer->Lock(&target, nullptr, nullptr);
    if (SUCCEEDED(hr)) {
        std::memcpy(target, interleaved, bytes);
        buffer->Unlock();
    }
    if (SUCCEEDED(hr)) hr = buffer->SetCurrentLength(bytes);

    // Los tiempos salen del contador de frames ya escritos y no del reloj de
    // video: los bloques de audio no tienen por que cuadrar con los
    // fotogramas, y encadenarlos asi deja el desfase en cero por construccion.
    const LONGLONG start = static_cast<LONGLONG>(
        impl.audioFrames * 10000000ULL /
        static_cast<std::uint64_t>(impl.settings.audioSampleRate));
    const LONGLONG duration = static_cast<LONGLONG>(
        static_cast<std::uint64_t>(frames) * 10000000ULL /
        static_cast<std::uint64_t>(impl.settings.audioSampleRate));

    IMFSample* sample = nullptr;
    if (SUCCEEDED(hr)) hr = MFCreateSample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer);
    if (SUCCEEDED(hr)) hr = sample->SetSampleTime(start);
    if (SUCCEEDED(hr)) hr = sample->SetSampleDuration(duration);
    if (SUCCEEDED(hr)) hr = impl.writer->WriteSample(impl.audioStream, sample);
    release(sample);
    release(buffer);
    if (FAILED(hr)) { error = describe(hr, "WriteSample(audio)"); return false; }
    impl.audioFrames += frames;
    return true;
}

bool inspectMp4(const std::filesystem::path& file, Mp4Info& info,
                std::string& error) {
    info = Mp4Info();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        error = "el fichero no existe";
        return false;
    }
    if (std::filesystem::file_size(file, ec) == 0) {
        error = "el fichero esta vacio";
        return false;
    }
    HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr)) { error = describe(hr, "MFStartup(inspect)"); return false; }
    IMFSourceReader* reader = nullptr;
    hr = MFCreateSourceReaderFromURL(file.wstring().c_str(), nullptr, &reader);
    if (FAILED(hr)) {
        MFShutdown();
        // Que no se pueda abrir es la respuesta: un MP4 sin `Finalize` llega
        // hasta aqui con bytes dentro y no se reproduce en ningun sitio.
        error = describe(hr, "no se pudo abrir el video escrito");
        return false;
    }
    for (DWORD stream = 0; stream < 16; ++stream) {
        IMFMediaType* type = nullptr;
        if (FAILED(reader->GetNativeMediaType(stream, 0, &type))) break;
        GUID major = GUID_NULL;
        if (SUCCEEDED(type->GetGUID(MF_MT_MAJOR_TYPE, &major))) {
            if (major == MFMediaType_Video) info.hasVideo = true;
            else if (major == MFMediaType_Audio) info.hasAudio = true;
        }
        release(type);
    }
    PROPVARIANT duration;
    PropVariantInit(&duration);
    if (SUCCEEDED(reader->GetPresentationAttribute(
            static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
            MF_PD_DURATION, &duration)) && duration.vt == VT_UI8)
        info.durationMs = static_cast<double>(duration.uhVal.QuadPart) / 10000.0;
    PropVariantClear(&duration);
    release(reader);
    MFShutdown();
    if (!info.hasVideo) {
        error = "el video escrito no tiene pista de imagen";
        return false;
    }
    return true;
}

bool Mp4Writer::finish(std::string& error) {
    Impl& impl = *m_impl;
    if (!impl.open) { error = "el escritor no esta abierto"; return false; }
    const HRESULT hr = impl.writer->Finalize();
    impl.open = false;
    release(impl.writer);
    if (impl.mfStarted) { MFShutdown(); impl.mfStarted = false; }
    if (FAILED(hr)) { error = describe(hr, "Finalize"); return false; }
    return true;
}

void Mp4Writer::abort() {
    if (!m_impl) return;
    Impl& impl = *m_impl;
    // Sin `Finalize` el MP4 queda sin indice y no se puede reproducir. Cancelar
    // deja un fichero invalido a proposito: es mejor que uno que parece bueno y
    // se corta a la mitad sin avisar.
    release(impl.writer);
    if (impl.mfStarted) { MFShutdown(); impl.mfStarted = false; }
    impl.open = false;
    impl.frames = 0;
    impl.audio = false;
    impl.audioFrames = 0;
}

}  // namespace fml
