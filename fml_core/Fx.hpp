// fml_core - Modelo universal de efectos.
//
// Igual que UniversalChart, este documento no pertenece a un motor concreto.
// Los adaptadores proyectan eventos/XML/scripts conocidos a estas estructuras y
// los exportadores deciden si pueden volver a escribir eventos nativos, XML o
// si necesitan el runtime de FML. La UI nunca mantiene una segunda copia de los
// eventos originales: FxSourceRef conserva el enlace con su fuente.
#pragma once

#include "Chart.hpp"
#include "Diagnostics.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace fml {

enum class FxTimeUnit { Milliseconds, Beat, Step };

struct FxTimeRef {
    FxTimeUnit unit  = FxTimeUnit::Milliseconds;
    double     value = 0.0;

    static FxTimeRef milliseconds(double value) { return {FxTimeUnit::Milliseconds, value}; }
    static FxTimeRef beats(double value)        { return {FxTimeUnit::Beat, value}; }
    static FxTimeRef steps(double value)        { return {FxTimeUnit::Step, value}; }

    double toMilliseconds(const TimeMap& map) const;
    double toBeat(const TimeMap& map) const;
    // Para duraciones, beat/step son deltas desde el inicio, no posiciones
    // absolutas en la cancion. Respeta cambios de BPM dentro del intervalo.
    double durationMilliseconds(double startMs, const TimeMap& map) const;
};

enum class FxPrimitive {
    Impulse,       // flash, shake, zoom aditivo, reproducir animacion
    Property,      // estado o propiedad que puede tener interpolacion
    Procedural,    // wave/tipsy/expresion evaluada continuamente
};

enum class FxCategory {
    Camera,
    Hud,
    Strums,
    Shader,
    Gameplay,
    Character,
    Timing,
    Other,
};

enum class FxTargetKind {
    Camera,
    Game,
    StrumLine,
    Character,
    StageObject,
    Shader,
    Modifier,
    Gameplay,
    Timing,
    Unknown,
};

struct FxTargetRef {
    FxTargetKind kind = FxTargetKind::Unknown;
    // Identidad estable dentro del tipo: game/hud/other, indice de strumline,
    // id de instancia shader, nombre del objeto, etc.
    std::string id;
};

enum class FxPreviewSupport {
    // Ejecutado por la preview declarativa de FML. No implica que Codename ni
    // un shader HScript real hayan producido esos pixeles.
    Declarative,
    Approximate,
    DetectedOnly,
};

enum class FxSourceFormat {
    NativeChart,
    LegacyChart,
    LegacyEvents,
    FmlFx,
    Unknown,
};

struct FxSourceRef {
    FxSourceFormat format = FxSourceFormat::Unknown;
    std::string    path;
    // Posicion estable mientras no cambie el documento fuente. Para eventos de
    // chart es el indice exacto en UniversalChart::events.
    int            itemIndex = -1;
    int            ordinal   = -1;
    bool           global    = false;
};

enum class FxValueType { Bool, Int, Float, String, Color, Vec2, Unknown };

struct FxValue {
    FxValueType type = FxValueType::Unknown;
    // Literal original. Puede ser JSON, XML o una expresion segun source.format.
    // Nunca se normaliza implicitamente para no perder tipos ni precision.
    std::string raw;
};

struct FxParameter {
    std::string name;
    FxValue     value;
};

struct FxTransition {
    bool        enabled = false;
    FxTimeRef   duration;
    std::string ease = "linear";
};

enum class FxInstanceKind { Shader, Modifier, Other };

struct FxKeyframe {
    FxTimeRef    at;
    FxValue      value;
    // La interpolacion sale de esta clave hacia la siguiente. Esto evita la
    // ambiguedad de guardar un ease sin saber a que segmento pertenece.
    FxTransition out;
    FxSourceRef  source;
    // Endpoint derivado de start + duration. No es otra instruccion del archivo
    // y por eso no debe contarse como una colision de autoria.
    bool         syntheticEndpoint = false;
};

struct FxPropertyTrack {
    std::string             id;
    FxTargetRef             target;
    std::string             property;
    FxValueType             valueType = FxValueType::Unknown;
    std::vector<FxKeyframe> keys;
};

struct FxEffectInstance {
    std::string id;        // mirror#1, mirror#2: no usar solo el nombre del asset
    FxInstanceKind kind = FxInstanceKind::Shader;
    std::string asset;
    FxTargetRef target;
    int         order = 0;
    bool        enabled = true;
    std::vector<FxParameter> parameters;
    FxSourceRef source;
};

struct FxEffectAttachment {
    std::string instanceId;
    FxTargetRef target;
    int         order = 0; // orden dentro del target; cambia el resultado visual
    FxSourceRef source;
};

struct FxProceduralClip {
    std::string              id;
    std::string              preset;      // wave, tipsy, expression...
    FxTargetRef              target;
    FxTimeRef                start;
    FxTimeRef                end;
    std::string              expression;  // se analizara con AST; nunca eval libre
    std::vector<FxParameter> parameters;
    FxSourceRef              source;
};

// Un evento puntual o un cambio de estado importado. Los eventos del chart se
// proyectan aqui; NO se copian a otro archivo al guardar.
struct FxCue {
    std::string              id;
    std::string              action;
    FxPrimitive             primitive = FxPrimitive::Impulse;
    FxCategory              category  = FxCategory::Other;
    FxTargetRef             target;
    FxTimeRef               at;
    bool                    hasDuration = false;
    FxTimeRef               duration;
    std::string             ease;
    FxPreviewSupport        preview = FxPreviewSupport::DetectedOnly;
    std::string             previewReason;
    std::vector<FxParameter> parameters;
    FxSourceRef             source;
};

struct FxIssue {
    Severity    severity = Severity::Warning;
    std::string code;
    std::string message;
    std::string itemId;
};

struct FxDocument {
    int         version = 1;
    std::string songId;
    std::string difficulty;
    bool        noteModchart = false;

    std::vector<FxEffectInstance> instances;
    std::vector<FxEffectAttachment> attachments;
    std::vector<FxPropertyTrack>  tracks;
    std::vector<FxProceduralClip> procedural;
    std::vector<FxCue>            cues;
    std::vector<FxIssue>          issues;

    size_t previewCount(FxPreviewSupport support) const;
};

const char* toString(FxTimeUnit value);
const char* toString(FxPrimitive value);
const char* toString(FxCategory value);
const char* toString(FxTargetKind value);
const char* toString(FxPreviewSupport value);
const char* toString(FxSourceFormat value);
const char* toString(FxValueType value);
const char* toString(FxInstanceKind value);

// Valida datos comunes sin conocer el motor. No descarta elementos: devuelve
// problemas que la UI y Mod Doctor pueden mostrar.
std::vector<FxIssue> validateFxDocument(const FxDocument& document,
                                        const TimeMap* map = nullptr);

}  // namespace fml
