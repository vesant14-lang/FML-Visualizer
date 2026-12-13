// fml_core - resultado inmutable de resolver una seleccion de cancion.
//
// El indice conserva todos los candidatos. ResolvedSong, en cambio, describe
// una partida concreta: cancion + variante + dificultad, con cada ruta y cada
// fallback explicados. El runtime solo debe consumir este modelo.
#pragma once

#include "Chart.hpp"
#include "Model.hpp"

#include <map>
#include <string>
#include <vector>

namespace fml {

struct SongSelectionKey {
    std::string songId;
    std::string variant;
    std::string difficulty;
};

struct EffectiveSongMetadata {
    std::string name;
    std::string displayName;
    float       bpm = 100.0f;
    double         beatsPerMeasure = 4;
    int         stepsPerBeat = 4;
    std::string icon = "face";
    std::string color = "#9271FD";
    bool        coopAllowed = false;
    bool        opponentModeAllowed = false;
    bool        needsVoices = true;
    std::string instSuffix;
    std::string vocalsSuffix;
    std::vector<std::string> difficulties;
    std::vector<std::string> variants;

    // Procedencia por nombre de campo. Los defaults apuntan al EngineProfile;
    // un override inline apunta al chart y no al meta que quedo debajo.
    std::map<std::string, SourceOrigin> origins;
};

enum class AudioStemRole { Instrumental, CommonVocals, StrumlineVocals, SoundEffect };
enum class AudioStemState { Resolved, MissingRequired, MissingOptional, Duplicate, Disabled };

inline const char* toString(AudioStemRole role) {
    switch (role) {
        case AudioStemRole::Instrumental:   return "instrumental";
        case AudioStemRole::CommonVocals:   return "common-vocals";
        case AudioStemRole::StrumlineVocals:return "strumline-vocals";
        case AudioStemRole::SoundEffect:    return "sound-effect";
    }
    return "unknown";
}

inline const char* toString(AudioStemState state) {
    switch (state) {
        case AudioStemState::Resolved:        return "resolved";
        case AudioStemState::MissingRequired: return "missing-required";
        case AudioStemState::MissingOptional: return "missing-optional";
        case AudioStemState::Duplicate:       return "duplicate";
        case AudioStemState::Disabled:        return "disabled";
    }
    return "unknown";
}

struct AudioCandidate {
    std::string virtualPath;
    bool        exists = false;
    SourceOrigin source;
};

struct AudioStem {
    std::string id;
    AudioStemRole role = AudioStemRole::Instrumental;
    AudioStemState state = AudioStemState::MissingOptional;
    int         strumLine = -1;
    std::string suffix;
    std::string difficulty;
    bool        required = false;
    std::vector<AudioCandidate> candidates;
    std::string selectedVirtualPath;
    std::string selectedRealPath;
    std::string duplicateOf;
};

struct AudioManifest {
    std::vector<AudioStem> stems;
    // Lista unica y ordenada que se entrega al mezclador. Dos roles pueden
    // resolver al mismo recurso, pero ese recurso nunca se reproduce dos veces.
    std::vector<std::string> playbackVirtualPaths;
    std::vector<std::string> playbackRealPaths;
    bool sampleLocked = true;
};

struct ResolvedSong {
    SongSelectionKey key;
    EffectiveSongMetadata metadata;
    UniversalChart chart;
    SourceOrigin chartOrigin;
    SourceOrigin eventsOrigin;
    AudioManifest audio;
    std::vector<std::string> scriptIds;
};

}  // namespace fml
