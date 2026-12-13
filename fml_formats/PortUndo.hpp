// fml_formats — Deshacer una importacion, sin llevarse por delante tu trabajo.
//
// POR QUE HACE FALTA. La herramienta escribe DENTRO de la instalacion de otra
// persona. Hoy hay copia previa de todo lo que se reemplaza
// (`.fml/backups/<sello>/`) y el manifiesto sabe que se escribio y con que
// contenido, pero volver atras es copiar archivos a mano. El primer usuario al
// que un import no le guste dira "me metio cosas en mi mod y no se como
// quitarlas", y tendra razon.
//
// LA REGLA, que es la de `planUpdate` mirada al reves:
//
//   la huella coincide y no habia nada antes  -> se quita
//   la huella coincide y habia algo antes     -> vuelve la copia previa
//   la huella NO coincide                     -> lo has tocado: NO se toca
//   no hay huella                             -> no se puede demostrar: NO se toca
//
// Los dos ultimos casos son el motivo de que esto exista. Un "deshacer" que se
// lleva por delante lo que editaste despues es peor que no tener deshacer: al
// menos copiando a mano uno mira lo que borra.
//
// ESTE MODULO NO ESCRIBE. Devuelve el plan y quien lo ejecute decide, con el
// recuento delante. Un borrado que no se puede revisar antes no es una
// operacion, es un accidente esperando.
#pragma once

#include "PortManifest.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace fml {

enum class UndoAction {
    Remove,         // lo escribimos, sigue intacto y antes no habia nada
    Restore,        // lo reemplazamos: vuelve lo que habia
    KeepAndReport,  // no se puede demostrar que sea nuestro e intacto
    Missing,        // ya no esta; nada que hacer
};

const char* toString(UndoAction action);

struct UndoStep {
    std::string path;
    UndoAction  action = UndoAction::KeepAndReport;
    std::string reason;      // por que, cuando no se toca
    std::string backupPath;  // de donde vuelve, cuando es Restore
};

struct UndoPlan {
    std::vector<UndoStep> steps;

    int removes = 0;
    int restores = 0;
    int kept = 0;     // los que NO se tocan: el numero que hay que mirar
    int missing = 0;

    // Cuantos archivos cambia de verdad. Si es 0 no hay nada que confirmar.
    int touches() const { return removes + restores; }
};

// Como mirar el disco. Se pasa por funcion para que el plan se pueda comprobar
// sin un proyecto de verdad: lo que decide es la regla, no el sistema de
// archivos.
struct UndoProbe {
    // Contenido actual del archivo, o vacio si ya no esta.
    std::function<std::optional<std::string>(const std::string& path)> read;
    // RUTA de la copia previa mas reciente en `.fml/backups/`, si la hubo. Se
    // devuelve la ruta y no el contenido por dos motivos: al planificador solo
    // le hace falta saber si existe, y quien ejecute necesita de donde copiar
    // -cargar en memoria un PNG grande para decidir seria pagar de mas-.
    std::function<std::optional<std::string>(const std::string& path)> backupPath;
};

UndoPlan planUndo(const PortManifest& manifest, const UndoProbe& probe);

// El plan en texto, para poder leerlo antes de confirmar.
std::string undoReport(const UndoPlan& plan);

}  // namespace fml
