// fml_io — Identificacion de archivos de audio por CONTENIDO.
//
// Por que no basta con mirar la extension: renombrar `cancion.mp3` a
// `Inst.ogg` es lo primero que hace todo el mundo, y el motor no se queja al
// copiarlo — se queja al reproducirlo, en mitad de la semana, con un error que
// no menciona el archivo. Aqui se caza antes de tocar el disco.
//
// Este modulo NO decide que formatos acepta el motor: eso es politica del
// adaptador (Codename quiere .ogg, y .wav le vale). Aqui solo se dice que ES el
// archivo. La separacion es la de DESIGN §3.2.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace fml {

enum class AudioContainer {
    Unknown,
    OggVorbis,
    OggOpus,     // contenedor Ogg pero codec Opus: el motor NO lo reproduce
    Wav,
    Mp3,
    Flac,
    M4a,
};

const char* toString(AudioContainer c);

struct AudioProbe {
    AudioContainer container = AudioContainer::Unknown;

    // Lo que decia el nombre, en minusculas y sin punto ("ogg", "mp3", ...).
    std::string declaredExtension;
    // false = la extension miente sobre el contenido.
    bool        extensionMatches = false;

    int           channels   = 0;   // 0 = no se pudo leer la cabecera
    int           sampleRate = 0;
    std::uintmax_t sizeBytes = 0;

    bool        readable = false;   // se pudo abrir y leer
    std::string error;              // motivo si `readable` es false
};

// Lee solo los primeros KB. No decodifica.
AudioProbe probeAudioFile(const std::filesystem::path& file);

// Igual, sobre bytes ya en memoria (para arrastrar y soltar desde otra fuente).
AudioProbe probeAudioBytes(const void* data, size_t size,
                           const std::string& declaredExtension);

}  // namespace fml
