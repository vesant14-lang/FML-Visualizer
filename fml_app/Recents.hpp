// fml_app — Proyectos recientes.
//
// Viven FUERA del proyecto, en `%APPDATA%\FunkinModLab\recent.json`. No pueden
// ir en el `.fml/` de un proyecto por lo obvio: la lista sirve justo cuando
// todavia no hay ninguno abierto.
//
// Una entrada que ya no existe en disco NO se borra sola. Un disco externo
// desconectado no es lo mismo que un proyecto que ya no quieres, y decidir por
// el usuario ahi es perder trabajo suyo.
#pragma once

#include <filesystem>
#include <string>
#include <vector>
#include <utility>
#include <optional>

namespace fml {

struct RecentProject {
    std::string path;         // raiz del proyecto
    std::string mod;          // mod elegido, vacio = el primero
    // Base de Codename montada como fallback para un mod distribuido suelto.
    // Se conserva por proyecto: reiniciar o abrirlo desde Recientes no debe
    // convertir una sesion completa en otra sin assets base.
    std::string externalBase;
    std::string displayName;  // nombre del mod o de la carpeta
    std::string engine;       // lo que dijo detect()
    std::string lastOpened;   // "20260812-091500"
    bool        baseOnly = false;  // true = editar assets/ directamente
    bool        missing = false;   // rellenado al cargar: la ruta ya no existe
};

class Recents {
public:
    // Explicit directory also lets tests avoid the real user's preferences.
    explicit Recents(std::filesystem::path storageDirectory = {})
        : m_storageDirectory(std::move(storageDirectory)) {}
    // Carpeta de configuracion del usuario. Vacia si no se puede determinar.
    static std::filesystem::path configDir();

    void load();
    bool save();

    // Sube el proyecto al principio, sin duplicar (misma ruta + mismo mod).
    void touch(const std::string& path, const std::string& mod,
               const std::string& displayName, const std::string& engine,
               bool baseOnly = false, const std::string& externalBase = {});
    void remove(size_t index);

    const std::vector<RecentProject>& items() const { return m_items; }
    bool recoveryRequired() const { return m_preserveSource; }
    const std::string& saveError() const { return m_saveError; }
    std::filesystem::path storageDirectory() const {
        return m_storageDirectory.empty() ? configDir() : m_storageDirectory;
    }

private:
    std::vector<RecentProject> m_items;
    std::filesystem::path m_storageDirectory;
    bool m_preserveSource = false;
    bool m_loaded = false;
    std::optional<std::string> m_baseline;
    std::string m_saveError;
    static constexpr size_t kMax = 12;
};

}  // namespace fml
