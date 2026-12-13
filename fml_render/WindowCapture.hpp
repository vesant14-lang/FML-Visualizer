// Captura del framebuffer final de una ventana externa.
//
// Este modulo pertenece al backend exacto: no interpreta DrawCmd, offsets ni
// shaders. Windows Graphics Capture entrega los pixeles ya compuestos por el
// runtime de Codename y la UI decide donde mostrarlos.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fml {

enum class WindowCaptureState {
    Idle,
    WaitingForWindow,
    Capturing,
    Unsupported,
    Failed,
};

enum class WindowCapturePresentation {
    ExternalWindow,
    EmbeddedBackground,
};

inline const char* toString(WindowCaptureState state) {
    switch (state) {
        case WindowCaptureState::Idle:             return "idle";
        case WindowCaptureState::WaitingForWindow: return "waiting-for-window";
        case WindowCaptureState::Capturing:        return "capturing";
        case WindowCaptureState::Unsupported:      return "unsupported";
        case WindowCaptureState::Failed:           return "failed";
    }
    return "unknown";
}

struct WindowCaptureFrame {
    std::uint64_t sequence = 0;
    std::uint64_t capturedAtMonotonicNs = 0;
    int width = 0;
    int height = 0;
    // BGRA8, filas compactas de arriba hacia abajo.
    std::vector<unsigned char> bgra;
};

class WindowCapture {
public:
    WindowCapture();
    ~WindowCapture();
    WindowCapture(const WindowCapture&) = delete;
    WindowCapture& operator=(const WindowCapture&) = delete;

    // Se llama una vez por frame. Un PID nuevo invalida la captura anterior;
    // si la ventana todavia no existe, permanece esperando sin bloquear.
    void update(std::uint32_t processId);
    void stop();

    // EmbeddedBackground conserva la ventana visible para DWM/WGC, pero la
    // coloca fuera del escritorio en vez de minimizarla (minimizar detiene los
    // frames en varias builds de Lime/OpenFL). ExternalWindow restaura su sitio.
    void setPresentation(WindowCapturePresentation presentation);
    // Limita las copias GPU->CPU. No cambia la simulacion de Codename; el
    // protocolo de runtime controla por separado su draw/update framerate.
    void setTargetFps(int fps);

    // Consume solo el frame mas reciente. Los intermedios se descartan para
    // que un runtime rapido nunca acumule latencia en el editor.
    bool consumeLatest(WindowCaptureFrame& frame);

    WindowCaptureState state() const;
    std::string status() const;
    std::uint32_t processId() const;
    std::uintptr_t windowHandle() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace fml
