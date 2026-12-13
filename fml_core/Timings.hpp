#pragma once
// Tiempos por fase de una operacion larga (importar canciones, reindexar).
//
// Existe porque el perfil de fotograma solo sabe decir "paneles": un
// congelon de 88 s al importar cuatro canciones quedaba registrado sin causa.
// Quien lanza la operacion decide adonde van los tiempos -el registro de
// sesion, la salida de una prueba sin ventana-; aqui solo se miden.
#include <chrono>
#include <string>
#include <utility>
#include <vector>

namespace fml {

struct Timings {
    struct Entry {
        std::string phase;
        double      ms = 0.0;
        int         count = 0;
    };
    std::vector<Entry> entries;

    void clear() { entries.clear(); }

    // La misma fase dos veces se suma: 300 escrituras son una linea con su
    // cuenta, no 300 lineas.
    void add(const std::string& phase, double ms) {
        for (Entry& entry : entries)
            if (entry.phase == phase) { entry.ms += ms; ++entry.count; return; }
        entries.push_back({phase, ms, 1});
    }
};

class ScopedTiming {
public:
    ScopedTiming(Timings* sink, std::string phase)
        : m_sink(sink), m_phase(std::move(phase)),
          m_start(std::chrono::steady_clock::now()) {}
    ScopedTiming(const ScopedTiming&) = delete;
    ScopedTiming& operator=(const ScopedTiming&) = delete;
    ~ScopedTiming() {
        if (!m_sink) return;
        m_sink->add(m_phase, std::chrono::duration<double, std::milli>(
                                 std::chrono::steady_clock::now() - m_start).count());
    }

private:
    Timings*                              m_sink;
    std::string                           m_phase;
    std::chrono::steady_clock::time_point m_start;
};

} // namespace fml
