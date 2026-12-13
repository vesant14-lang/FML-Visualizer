// fml_io — Log estructurado y persistente de una sesion del editor.
//
// Una linea JSON por evento permite comparar una preview defectuosa con el
// estado que realmente cargo el editor sin depender de capturas de pantalla.
#pragma once

#include <chrono>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fml {

class SessionLog {
public:
    using Field = std::pair<std::string, std::string>;

    SessionLog() = default;
    ~SessionLog();

    SessionLog(const SessionLog&) = delete;
    SessionLog& operator=(const SessionLog&) = delete;

    // Crea <almacenamiento>/.fml/logs/<stamp>.jsonl. El llamador entrega una
    // carpeta de datos de usuario, nunca la instalacion/mod que se inspecciona.
    bool open(const std::filesystem::path& storageRoot, const std::string& stamp);
    void close();

    void event(const std::string& category, const std::string& name,
               std::initializer_list<Field> fields = {});

    // Igual, pero con los campos armados en tiempo de ejecucion. Hace falta
    // cuando el numero de campos no se sabe al escribir el codigo: el desglose
    // de un tiron tiene una columna por bloque del frame.
    void eventFields(const std::string& category, const std::string& name,
                     const std::vector<Field>& fields);

    bool enabled() const { return m_open.load(); }
    const std::filesystem::path& path() const { return m_path; }
    const std::string& error() const { return m_error; }
    size_t linesWritten() const { return m_lines.load(); }
    size_t droppedLines() const {return m_dropped.load();}
    size_t repeatedEvents() const {return m_repeated.load();}

private:
    static std::string escape(const std::string& value);
    void write(const std::string& category, const std::string& name,
               const Field* begin, const Field* end);
    void writerLoop();

    std::filesystem::path m_path;
    std::ofstream         m_stream;
    std::chrono::steady_clock::time_point m_started;
    std::string m_error;
    std::atomic<size_t> m_lines{0},m_dropped{0},m_repeated{0};
    std::atomic<bool> m_failed{false};
    size_t m_queueBytes=0,m_fileBytes=0;
    std::atomic<bool>   m_open{false};
    std::mutex              m_queueMutex;
    std::condition_variable m_queueWake;
    std::deque<std::string> m_queue;
    std::thread             m_writer;
    bool                    m_stopping = false;
};

}  // namespace fml
