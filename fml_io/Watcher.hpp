// fml_io — Vigilancia de archivos para el hot reload.
//
// DESIGN, propuesta original punto 14: «Aseprite en un monitor y Funkin Mod Lab
// en el otro; cambias un sprite y ves el resultado casi inmediatamente».
//
// POR QUE SONDEO Y NO EVENTOS DEL SISTEMA
// El problema real no es enterarse del cambio: es enterarse CUANDO EL ARCHIVO YA
// ESTA COMPLETO. Aseprite escribe el PNG y el XML por separado, Photoshop
// escribe a un temporal y renombra, y Windows bloquea el archivo mientras tanto.
// Un watcher de eventos dispara con el archivo a medias y hay que montarle
// igualmente una espera de estabilidad encima.
//
// Sondear tamano+mtime y exigir que no cambien entre dos pasadas ES esa espera,
// sin dependencias ni hilos del sistema. Sobre los 869 archivos del juego base
// una pasada cuesta ~2 ms; se hace en un hilo aparte cada 400 ms.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <condition_variable>
#include <set>
#include <vector>

namespace fml {

class Watcher {
public:
    ~Watcher();

    // `files` son rutas virtuales -> rutas reales. Se copian: el watcher no
    // depende de que la VFS siga viva.
    void start(std::vector<std::pair<std::string, std::filesystem::path>> files,
               int pollMs = 400,std::vector<std::filesystem::path> roots = {});
    void stop();

    bool running() const { return m_running.load(); }
    bool ready() const {return m_ready.load();}
    void setEnabled(bool on) { m_enabled.store(on); }
    bool enabled() const { return m_enabled.load(); }

    // Vacia la cola de cambios ya estabilizados. Se llama desde el hilo de la UI.
    std::vector<std::string> drain();

    // Un archivo que acabamos de escribir NOSOTROS no debe dispararse: la app lo
    // registra para que el watcher ignore ese cambio concreto.
    void ignoreNextChange(const std::string& virtualPath);

    size_t watchedCount() const { return m_count.load(); }

private:
    struct Entry {
        std::filesystem::path path;
        std::string virtualPath;
        bool missing=false,pendingMissing=false;
        std::int64_t mtime = 0;
        std::uintmax_t size = 0;
        // Cambio detectado pero aun no estable: se confirma en la pasada siguiente.
        bool pending = false;
        std::int64_t pendingMtime = 0;
        std::uintmax_t pendingSize = 0;
    };

    void loop(int pollMs);

    std::vector<std::filesystem::path> m_roots;
    std::condition_variable m_wake;
    std::thread              m_thread;
    std::atomic<bool>        m_running{false},m_ready{false};
    std::atomic<bool>        m_enabled{true};
    std::atomic<size_t>      m_count{0};

    // El candado protege SOLO lo que comparten los dos hilos. `m_files` es del
    // hilo del watcher: sostener el candado durante el barrido lo volvia
    // sincrono para la UI y era la causa de los tirones (ver Watcher.cpp).
    std::mutex                          m_mutex;
    std::map<std::string, Entry>        m_files;    // solo el hilo del watcher
    std::set<std::string>               m_changed;  // protegido por m_mutex
    std::map<std::string, int>          m_ignore;   // protegido por m_mutex
};

}  // namespace fml
