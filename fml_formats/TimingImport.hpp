// fml_formats — Lo que ya sabe tu DAW y FML te hacia teclear otra vez.
//
// Dos importaciones pequenas que quitan trabajo repetido, no dos formatos que
// FML tenga que "soportar":
//
//   * ETIQUETAS. Quien chartea una cancion ya marco en su editor de audio
//     donde entra el drop y donde cambia el verso. Volver a buscar esos puntos
//     a oido dentro de FML es hacer dos veces el mismo trabajo, y peor la
//     segunda. Audacity las exporta como texto plano y casi todo lo demas
//     -REAPER, Ocenaudio- exporta ese mismo formato.
//
//   * MAPA DE TEMPO. Una cancion que acelera tiene diez cambios de BPM.
//     Teclearlos a mano es lento y equivocarse en uno desincroniza TODO lo que
//     viene despues, que es de los fallos mas caros de encontrar porque el
//     principio suena bien. Ese mapa ya existe en el proyecto donde se hizo la
//     cancion, y sale entero en cualquier .mid exportado.
//
// Lo que aqui NO se hace es importar NOTAS de un MIDI. Un chart es un diseno,
// no una transcripcion: volcar las notas de la melodia da un muro injugable
// que ademas parece que funciona. El mapa de tempo si es un dato objetivo.
#pragma once

#include "../fml_core/Diagnostics.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace fml {

// Una etiqueta del editor de audio. `endMs == startMs` es una marca de punto,
// que es lo que produce Audacity al marcar sin seleccionar.
struct TimingLabel {
    double startMs = 0.0;
    double endMs = 0.0;
    std::string name;
};

// Formato de Audacity: una etiqueta por linea, campos separados por tabulador.
//
//   0.000000<TAB>12.345678<TAB>verso 1
//
// Se acepta tambien con dos campos -tiempo y nombre-, y con espacios en vez de
// tabulador, porque no todo el mundo exporta desde Audacity y el formato se ha
// copiado con variaciones. Las lineas de continuacion que Audacity escribe para
// el rango de frecuencias empiezan por `\` y se ignoran: no son etiquetas.
Result<std::vector<TimingLabel>> parseLabelTrack(const std::string& text);

// Un cambio de tempo ya convertido a tiempo real.
struct TimingTempo {
    double timeMs = 0.0;
    double bpm = 120.0;
};

struct TimingMap {
    std::vector<TimingTempo> tempos;   // ordenados; siempre al menos uno
    double beatsPerMeasure = 4;           // del primer compas declarado
    int ticksPerQuarter = 0;           // informativo
};

// Lee SOLO el mapa de tempo de un MIDI estandar. Recorre todas las pistas
// -en formato 1 el tempo suele estar en la primera, pero nada lo obliga- y
// mezcla los cambios por tick absoluto antes de convertirlos a milisegundos,
// que es la unica forma de que el tercer cambio caiga donde debe: cada tramo se
// mide con el tempo que estaba vigente.
//
// Rechaza los MIDI con division SMPTE, que no aparecen en exportaciones
// musicales, en vez de fingir que los entiende.
Result<TimingMap> parseMidiTempoMap(const std::vector<unsigned char>& bytes);

}  // namespace fml
