#pragma once

#include "../fml_core/Chart.hpp"
#include "../fml_core/Diagnostics.hpp"
#include "../fml_core/Model.hpp"
#include "../fml_io/Vfs.hpp"

#include <string>
#include <vector>

namespace fml {

// Construye el inventario autoritativo de HScript sin ejecutar codigo. La
// ejecucion posterior actualiza los ScriptReport, pero nunca vuelve a descubrir
// scripts por su cuenta.
void buildCodenameScriptGraph(const Vfs& vfs, ProjectIndex& project,
                              DiagnosticSink& sink);

// Orden de scripts aplicable a una partida concreta, ya filtrado por stage,
// roster, eventos y note types usados.
std::vector<std::string> codenameScriptsForSong(const ProjectIndex& project,
                                                const UniversalChart& chart,
                                                const std::string& songId,
                                                const std::string& difficulty);

// Lee exactamente la copia de proveedor descrita por ScriptDescriptor. Esto
// importa para globals ocultos por overlays: resolver solo por ruta devolveria
// siempre el ganador y ejecutaria varias veces el mismo archivo. En `.pack`
// devuelve exclusivamente el bloque [1], que es el script segun Codename.
Result<std::string> readCodenameScriptSource(const Vfs& vfs,
                                             const ScriptDescriptor& descriptor);

}  // namespace fml
