#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace fml {

struct DecodedVideoFrame {
    int width = 0;
    int height = 0;
    std::uint64_t serial = 0;
    std::vector<unsigned char> bgra;
};

// Lo que se puede OBSERVAR de un reproductor, en un solo sitio. El
// sincronizador decide con esto en vez de recordar lo que mando: un
// reproductor puede haber sido destruido y creado de nuevo (`generation`), la
// busqueda puede haberse perdido (`positionMs`), y el final o el error solo
// se ven en `state`.
struct VideoPlayerView {
    bool loaded = false;
    // Sube cada vez que el backend crea un reproductor para este objeto.
    std::uint64_t generation = 0;
    // libvlc_state_t: 0 NothingSpecial, 1 Opening, 2 Buffering, 3 Playing,
    // 4 Paused, 5 Stopped, 6 Ended, 7 Error.
    int state = 0;
    // VLC ya dijo el formato: a partir de aqui las busquedas no se pierden.
    bool formatReady = false;
    // Hay al menos un cuadro presentado.
    bool hasFrame = false;
    // Reloj de VLC en ms, o -1 si no hay reproduccion activa.
    double positionMs = -1.0;
    // Duracion del medio en ms, o -1 si aun no se sabe.
    double durationMs = -1.0;
    int width = 0;
    int height = 0;
};

struct VideoBackendEvent {
    enum class Kind { FormatReady, Ended, Error };
    Kind kind = Kind::Error;
    std::string objectId;
    int width = 0;
    int height = 0;
    std::string message;
};

// Decodificador aislado de HScript y OpenGL. libVLC se carga por ruta absoluta
// en runtime: el proveedor validado por Libraries es el que realmente decodifica.
class VlcVideoBackend {
public:
    VlcVideoBackend();
    ~VlcVideoBackend();
    VlcVideoBackend(const VlcVideoBackend&) = delete;
    VlcVideoBackend& operator=(const VlcVideoBackend&) = delete;

    bool initialize(const std::filesystem::path& providerRoot, std::string& error);
    void shutdown();
    bool available() const;
    const std::filesystem::path& providerRoot() const;
    const std::string& lastError() const;

    bool load(const std::string& objectId, const std::filesystem::path& mediaPath,
              const std::vector<std::string>& options, std::string& error);
    bool control(const std::string& objectId, const std::string& action,
                 std::string& error);
    bool seek(const std::string& objectId, double positionMs, std::string& error);
    double durationMs(const std::string& objectId) const;
    VideoPlayerView view(const std::string& objectId) const;
    // Tope de tamano de cuadro. Por encima, VLC escala al decodificar: un
    // 4K en un lienzo de 1280x720 son 33 MB por cuadro que nadie va a ver.
    void setMaximumFrameSize(int width, int height);
    void remove(const std::string& objectId);
    void retainOnly(const std::vector<std::string>& objectIds);
    std::vector<VideoBackendEvent> pollEvents();
    bool copyFrame(const std::string& objectId, std::uint64_t afterSerial,
                   DecodedVideoFrame& frame) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace fml
