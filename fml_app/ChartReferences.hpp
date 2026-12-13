// fml_app — Lo que un chart NOMBRA y este proyecto no tiene.
//
// Un chart trae su stage y sus personajes por NOMBRE, no por contenido. Si el
// proyecto no los tiene, importarlo no falla: falla despues y lejos -Funkin se
// para con «Unable to load stage» (`PlayState.hx:2094`) y en Codename el
// personaje simplemente no aparece-, y para entonces ya nadie relaciona una
// cosa con la otra.
//
// Por eso la pregunta se hace ANTES de escribir, y se hace igual en los tres
// sitios por donde entra un chart: el importador del editor, el importador de
// canciones enteras y la creacion de una dificultad a partir de un .json.
#pragma once

#include "../fml_core/Chart.hpp"

#include <functional>
#include <cctype>
#include <string>
#include <vector>

namespace fml {

struct ChartReference {
    std::string role;         // "stage", "bf", "dad", "gf"
    std::string name;         // lo que pide el chart
    bool        present = false;
    // El JSON de Psych de ese personaje, si esta al lado del chart. Es lo que
    // permite ofrecer «traerlo de paso» en vez de mandar a otra ventana.
    std::string sourceJson;
    bool        bring = false;
    std::string replacement;  // usar este otro en su lugar
    std::string outcome;      // que acabo pasando, para poder decirlo
    std::string stageSongContext; // source songName for mutually exclusive stage branches
    // Que canciones dependen de esto. Una referencia se comparte entre varias
    // -el mismo escenario en tres canciones se pregunta una vez-, asi que sin
    // esta lista no hay forma de bloquear SOLO las afectadas cuando no se
    // puede traer: o se instalaba todo o no se instalaba nada.
    std::vector<std::string> neededBy;
};

// Los dos motores escriben el mismo nombre de otra manera. Psych trae
// `schoolEvil` y `mallEvil`; Codename los tiene como `school-evil` y
// `mall-evil` (`assets/data/stages/`). Sin cruzarlos, el importador pide traer
// algo que YA esta en el proyecto, y si no puede traerlo bloquea la cancion.
//
// Es una regla de FORMA, no una tabla de nombres: se prueba el nombre tal cual,
// su version con guiones y su version en camello. Un nombre nuevo que ningun
// motor conozca funciona igual, y no hay excepciones por mod (DESIGN 55).
inline std::vector<std::string> crossEngineNames(const std::string& name) {
    std::vector<std::string> out{name};
    auto add = [&](const std::string& candidate) {
        if (candidate.empty() || candidate == name) return;
        for (const std::string& seen : out) if (seen == candidate) return;
        out.push_back(candidate);
    };

    std::string kebab;               // schoolEvil -> school-evil
    for (std::size_t i = 0; i < name.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (std::isupper(c) && i > 0 && name[i - 1] != '-' && name[i - 1] != '_')
            kebab += '-';
        kebab += static_cast<char>(std::tolower(c));
    }
    add(kebab);

    std::string camel;               // school-evil -> schoolEvil
    bool upper = false;
    for (const char c : name) {
        if (c == '-' || c == '_') { upper = true; continue; }
        camel += upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c)))
                       : c;
        upper = false;
    }
    add(camel);
    return out;
}

struct ChartReferenceHost {
    std::function<std::vector<std::string>()> stageIds;
    std::function<std::vector<std::string>()> characterIds;
    std::string engineAssets; // optional source library selected in the importer
    // Donde esta la definicion de `name` (rol "stage" o personaje) cuando no
    // esta en la carpeta del motor: lo que el importador encontro por nombre.
    // Vacio o ausente = solo las carpetas del motor.
    std::function<std::string(const std::string& role, const std::string& name)> locate;
    // Trae un personaje de Psych desde su JSON. Devuelve false y el motivo.
    std::function<bool(const std::string& jsonPath, std::string& report, std::string& importedId)>
        bringPsychCharacter;
    // Y el escenario, desde el suyo. Antes esto no existia y por eso de un
    // stage que falta solo se podia decir «pon otro en su lugar»: el que la
    // cancion usaba de verdad se quedaba en el mod de origen.
    std::function<bool(const std::string& jsonPath, std::string& report, std::string& importedId)>
        bringPsychStage;
};

// De quien es la composicion cuando entra un chart de fuera.
//
// Es una decision distinta de «falta algo»: aqui los personajes y el escenario
// existen, pero NO son los que la cancion tiene puestos ahora. Aplicar el chart
// tal cual cambia el reparto sin avisar; conservarlo tal cual deja un chart
// pidiendo lo que la cancion no usa. Las dos cosas son legitimas segun lo que
// estes haciendo, asi que se pregunta.
enum class ChartCompositionChoice {
    FromChart = 0,       // los del chart importado
    CharactersOnly = 1,  // sus personajes, tu escenario
    KeepCurrent = 2,     // los de ahora; el chart se reescribe para pedirlos
};

struct ChartComposition {
    std::string player1, player2, gfVersion, stage;
    bool valid = false;
};

ChartComposition compositionOf(const UniversalChart& chart);

// Dibuja la eleccion. Devuelve true si cambio, para poder recalcular lo que
// falta sobre la composicion nueva.
bool drawChartComposition(const UniversalChart& incoming,
                          const ChartComposition& current,
                          ChartCompositionChoice& choice);

// Deja el chart con la composicion elegida. Se llama ANTES de mirar que falta:
// conservando la de ahora puede no faltar ya nada.
void applyChartComposition(UniversalChart& chart, const ChartComposition& current,
                           ChartCompositionChoice choice);

// Que nombra el chart y que de eso existe ya. `sourcePath` es de donde vino el
// chart: con el se busca el personaje que falta en el mismo mod.
std::vector<ChartReference> collectChartReferences(const UniversalChart& chart,
                                                   const std::string& sourcePath,
                                                   const ChartReferenceHost& host);

// La tabla de decisiones. Devuelve cuantas referencias siguen sin resolver.
int drawChartReferences(std::vector<ChartReference>& references,
                        const ChartReferenceHost& host);

// Trae lo marcado y sustituye lo demas, sobre el chart. Se llama ANTES de que
// el chart entre a ningun sitio: ni un momento apuntando a lo que no esta.
void applyChartReferences(std::vector<ChartReference>& references,
                          UniversalChart& chart, const ChartReferenceHost& host);

// Una linea con lo que se decidio, para el estado de la ventana.
std::string chartReferenceOutcomes(const std::vector<ChartReference>& references);

}  // namespace fml
