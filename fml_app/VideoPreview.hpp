#pragma once

#include "../fml_render/VlcVideo.hpp"

#include <filesystem>
#include <map>
#include <set>
#include <string>

namespace fml {

class DiagnosticSink;
class GlRenderer;
class RuntimeSession;
class Vfs;

// Une objetos `video` confirmados por HScript con el decoder y la textura
// dinamica. No conoce nombres de mods, canciones ni eventos.
class VideoPreview {
public:
    bool initialize(const std::filesystem::path& providerRoot, std::string& error);
    void shutdown(GlRenderer* renderer = nullptr);
    bool available() const { return m_backend.available(); }
    const std::filesystem::path& providerRoot() const { return m_backend.providerRoot(); }
    const std::string& lastError() const { return m_backend.lastError(); }
    std::size_t activeVideos() const { return m_activeVideos; }
    std::size_t uploadedFrames() const { return m_uploadedFrames; }

    void sync(const RuntimeSession& observed, RuntimeSession& signals,
              const Vfs& vfs, GlRenderer& renderer, DiagnosticSink& sink,
              bool transportPlaying, double timelinePositionMs);

private:
    struct Tracked {
        std::string source;
        std::vector<std::string> options;
        int actionSerial = -1;
        // La accion que un script pidio mientras la preview estaba pausada. No
        // se confirma hasta que el reloj de la cancion vuelva a avanzar: VLC
        // tiene su propio reloj y de otro modo una precarga puede llegar al
        // final antes de que su evento de chart exista.
        int deferredActionSerial = -1;
        int positionSerial = -1;
        int autoPausedSerial = -1;
        std::uint64_t frameSerial = 0;
        bool transportSuspended = false;
        // Solo un video que llego a mostrarse puede cerrar una cinematica. Los
        // preloads ocultos usan play/pause para obtener formato y no deben
        // disparar su callback de fin.
        bool presentationArmed = false;
        // Un evento reconstruido por seek conserva el instante del chart en
        // que pidio play/resume. El salto se reaplica cuando VLC confirma el
        // formato porque set_time durante Opening puede ser ignorado.
        int timelineSeekActionSerial = -1;
        double timelineSeekMs = 0.0;
        bool timelineSeekAfterFormat = false;
        bool timelineCompletionSent = false;
        std::string texture;
    };

    VlcVideoBackend m_backend;
    std::map<std::string, Tracked> m_tracked;
    std::set<std::string> m_reported;
    std::size_t m_activeVideos = 0;
    std::size_t m_uploadedFrames = 0;
};

}  // namespace fml
