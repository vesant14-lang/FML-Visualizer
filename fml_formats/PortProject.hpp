// fml_formats — El porteo de una cancion entera, y el informe que lo cuenta.
//
// POR QUE HACE FALTA ALGO POR ENCIMA DE LOS ARCHIVOS. `SceneFlow` lee UN
// archivo y sabe decir "estas funciones las puede disparar otro script", pero
// no cual. El script de la cancion de Boxing Match WG llama a `endFly` en el
// step 528 y esa funcion vive en el escenario: hasta que los dos lados no se
// cruzan, hay dos listas y no un flujo.
//
// Y EL INFORME. Un import que entrega archivos sin decir que entro, que no y
// que quedo a medias obliga a auditarlo a mano, que es justo el trabajo que
// esto viene a quitar. El informe tiene cuatro secciones y ninguna es
// opcional:
//
//   QUE ENTRO        lo que ya funciona, con numeros
//   QUE QUEDO A MEDIAS  lo emitido con huecos, agrupado por motivo
//   QUE NO ENTRO     lo que no tiene equivalente, con su porque
//   QUE REVISAR      por donde empezar, ordenado por lo que mas toca
//
// La cuarta es la que convierte el informe en una lista de tareas en vez de
// en un parte de daños.
#pragma once

#include "HscriptEmit.hpp"
#include "SceneFlow.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace fml {

struct ProjectScript {
    std::string path;       // el original, tal cual lo trajo el mod
    std::string role;       // "cancion", "escenario", "global"...
    flow::Scene         scene;
    hscript::EmitResult emitted;
};

// Una llamada de un script a una funcion que puede vivir en otro.
struct CrossCall {
    std::size_t fromScript = 0;
    std::size_t fromPhase = 0;
    std::string name;
    // Donde acaba: (script, fase). Vacio = nadie la define, y eso es un
    // pendiente de los que importan.
    std::vector<std::pair<std::size_t, std::size_t>> targets;

    bool resolved() const { return !targets.empty(); }
};

struct PortProject {
    std::string songId;
    std::vector<ProjectScript> scripts;
    std::vector<CrossCall>     calls;

    // Recuento del escenario, que no sale de los scripts sino del importador.
    int stageObjects = 0;
    int stageFromScript = 0;

    void add(std::string path, std::string role, flow::Scene scene,
             hscript::EmitResult emitted);

    // Cruza las llamadas con las fases que las definen. Idempotente.
    void link();

    int emittedTotal() const;
    int pendingTotal() const;
    int phasesTotal() const;
};

// El informe, en texto. Va al panel y al archivo del porteo.
std::string portReport(const PortProject& project);

}  // namespace fml
