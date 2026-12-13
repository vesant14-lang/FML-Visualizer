// fml_app — Presencia en Discord.
//
// Publica en el perfil de Discord que FML esta abierto y en que. No autentica
// nada: Rich Presence va por un named pipe local y el Application ID es
// publico por diseno (no hay client secret, ni redirect URI, ni bot).
//
// Tres decisiones que NO son las del motor de referencia:
//
//   1. Apagado por defecto. Esto emite a todo el que vea tu perfil, y el nombre
//      de un mod inedito y sus canciones se filtran solos. Codename asume el
//      nivel maximo; aqui se elige.
//   2. Un script del mod no puede tocarlo. El motor expone
//      `DiscordPresenceUpdateEvent` para que los scripts cambien la presencia;
//      dejar que un `.hx` descargado escriba texto arbitrario en el perfil del
//      usuario es justo lo que el host aislado existe para impedir.
//   3. Nada de esto ocurre en el hilo del frame. Discord limita a una
//      actualizacion cada ~15 s, asi que el envio vive en un worker y que
//      Discord no este abierto es un no-op silencioso, nunca una espera.
#pragma once

#include <memory>
#include <string>

namespace fml {

// Cuanto se publica. Cada nivel incluye al anterior.
enum class PresenceLevel {
    Off = 0,        // nada
    AppOnly,        // "Funkin' Mod Lab" y poco mas
    Activity,       // + en que parte de la app se esta
    Full            // + cancion, dificultad y variante
};

const char* toString(PresenceLevel level);
PresenceLevel presenceLevelFromString(const std::string& value);

// Lo que la aplicacion quiere contar. Quien lo rellena no sabe nada del
// transporte: entrega un estado y se olvida.
struct PresenceState {
    // "Chart Editor", "Song Lab", "Stage Lab"... Vacio = solo la aplicacion.
    std::string activity;
    // "Ruckus (voiid)" — cancion, dificultad y variante ya compuestas.
    std::string detail;
    // Nombre del mod, para el texto de la imagen. Solo se publica en Full.
    std::string modName;
};

class DiscordPresence {
public:
    DiscordPresence();
    ~DiscordPresence();

    DiscordPresence(const DiscordPresence&) = delete;
    DiscordPresence& operator=(const DiscordPresence&) = delete;

    // Lee el nivel guardado en `%APPDATA%\FunkinModLab\settings.json`. Si no
    // hay archivo o no hay clave, queda en Off.
    void loadSettings();
    void saveSettings() const;

    PresenceLevel level() const;
    void setLevel(PresenceLevel level);

    // Ensenar tambien el proyecto/mod en el que se trabaja. Va aparte del
    // nivel porque es el dato mas delicado: el nombre de un mod inedito es
    // justo lo que no conviene publicar por descuido. Apagado por defecto, y
    // sin efecto con el nivel en Off.
    bool showProject() const;
    void setShowProject(bool show);

    // Idempotente y barata: si el estado publicado no cambia, no manda nada.
    // Se puede llamar cada frame sin pensarlo.
    void publish(const PresenceState& state);

    // Cierra el pipe y para el worker. El destructor la llama.
    void shutdown();

    // Para la interfaz: si hay conexion viva con el cliente de Discord.
    bool connected() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace fml
