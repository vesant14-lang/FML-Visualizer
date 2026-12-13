// fml_app — Escritor MP4 (H.264), deliberadamente independiente de la UI.
//
// No hace falta ffmpeg ni ninguna libreria de terceros: el codificador H.264
// viene DENTRO de Windows. Media Foundation lo expone via `IMFSinkWriter`, y su
// cabecera y sus libs (`mfapi.h`, `mfreadwrite.h`, `Mfplat`, `mfreadwrite`,
// `mfuuid`) estan en el SDK que ya usa este arbol. Para quien use FML eso son
// cero dependencias y cero descargas.
//
// A cambio es Windows-only, que es donde vive FML entero: MSVC, SDL3, win32 y
// la captura por DXGI. Si algun dia hay build para otra plataforma, esta unidad
// es la que habria que reimplementar, y por eso esta aislada aqui detras de una
// interfaz que no menciona COM.
//
// Recibe fotogramas RGBA de arriba abajo -tal y como los devuelve
// `GlRenderer::endOffscreenFrame`- y se encarga por dentro de convertirlos a lo
// que espera el codificador.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace fml {

struct Mp4Settings {
    int width = 1280;
    int height = 720;
    int fps = 30;
    // Bits por segundo. 12 Mb/s a 1080p30 es calidad de sobra para material
    // sintetico como este -planos, bordes duros, texto-, que es justo lo que
    // peor lleva un bitrate bajo.
    int bitrate = 12000000;
    // Audio DENTRO del mismo fichero. Con `audioChannels` a 0 el MP4 sale
    // mudo. Entregar el video por un lado y el audio por otro para que el
    // usuario los junte en otro programa no es exportar: es dejar el trabajo a
    // medias.
    //
    // El codificador AAC de Windows solo acepta i16 a 44100 o 48000 Hz y 1 o 2
    // canales -que es exactamente lo que produce AudioEngine-, y solo unos
    // pocos bitrates: 12000, 16000, 20000 y 24000 bytes/s.
    int audioChannels = 0;
    int audioSampleRate = 48000;
    int audioBytesPerSecond = 24000;   // 192 kb/s
};

// Lo que un MP4 terminado dice de si mismo. Antes de anunciar una exportacion
// como buena hay que abrirla y mirar: un fichero con bytes dentro puede no
// tener indice, o haber perdido la pista de audio si el codificador la
// rechazo, y eso no se puede descubrir al reproducirlo mas tarde.
struct Mp4Info {
    bool   hasVideo = false;
    bool   hasAudio = false;
    double durationMs = 0.0;
};

bool inspectMp4(const std::filesystem::path& file, Mp4Info& info,
                std::string& error);

class Mp4Writer {
public:
    Mp4Writer();
    ~Mp4Writer();
    Mp4Writer(const Mp4Writer&) = delete;
    Mp4Writer& operator=(const Mp4Writer&) = delete;

    // Abre el destino y deja el codificador listo. Devuelve false y llena
    // `error` con algo legible: el sitio mas probable de fallo es que el
    // sistema no tenga el codificador H.264, y eso hay que poder decirlo.
    bool open(const std::filesystem::path& destination,
              const Mp4Settings& settings, std::string& error);

    // Un fotograma RGBA de arriba abajo, `width * height * 4` bytes.
    bool writeFrameRgba(const std::uint8_t* rgba, std::string& error);

    // Muestras i16 intercaladas, `frames * audioChannels`. Los tiempos salen
    // del contador interno de frames escritos, no del reloj de video: asi el
    // audio no se va del video aunque los bloques no cuadren con los
    // fotogramas.
    bool writeAudio(const short* interleaved, std::size_t frames,
                    std::string& error);
    bool hasAudioStream() const;
    // Por que el video salio mudo, cuando salio mudo. Vacio si no habia que
    // escribir audio o si se escribio bien.
    std::string audioProblem() const;

    // Cierra el contenedor. Sin esto el fichero queda sin indice y no se puede
    // reproducir, asi que cancelar a mitad tiene que llamar a `abort`.
    bool finish(std::string& error);
    void abort();

    bool isOpen() const;
    int  framesWritten() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace fml
