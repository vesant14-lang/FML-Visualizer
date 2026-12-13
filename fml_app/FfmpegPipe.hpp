// fml_app — ffmpeg como ACELERADOR OPCIONAL, nunca como requisito.
//
// FML exporta MP4 sin depender de nada: el codificador H.264 viene dentro de
// Windows y Media Foundation lo expone. Eso es una virtud del producto -cero
// descargas para el usuario- y no se toca.
//
// Lo que Media Foundation NO puede dar es VIDEO CON CANAL ALFA. H.264 no lo
// tiene, y en Windows no hay codificador de VP9 ni de ProRes. Asi que un
// visualizador con fondo transparente solo puede salir como secuencia PNG, que
// obliga a montarla en otro programa.
//
// ffmpeg cierra ese hueco, y solo ese. Si esta instalado se ofrecen los
// formatos que trae; si no, no se ofrecen y se dice por que. Nunca se pide
// instalarlo para hacer lo que ya se podia hacer.
//
// No se enlaza ffmpeg ni se usa su API: se ejecuta y se le dan los fotogramas
// por la entrada estandar, que es la forma documentada y la que no ata a FML a
// ninguna version ni licencia de sus librerias.
#pragma once

#include <cstddef>
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace fml {

// Lo que se sabe del ffmpeg de esta maquina. Sin `present`, el resto no
// significa nada.
struct FfmpegInfo {
    bool present = false;
    std::string path;       // el ejecutable que se usaria
    std::string version;    // primera linea de `-version`, para poder ensenarla
    bool vp9 = false;       // libvpx-vp9: es el que lleva alfa (yuva420p)
    bool opus = false;      // libopus, para el audio del WebM
    std::string problem;    // por que no sirve, cuando `present` es false
};

// Busca ffmpeg. Con `configuredPath` no vacio se prueba ESE y no se busca mas:
// si el usuario dijo cual, usar otro seria desobedecerle en silencio. Vacio
// busca en el PATH.
//
// Preguntar cuesta lanzar un proceso, asi que el llamante deberia guardarse el
// resultado y no llamar por frame.
FfmpegInfo probeFfmpeg(const std::string& configuredPath);

// Saca la pista de audio de un video a un WAV estereo de 48 kHz. Bloquea
// hasta que ffmpeg termina: llamalo desde un hilo aparte. `hasAudio` queda
// en falso -sin error- cuando el video sencillamente no trae sonido, que
// no es un fallo y no hay que reintentarlo.
bool extractAudioWav(const std::string& ffmpeg, const std::filesystem::path& video,
                     const std::filesystem::path& wav, bool& hasAudio,
                     std::string& error, const std::atomic_bool* cancel = nullptr);

// Un ffmpeg corriendo al que se le escriben fotogramas crudos.
struct FfmpegQueueStats {
    size_t queuedBytes=0,queuedPackets=0,peakBytes=0,peakPackets=0;
    size_t acceptedPackets=0,completedPackets=0;
};
enum class FfmpegQueueState { Ready, Busy, Failed };
enum class FfmpegFinishState { Pending, Succeeded, Failed };
class FfmpegPipe {
public:
    FfmpegPipe();
    ~FfmpegPipe();
    FfmpegPipe(const FfmpegPipe&) = delete;
    FfmpegPipe& operator=(const FfmpegPipe&) = delete;

    // `arguments` NO incluye el nombre del programa. Se citan aqui: una ruta
    // con espacios -que en Windows es lo normal- partiria el comando en dos.
    bool open(const std::string& executable,
              const std::vector<std::string>& arguments, std::string& error);

    // Owns a copy before returning. FIFO writer overlaps encoding with rendering.
    // At most 3 packets / 128 MiB INCLUDING the active write; applies backpressure
    // when full. Success means accepted, not encoded: finish must also succeed.
    bool write(const void* data, std::size_t bytes, std::string& error);
    // Single producer / owner thread. Neither call waits for pipe capacity.
    // writeState is advisory; tryWrite returning Ready means it owns a copy.
    // Busy accepts nothing; retry the SAME frame without advancing its clock.
    FfmpegQueueState writeState(std::size_t bytes,std::string& error);
    FfmpegQueueState tryWrite(const void* data,std::size_t bytes,std::string& error);
    // Starts EOF/drain on first call. Poll from the owner thread; abort remains
    // available. Success requires all accepted frames and a successful process.
    FfmpegFinishState pollFinish(std::string& error);
    FfmpegQueueStats queueStats() const;

    // Cierra la entrada y ESPERA a que termine. Sin esperar, el fichero puede
    // no estar completo cuando el llamante vaya a comprobarlo; y el codigo de
    // salida es lo unico que distingue «termino» de «se murio a mitad».
    bool finish(std::string& error);
    void abort();

    bool isOpen() const;
    // Ultimas lineas que escribio ffmpeg en su salida de error. Es donde dice
    // lo que fue mal, y sin ensenarlo el fallo seria «no funciono» a secas.
    std::string log() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// Un WAV PCM de 16 bits. Hace falta porque el audio entra a ffmpeg como fichero
// -un segundo pipe en Windows complica mucho mas de lo que ahorra- y porque un
// WAV se escribe en veinte lineas y no anade dependencias.
bool writeWavPcm16(const std::string& path, const std::vector<short>& interleaved,
                   int sampleRate, int channels, std::string& error);

}  // namespace fml
