// Editing must use exactly the selection resolved by playback, including
// inline metadata and arbitrary per-strumline vocal suffixes. No song IDs or
// difficulty labels have special meanings here.
#pragma once
#include "CodenameSongAuthor.hpp"
#include "../fml_core/ResolvedSong.hpp"

namespace fml {
// Captured before a file dialog/drop. The complete selection must survive
// asynchronous UI and a failed import retained in the tray.
struct DifficultyAudioEditTarget {
    std::string projectRoot;
    SongSelectionKey selection;
    std::string stemId;
    std::string destination;
};

inline std::string difficultyAudioStemForRole(const ResolvedSong& selection, AudioRole role) {
    if (role == AudioRole::Instrumental) return "inst";
    if (role == AudioRole::Voices) return "voices";
    const int side = role == AudioRole::VoicesPlayer ? 1 : 0;
    std::string result, target;
    for (const auto& stem : selection.audio.stems) {
        if (stem.strumLine < 0 || stem.strumLine >= static_cast<int>(selection.chart.strumLines.size()) ||
            selection.chart.strumLines[stem.strumLine].type != side || stem.candidates.empty()) continue;
        if (!target.empty() && target != stem.candidates.front().virtualPath) return {}; // needs an explicit lane selection
        result = stem.id; target = stem.candidates.front().virtualPath;
    }
    return result;
}

inline AudioImportPlan planDifficultyAudioImport(const Vfs& vfs,
        const ResolvedSong& selection, const std::string& stemId,
        const std::filesystem::path& source) {
    AudioImportPlan rejected;
    auto component = [](const std::string& s) {
        return !s.empty() && s != "." && s != ".." &&
            s.find_first_of("/\\:\r\n") == std::string::npos;
    };
    if (!component(selection.key.songId) || !component(selection.key.difficulty)) {
        rejected.reason = "cancion o dificultad no valida para asignar audio";
        return rejected;
    }
    for (const auto& stem : selection.audio.stems) {
        if (stem.id != stemId) continue;
        if (stem.suffix.find_first_of("/\\:\r\n") != std::string::npos || stem.candidates.empty()) break;
        SongMeta meta;
        meta.instSuffix = meta.vocalsSuffix = stem.suffix;
        auto plan = planAudioImport(vfs, selection.key.songId, meta,
            stem.role == AudioStemRole::Instrumental ? AudioRole::Instrumental : AudioRole::Voices,
            source, selection.key.difficulty);
        // The first candidate is the difficulty-specific override, NOT the
        // shared fallback currently playing. Editing a fallback must not change
        // the audio of every other difficulty using it.
        if (plan.accepted && plan.destVirtual != stem.candidates.front().virtualPath) {
            plan.accepted = false;
            plan.reason = "el destino no coincide con el que carga el motor";
        }
        return plan;
    }
    rejected.reason = "la pista ya no existe en esta seleccion; vuelve a abrir Audio";
    return rejected;
}
inline AudioImportPlan planCapturedDifficultyAudioImport(const Vfs& vfs,
        const ResolvedSong& resolved, const DifficultyAudioEditTarget& target,
        const std::string& projectRoot, const std::filesystem::path& source) {
    AudioImportPlan rejected;
    if (projectRoot != target.projectRoot ||
        resolved.key.songId != target.selection.songId ||
        resolved.key.variant != target.selection.variant ||
        resolved.key.difficulty != target.selection.difficulty) {
        rejected.reason = "The audio selection changed. Choose the destination again.";
        return rejected;
    }
    auto plan = planDifficultyAudioImport(vfs, resolved, target.stemId, source);
    if (plan.accepted && (target.destination.empty() || plan.destVirtual != target.destination)) {
        plan.accepted = false;
        plan.reason = "The audio destination changed. Choose the destination again.";
    }
    return plan;
}
} // namespace fml
