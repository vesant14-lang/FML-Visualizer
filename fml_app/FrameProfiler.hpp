// fml_app — Desglose del tiempo de frame por bloque.
//
// POR QUE EXISTE (M3): «arregle las lecturas por frame del panel de canciones y
// siguen los tirones» — o sea que el diagnostico era incompleto y elegir al
// siguiente sospechoso a ojo es como se llego ahi. Esto mide.
//
// Tres decisiones que hacen que el numero sirva:
//
//   1. LA ESPERA DE VSYNC ES SU PROPIO BLOQUE. `SDL_GL_SwapWindow` se lleva todo
//      lo que sobra hasta el siguiente vblank: metido con el resto haria que la
//      app pareciera lenta justo cuando va sobrada.
//   2. LO QUE IMPORTA ES EL MAXIMO, NO LA MEDIA. Un tiron es un frame de 80 ms
//      entre cincuenta de 16: la media ni se entera. Se guarda la ventana
//      entera y, del PEOR frame, el desglose completo — que es lo unico que
//      senala al culpable.
//   3. QUEDA ESCRITO. Cada tiron emite una linea en el log de sesion con su
//      desglose, asi que un tiron de hace diez minutos sigue siendo
//      diagnosticable sin haber estado mirando el panel.
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <string>
#include <vector>

namespace fml {

// Los bloques del bucle. El orden es el del frame, para que la tabla se lea
// como el codigo.
enum class FrameZone {
    Eventos,      // SDL_PollEvent + dialogo de archivos
    HotReload,    // sondeo del watcher y recargas
    ScriptRuntime,// entrega de lotes del host HScript seguro
    ExactRuntime, // telemetria y controles del proceso Codename
    ExactCapture, // WGC + subida del framebuffer exacto
    Escena,       // animador + buildStageRenderList + perfiles de stage
    Picking,      // que hay bajo el cursor
    Render,       // GL: la escena
    Paneles,      // ImGui: proyecto, capas, inspector, vista...
    PanelCanciones,
    EditorChart,
    ImGuiRender,  // ImGui::Render + RenderDrawData + ventanas fuera
    Swap,         // espera de vsync
    Count
};

const char* toString(FrameZone zone);

class FrameProfiler {
public:
    static constexpr size_t kZones   = static_cast<size_t>(FrameZone::Count);
    // 4 segundos a 60 Hz. Suficiente para que un tiron siga estando dentro
    // cuando el usuario mira el panel, y barato de recorrer entero.
    static constexpr size_t kHistory = 240;

    struct Frame {
        std::array<float, kZones> ms{};
        float total = 0.0f;
    };

    void beginFrame();
    void endFrame();

    void enter(FrameZone zone);
    void leave(FrameZone zone);

    // Umbral por encima del cual un frame cuenta como tiron. Por defecto 33 ms
    // (medio frame a 60 Hz perdido): por debajo de eso nadie percibe un salto.
    void  setHitchMs(float ms) { m_hitchMs = ms; }
    float hitchMs() const      { return m_hitchMs; }

    const Frame& last()  const { return m_last; }
    const Frame& worst() const { return m_worst; }   // el peor de la ventana
    Frame        average() const;
    float        medianTotal() const;
    size_t       frameCount() const { return m_count; }
    size_t       hitches() const    { return m_hitches; }
    void         resetWorst();

    // Historial de tiempo total, en orden, para dibujarlo. `out` se rellena con
    // los ultimos `kHistory` frames (o menos al principio).
    void totals(std::vector<float>& out) const;

    // true exactamente en el frame en que se detecta un tiron. Quien lo llama
    // decide si lo escribe en el log.
    bool consumeHitch();

    // Una linea legible con los bloques que mas pesaron en el peor frame.
    std::string worstSummary() const;

private:
    using Clock = std::chrono::steady_clock;

    Frame  m_current{};
    Frame  m_last{};
    Frame  m_worst{};
    float  m_hitchMs = 33.0f;
    size_t m_count   = 0;
    size_t m_hitches = 0;
    bool   m_pendingHitch = false;

    Clock::time_point m_frameStart{};
    std::array<Clock::time_point, kZones> m_zoneStart{};
    std::array<bool, kZones>              m_open{};

    std::vector<Frame> m_history;
    size_t             m_next = 0;
};

// RAII: mide desde su construccion hasta el final del ambito. Es la unica forma
// razonable de instrumentar bloques con `continue` y `return` por medio.
class ScopedZone {
public:
    ScopedZone(FrameProfiler& profiler, FrameZone zone)
        : m_profiler(profiler), m_zone(zone) { m_profiler.enter(zone); }
    ~ScopedZone() { m_profiler.leave(m_zone); }
    ScopedZone(const ScopedZone&) = delete;
    ScopedZone& operator=(const ScopedZone&) = delete;

private:
    FrameProfiler& m_profiler;
    FrameZone      m_zone;
};

}  // namespace fml
