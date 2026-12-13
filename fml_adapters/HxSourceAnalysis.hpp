#pragma once

#include "../fml_core/Diagnostics.hpp"
#include "../fml_core/Model.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace fml {

// Analisis lexico/estructural, no ejecucion. Es compartido por el inventario de
// scripts y por el inspector de fuentes de una build para que ambos entiendan
// comentarios, strings, tipos secundarios y lineas de la misma forma.
HxStaticFacts inspectHxSourceText(const std::string& source,
                                 HxSourceRole role,
                                 const std::string& logicalPath = {});

// Rellena tanto los hechos HX nuevos como los campos legados que consumen el
// ScriptGraph (imports, hooks, importScript, APIs y eventos reclamados).
void indexHxScriptSource(const std::string& source, ScriptDescriptor& descriptor,
                         HxSourceRole role);

// Lee Project.xml/.hxml/haxelib.json sin ejecutar Haxe ni macros. Anade al
// EngineProfile los classpaths, librerias, defines y archivos de evidencia, y
// calcula un fingerprint reproducible de esa configuracion.
bool applyHxBuildProfile(EngineProfile& profile,
                         const std::filesystem::path& input,
                         DiagnosticSink& sink);

struct HxTypeLocation {
    bool found = false;
    std::string requested;
    std::string file;
    std::string packageName;
    std::string declaredKind;
    std::string declaredName;
    int declarationLine = -1;
};

// Resolucion de solo lectura que respeta los tipos secundarios de un modulo.
// `roots` puede contener source/, std/ o la carpeta lib/ de una instalacion de
// Haxe; en este ultimo caso se expande la version seleccionada por .current y
// el classPath de haxelib.json.
HxTypeLocation locateHxTypeSource(const std::string& dottedType,
                                  const std::vector<std::string>& roots);

// Promueve o degrada requisitos de import/API usando la superficie anunciada
// por el FmlScriptHost que realmente arranco. No hay una segunda allowlist en
// C++: los nombres provienen del mapa de variables del interprete Haxe.
void applyHxSafeSurface(ProjectIndex& project,
                        const std::vector<std::string>& symbols,
                        const std::string& backend = "FmlScriptHost");

// Cruza los accesos `receptor.miembro` inferidos del fuente con los miembros
// que el interprete realmente expone. Las claves son variables/clases de la
// superficie segura y los valores vienen de reflexion en el host Haxe.
void applyHxSafeMembers(
    ProjectIndex& project,
    const std::map<std::string, std::vector<std::string>>& members,
    const std::string& backend = "FmlScriptHost");

// Une un diagnostico observado durante parse/load/callback con la cadena
// estatica del script. Los hechos se deduplican para que Advance a 60 Hz no
// infle la UI ni el manifiesto.
void applyHxRuntimeIssue(ProjectIndex& project,
                         const std::string& scriptId,
                         ScriptIssueKind kind,
                         const std::string& api,
                         const std::string& message,
                         const std::string& impact,
                         int line);

}  // namespace fml
