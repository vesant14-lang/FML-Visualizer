// Estado de gameplay para la preview. No dibuja ni reproduce audio: convierte
// tiempo/inputs en eventos modificables por scripts y solo despues los aplica.
#pragma once

#include "../fml_core/Chart.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fml {

enum class PreviewGameplayMode {
    AutoPerfect,
    TargetAccuracy,
    Manual
};

enum class PreviewJudgement {
    None,
    Sick,
    Good,
    Bad,
    Shit,
    Miss
};

enum class PreviewNotePhase {
    Pending,
    AwaitingResolution,
    Holding,
    Completed,
    Missed,
    Cancelled
};

enum class PreviewGameplayEventKind {
    PlayerHit,
    OpponentHit,
    PlayerMiss,
    SustainBreak
};

const char* toString(PreviewGameplayMode mode);
const char* toString(PreviewJudgement judgement);
const char* previewRankForAccuracy(double accuracy, bool hasJudgements = true);

struct PreviewGameplayConfig {
    PreviewGameplayMode mode = PreviewGameplayMode::AutoPerfect;
    // TargetAccuracy genera una secuencia determinista de Sick/Good/Bad/Shit/Miss.
    double targetAccuracy = 1.0;
    double missRate = 0.0;
    std::uint32_t randomSeed = 0xF17F2026u;
    // Dustin, por ejemplo, usa hitWindow *= 0.7.
    double hitWindowScale = 1.0;
    double maxHealth = 2.0;
    double initialHealth = 1.0;
    bool sustainsAsOneNote = true;
};

struct PreviewGameplayEvent {
    std::uint64_t eventId = 0;
    PreviewGameplayEventKind kind = PreviewGameplayEventKind::PlayerHit;
    std::size_t noteIndex = 0;
    int strumLine = -1;
    int lane = 0;
    int direction = 0;
    double resolvedAtMs = 0.0;
    double timingOffsetMs = 0.0;
    PreviewJudgement judgement = PreviewJudgement::None;
    std::string ratingName;

    // Defaults de RatingManager/NoteMissEvent. El adaptador de scripts puede
    // mutarlos antes de llamar commit(), igual que en Codename.
    int scoreDelta = 0;
    double accuracyContribution = 0.0;
    bool countForAccuracy = false;
    double healthDelta = 0.0;
    int missesDelta = 0;
    bool incrementCombo = false;
    bool resetCombo = false;
    bool showRating = false;
    bool showCombo = false;
    std::string animationSuffix;

    // Codename genera una Note por cada tramo de una sustain y llama
    // onNoteHit/playSingAnim para cada una. Estos eventos son transitorios: no
    // vuelven a sumar score, combo, accuracy ni el contador de notas cabeza.
    bool sustainTick = false;
    int sustainPiece = -1;
    double sustainOffsetMs = 0.0;
    double sustainChunkMs = 0.0;

    bool cancelled = false;
    bool deleteNoteWhenCancelled = false;
    bool continueSustain = true;
};

struct PreviewNoteState {
    PreviewNotePhase phase = PreviewNotePhase::Pending;
    PreviewNotePhase phaseBeforeResolution = PreviewNotePhase::Pending;
    PreviewJudgement judgement = PreviewJudgement::None;
    double resolvedAtMs = 0.0;
    std::uint64_t pendingEventId = 0;
    int nextSustainPiece = 0;
    double nextSustainOffsetMs = 0.0;
};

struct PreviewGameplayStats {
    long long score = 0;
    int combo = 0;
    int maxCombo = 0;
    int misses = 0;
    int playerHits = 0;
    int opponentHits = 0;
    double accuracyNumerator = 0.0;
    int accuracyDenominator = 0;
    double health = 1.0;
    double maxHealth = 2.0;

    double accuracy() const;
    const char* rank() const;
};

// Ultimo judgement de jugador reconstruido por seek. No se vuelve a emitir al
// runtime; solo permite recrear el popup si el instante buscado aun cae dentro
// de su vida visual normal.
struct PreviewRatingSnapshot {
    PreviewGameplayEvent event;
    int combo = 0;
};

class PreviewGameplayState {
public:
    void reset(const UniversalChart& chart,
               const PreviewGameplayConfig& config = PreviewGameplayConfig{});
    // Reconstruye el resultado sin emitir animaciones/eventos transitorios. Es
    // la ruta usada por seek y evita que arrastrar la timeline dispare miles de hits.
    void seek(const UniversalChart& chart, double songPositionMs);
    // Avanza y deja eventos pendientes. El caller puede pasarlos por HScript y
    // debe terminar cada uno con commit().
    void advance(const UniversalChart& chart, double songPositionMs);

    bool pressLane(const UniversalChart& chart, int strumLine, int lane,
                   double songPositionMs);
    bool releaseLane(const UniversalChart& chart, int strumLine, int lane,
                     double songPositionMs);
    bool forceNextPlayerOutcome(const UniversalChart& chart, double songPositionMs,
                                PreviewJudgement judgement);

    std::vector<PreviewGameplayEvent> takeEvents();
    bool commit(const UniversalChart& chart, const PreviewGameplayEvent& event);

    const PreviewGameplayConfig& config() const { return m_config; }
    const PreviewGameplayStats& stats() const { return m_stats; }
    const std::optional<PreviewRatingSnapshot>& seekRating() const {
        return m_seekRating;
    }
    const PreviewNoteState* noteState(std::size_t noteIndex) const;
    bool headVisible(std::size_t noteIndex) const;
    bool sustainVisible(std::size_t noteIndex) const;
    bool sustainBeingHeld(std::size_t noteIndex) const;
    double positionMs() const { return m_positionMs; }
    double maxHitWindowMs() const;

private:
    PreviewGameplayEvent hitEvent(const UniversalChart& chart, std::size_t noteIndex,
                                  PreviewJudgement judgement, double resolvedAtMs,
                                  double timingOffsetMs) const;
    PreviewGameplayEvent missEvent(const UniversalChart& chart, std::size_t noteIndex,
                                   PreviewGameplayEventKind kind,
                                   double resolvedAtMs) const;
    void prepareEvent(PreviewGameplayEvent& event);
    void queueEvent(PreviewGameplayEvent event);
    void resolveImmediately(const UniversalChart& chart, PreviewGameplayEvent event);
    PreviewJudgement judgementForOffset(double offsetMs) const;
    PreviewJudgement plannedJudgement(std::size_t noteIndex) const;
    double plannedOffset(std::size_t noteIndex, PreviewJudgement judgement) const;
    bool chartSustain(const UniversalChart& chart, std::size_t noteIndex) const;
    double chartStepMs(const UniversalChart& chart) const;
    void queueDueSustainTicks(const UniversalChart& chart, std::size_t noteIndex,
                              double songPositionMs, bool emitEvents);

    PreviewGameplayConfig m_config;
    PreviewGameplayStats m_stats;
    std::vector<PreviewNoteState> m_notes;
    std::vector<PreviewGameplayEvent> m_events;
    std::optional<PreviewRatingSnapshot> m_seekRating;
    std::uint64_t m_nextEventId = 1;
    double m_positionMs = 0.0;
    bool m_havePosition = false;
};

}  // namespace fml
