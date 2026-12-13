// fml_formats — Parsers del XML de Codename Engine.
//
// Escrito contra la especificacion real: los nodos y atributos salen de leer
// `source/funkin/game/Stage.hx` y `Character.hx` del fuente del motor
// (CORPUS §13), no de adivinar a partir de muestras.
//
// Regla que impone el corpus (§16): NUNCA coincidencia exacta de nombre.
// El juego base usa <dad>/<boyfriend> y `scroll`; Tricky One Shot usa
// <opponent>/<player> y `scrollx`. Todo pasa por tabla de alias.
#pragma once

#include "../fml_core/Diagnostics.hpp"
#include "../fml_core/Model.hpp"

#include <string>
#include <vector>

namespace fml {
namespace codename {

// "2..12,0,1"  ->  {2,3,4,5,6,7,8,9,10,11,12,0,1}
std::vector<int> parseIndices(const std::string& spec);

Result<UniversalStage> parseStage(const std::string& xmlText,
                                  const std::string& sourcePath,
                                  DiagnosticSink&    sink);

Result<UniversalCharacter> parseCharacter(const std::string& xmlText,
                                          const std::string& sourcePath,
                                          DiagnosticSink&    sink);

}  // namespace codename
}  // namespace fml
