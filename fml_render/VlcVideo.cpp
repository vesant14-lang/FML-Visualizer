#include "VlcVideo.hpp"

#include "../fml_runtime/LibraryDependencies.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <set>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fml {
namespace fs = std::filesystem;

#ifdef _WIN32
namespace {
struct libvlc_instance_t;
struct libvlc_media_t;
struct libvlc_media_player_t;
using libvlc_time_t = long long;
using VideoLock = void* (*)(void*, void**);
using VideoUnlock = void (*)(void*, void*, void* const*);
using VideoDisplay = void (*)(void*, void*);
using VideoSetup = unsigned (*)(void**, char*, unsigned*, unsigned*, unsigned*, unsigned*);
using VideoCleanup = void (*)(void*);

struct VlcApi {
    libvlc_instance_t* (*create)(int, const char* const*) = nullptr;
    void (*release)(libvlc_instance_t*) = nullptr;
    const char* (*errmsg)() = nullptr;
    libvlc_media_t* (*mediaNewPath)(libvlc_instance_t*, const char*) = nullptr;
    void (*mediaRelease)(libvlc_media_t*) = nullptr;
    void (*mediaAddOption)(libvlc_media_t*, const char*) = nullptr;
    libvlc_media_player_t* (*playerNewFromMedia)(libvlc_media_t*) = nullptr;
    void (*playerRelease)(libvlc_media_player_t*) = nullptr;
    int (*playerPlay)(libvlc_media_player_t*) = nullptr;
    void (*playerPause)(libvlc_media_player_t*, int) = nullptr;
    void (*playerStop)(libvlc_media_player_t*) = nullptr;
    int (*playerState)(libvlc_media_player_t*) = nullptr;
    void (*playerSetTime)(libvlc_media_player_t*, libvlc_time_t) = nullptr;
    libvlc_time_t (*playerGetTime)(libvlc_media_player_t*) = nullptr;
    libvlc_time_t (*playerGetLength)(libvlc_media_player_t*) = nullptr;
    void (*videoCallbacks)(libvlc_media_player_t*, VideoLock, VideoUnlock,
                           VideoDisplay, void*) = nullptr;
    void (*videoFormatCallbacks)(libvlc_media_player_t*, VideoSetup,
                                 VideoCleanup) = nullptr;
};

template <typename T>
bool symbol(HMODULE module, T& output, const char* name) {
    output = reinterpret_cast<T>(GetProcAddress(module, name));
    return output != nullptr;
}
}  // namespace
#endif

struct VlcVideoBackend::Impl {
    fs::path provider;
    std::string error;
#ifdef _WIN32
    HMODULE module = nullptr;
    VlcApi api;
    libvlc_instance_t* instance = nullptr;

    struct Player {
        std::string id;
        fs::path path;
        std::vector<std::string> options;
        libvlc_media_t* media = nullptr;
        libvlc_media_player_t* player = nullptr;
        // Cual es este reproductor. Quien guarde estado sobre el puede saber
        // si sigue siendo el mismo o si se destruyo y se creo otro.
        std::uint64_t generation = 0;
        // DOS BUFERES. VLC decodifica en `back` sin ningun mutex -es el unico
        // que escribe ahi-, y en `display` se intercambian bajo el mutex. La
        // interfaz copia siempre `front`. Antes habia un solo bufer y el
        // mutex se tomaba desde `lock` hasta `unlock`: mientras la interfaz
        // copiaba, el decodificador esperaba, y al reves.
        mutable std::mutex frameMutex;
        std::vector<unsigned char> front;
        std::vector<unsigned char> back;
        int width = 0;
        int height = 0;
        std::atomic<std::uint64_t> frameSerial{0};
        std::atomic<std::uint64_t> formatSerial{0};
        std::uint64_t reportedFormat = 0;
        // El registro runtime conserva la ultima accion del frame. Un script
        // puede emitir play() y, en update(), resume() antes de que el proceso
        // principal observe el objeto. `resume` debe poder iniciar esa instancia
        // nueva; despues vuelve a significar solamente quitar pausa.
        bool started = false;
        bool endedReported = false;
        bool errorReported = false;
        Impl* owner = nullptr;
    };
    std::map<std::string, std::unique_ptr<Player>> players;
    std::uint64_t generations = 0;
    // Tope de cuadro. 2048 de lado largo deja intacto el 1080p y parte el 4K.
    int maxWidth = 2048;
    int maxHeight = 2048;

    // `setup`, `lockFrame`, `unlockFrame` y `displayFrame` los llama VLC desde
    // SU hilo de salida de video, siempre en ese orden y nunca a la vez. La
    // unica concurrencia real es con `copyFrame`, desde la interfaz, y por
    // eso el mutex solo protege lo que ella lee: `front` y el tamano.
    static unsigned setup(void** opaque, char* chroma, unsigned* width,
                          unsigned* height, unsigned* pitches, unsigned* lines) {
        if (!opaque || !*opaque || !chroma || !width || !height ||
            !pitches || !lines) return 0;
        auto* player = static_cast<Player*>(*opaque);
        if (*width == 0 || *height == 0 || *width > 16384 || *height > 16384)
            return 0;
        // El callback puede PEDIR otro tamano y VLC escala al decodificar. Es
        // la unica forma barata de no pagar el 4K entero por cuadro.
        const int maxW = player->owner ? player->owner->maxWidth : 2048;
        const int maxH = player->owner ? player->owner->maxHeight : 2048;
        if (static_cast<int>(*width) > maxW || static_cast<int>(*height) > maxH) {
            const double scale = std::min(
                static_cast<double>(maxW) / static_cast<double>(*width),
                static_cast<double>(maxH) / static_cast<double>(*height));
            *width = std::max(2u, static_cast<unsigned>(*width * scale) & ~1u);
            *height = std::max(2u, static_cast<unsigned>(*height * scale) & ~1u);
        }
        const std::uint64_t bytes = static_cast<std::uint64_t>(*width) *
                                    static_cast<std::uint64_t>(*height) * 4u;
        if (bytes > 1024ull * 1024ull * 1024ull) return 0;
        std::lock_guard<std::mutex> lock(player->frameMutex);
        std::memcpy(chroma, "RV32", 4);
        pitches[0] = *width * 4u;
        lines[0] = *height;
        player->width = static_cast<int>(*width);
        player->height = static_cast<int>(*height);
        player->front.assign(static_cast<std::size_t>(bytes), 0);
        player->back.assign(static_cast<std::size_t>(bytes), 0);
        player->formatSerial.fetch_add(1, std::memory_order_release);
        return 1;
    }
    static void cleanup(void*) {}
    static void* lockFrame(void* opaque, void** planes) {
        auto* player = static_cast<Player*>(opaque);
        if (!player || !planes) return nullptr;
        planes[0] = player->back.empty() ? nullptr : player->back.data();
        return nullptr;
    }
    static void unlockFrame(void*, void*, void* const*) {}
    // AQUI es cuando el cuadro toca. `unlock` es cuando termina de
    // decodificarse, que puede ser antes de tiempo; VLC llama a `display` en
    // el instante de presentacion, y un cuadro que descarta por llegar tarde
    // no pasa por aqui, que es exactamente lo que se quiere.
    static void displayFrame(void* opaque, void*) {
        auto* player = static_cast<Player*>(opaque);
        if (!player) return;
        std::lock_guard<std::mutex> lock(player->frameMutex);
        std::swap(player->front, player->back);
        player->frameSerial.fetch_add(1, std::memory_order_release);
    }

    void releasePlayer(Player& player) {
        if (player.player) {
            api.playerStop(player.player);
            api.playerRelease(player.player);
            player.player = nullptr;
        }
        if (player.media) {
            api.mediaRelease(player.media);
            player.media = nullptr;
        }
    }
    std::string apiError(const std::string& fallback) const {
        if (api.errmsg) {
            const char* message = api.errmsg();
            if (message && *message) return message;
        }
        return fallback;
    }
#endif
};

VlcVideoBackend::VlcVideoBackend() : m_impl(std::make_unique<Impl>()) {}
VlcVideoBackend::~VlcVideoBackend() { shutdown(); }

bool VlcVideoBackend::initialize(const fs::path& providerRoot, std::string& error) {
    shutdown();
    error.clear();
    m_impl->provider = providerRoot;
    const NativeProviderProbe probe = probeLibVlcProvider(providerRoot);
    if (!probe.valid) {
        error = probe.problems.empty() ? "invalid libVLC provider" : probe.problems.front();
        m_impl->error = error;
        return false;
    }
#ifdef _WIN32
    m_impl->module = LoadLibraryExW(probe.primaryDll.wstring().c_str(), nullptr,
                                    LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m_impl->module) {
        error = "LoadLibraryEx(libvlc.dll) failed with Win32 " +
                std::to_string(GetLastError());
        m_impl->error = error;
        return false;
    }
    VlcApi& api = m_impl->api;
    bool ok = true;
    ok &= symbol(m_impl->module, api.create, "libvlc_new");
    ok &= symbol(m_impl->module, api.release, "libvlc_release");
    ok &= symbol(m_impl->module, api.errmsg, "libvlc_errmsg");
    ok &= symbol(m_impl->module, api.mediaNewPath, "libvlc_media_new_path");
    ok &= symbol(m_impl->module, api.mediaRelease, "libvlc_media_release");
    ok &= symbol(m_impl->module, api.mediaAddOption, "libvlc_media_add_option");
    ok &= symbol(m_impl->module, api.playerNewFromMedia,
                 "libvlc_media_player_new_from_media");
    ok &= symbol(m_impl->module, api.playerRelease, "libvlc_media_player_release");
    ok &= symbol(m_impl->module, api.playerPlay, "libvlc_media_player_play");
    ok &= symbol(m_impl->module, api.playerPause, "libvlc_media_player_set_pause");
    ok &= symbol(m_impl->module, api.playerStop, "libvlc_media_player_stop");
    ok &= symbol(m_impl->module, api.playerState, "libvlc_media_player_get_state");
    ok &= symbol(m_impl->module, api.playerSetTime, "libvlc_media_player_set_time");
    ok &= symbol(m_impl->module, api.playerGetTime, "libvlc_media_player_get_time");
    ok &= symbol(m_impl->module, api.playerGetLength,
                 "libvlc_media_player_get_length");
    ok &= symbol(m_impl->module, api.videoCallbacks, "libvlc_video_set_callbacks");
    ok &= symbol(m_impl->module, api.videoFormatCallbacks,
                 "libvlc_video_set_format_callbacks");
    if (!ok) {
        error = "libvlc.dll does not expose the VLC 3 callback API required by FML";
        m_impl->error = error;
        shutdown();
        m_impl->error = error;
        return false;
    }
    // VLC 3 descubre `plugins/` junto a libvlc.dll cuando el modulo se carga
    // con LOAD_WITH_ALTERED_SEARCH_PATH. `--plugin-path` fue retirado por VLC
    // y solo generaba una advertencia en cada instancia de video.
    const char* args[] = {"--quiet", "--no-video-title-show"};
    m_impl->instance = api.create(2, args);
    if (!m_impl->instance) {
        error = m_impl->apiError("libvlc_new failed");
        m_impl->error = error;
        shutdown();
        m_impl->error = error;
        return false;
    }
    return true;
#else
    error = "the libVLC preview adapter is currently implemented for Windows";
    m_impl->error = error;
    return false;
#endif
}

void VlcVideoBackend::shutdown() {
#ifdef _WIN32
    if (!m_impl) return;
    for (auto& entry : m_impl->players) m_impl->releasePlayer(*entry.second);
    m_impl->players.clear();
    if (m_impl->instance) {
        m_impl->api.release(m_impl->instance);
        m_impl->instance = nullptr;
    }
    if (m_impl->module) {
        FreeLibrary(m_impl->module);
        m_impl->module = nullptr;
    }
    m_impl->api = VlcApi{};
#endif
}

bool VlcVideoBackend::available() const {
#ifdef _WIN32
    return m_impl && m_impl->instance != nullptr;
#else
    return false;
#endif
}
const fs::path& VlcVideoBackend::providerRoot() const { return m_impl->provider; }
const std::string& VlcVideoBackend::lastError() const { return m_impl->error; }

bool VlcVideoBackend::load(const std::string& objectId, const fs::path& mediaPath,
                           const std::vector<std::string>& options,
                           std::string& error) {
    error.clear();
#ifdef _WIN32
    if (!available()) {
        error = m_impl->error.empty() ? "libVLC is unavailable" : m_impl->error;
        return false;
    }
    auto existing = m_impl->players.find(objectId);
    if (existing != m_impl->players.end() &&
        existing->second->path.lexically_normal() == mediaPath.lexically_normal() &&
        existing->second->options == options) return true;
    if (existing != m_impl->players.end()) {
        m_impl->releasePlayer(*existing->second);
        m_impl->players.erase(existing);
    }
    auto player = std::make_unique<Impl::Player>();
    player->id = objectId;
    player->path = mediaPath;
    player->options = options;
    player->owner = m_impl.get();
    player->generation = ++m_impl->generations;
    const std::string path = mediaPath.u8string();
    player->media = m_impl->api.mediaNewPath(m_impl->instance, path.c_str());
    if (!player->media) {
        error = m_impl->apiError("libvlc_media_new_path failed");
        return false;
    }
    for (const std::string& option : options)
        if (!option.empty()) m_impl->api.mediaAddOption(player->media, option.c_str());
    player->player = m_impl->api.playerNewFromMedia(player->media);
    if (!player->player) {
        error = m_impl->apiError("libvlc_media_player_new_from_media failed");
        m_impl->releasePlayer(*player);
        return false;
    }
    m_impl->api.videoCallbacks(player->player, Impl::lockFrame, Impl::unlockFrame,
                               Impl::displayFrame, player.get());
    m_impl->api.videoFormatCallbacks(player->player, Impl::setup, Impl::cleanup);
    m_impl->players[objectId] = std::move(player);
    return true;
#else
    (void)objectId; (void)mediaPath; (void)options;
    error = "libVLC is unavailable";
    return false;
#endif
}

bool VlcVideoBackend::control(const std::string& objectId,
                              const std::string& action, std::string& error) {
    error.clear();
#ifdef _WIN32
    const auto found = m_impl->players.find(objectId);
    if (found == m_impl->players.end()) { error = "video object is not loaded"; return false; }
    Impl::Player& player = *found->second;
    if (action == "play") {
        player.endedReported = false;
        player.errorReported = false;
        m_impl->api.playerSetTime(player.player, 0);
        if (m_impl->api.playerPlay(player.player) != 0) {
            error = m_impl->apiError("libvlc_media_player_play failed");
            return false;
        }
        player.started = true;
    } else if (action == "resume") {
        player.endedReported = false;
        if (!player.started) {
            if (m_impl->api.playerPlay(player.player) != 0) {
                error = m_impl->apiError("libvlc_media_player_play failed while resuming");
                return false;
            }
            player.started = true;
        } else {
            m_impl->api.playerPause(player.player, 0);
        }
    } else if (action == "pause") {
        m_impl->api.playerPause(player.player, 1);
    } else if (action == "stop") {
        m_impl->api.playerStop(player.player);
        player.started = false;
    } else {
        error = "unknown video action: " + action;
        return false;
    }
    return true;
#else
    (void)objectId; (void)action;
    error = "libVLC is unavailable";
    return false;
#endif
}

bool VlcVideoBackend::seek(const std::string& objectId, double positionMs,
                           std::string& error) {
    error.clear();
#ifdef _WIN32
    const auto found = m_impl->players.find(objectId);
    if (found == m_impl->players.end()) {
        error = "video object is not loaded";
        return false;
    }
    Impl::Player& player = *found->second;
    const auto milliseconds = static_cast<libvlc_time_t>(
        std::max(0.0, positionMs));
    m_impl->api.playerSetTime(player.player, milliseconds);
    player.endedReported = false;
    return true;
#else
    (void)objectId; (void)positionMs;
    error = "libVLC is unavailable";
    return false;
#endif
}

double VlcVideoBackend::durationMs(const std::string& objectId) const {
#ifdef _WIN32
    const auto found = m_impl->players.find(objectId);
    if (found == m_impl->players.end() || !m_impl->api.playerGetLength)
        return -1.0;
    return static_cast<double>(m_impl->api.playerGetLength(found->second->player));
#else
    (void)objectId;
    return -1.0;
#endif
}

VideoPlayerView VlcVideoBackend::view(const std::string& objectId) const {
    VideoPlayerView out;
#ifdef _WIN32
    const auto found = m_impl->players.find(objectId);
    if (found == m_impl->players.end() || !found->second->player) return out;
    const Impl::Player& player = *found->second;
    out.loaded = true;
    out.generation = player.generation;
    out.state = m_impl->api.playerState ? m_impl->api.playerState(player.player) : 0;
    out.formatReady = player.formatSerial.load(std::memory_order_acquire) > 0;
    out.hasFrame = player.frameSerial.load(std::memory_order_acquire) > 0;
    // Sin reproduccion activa VLC devuelve -1, y eso es informacion: significa
    // que una busqueda mandada ahora se perderia.
    if (m_impl->api.playerGetTime && (out.state == 3 || out.state == 4 ||
                                      out.state == 2))
        out.positionMs = static_cast<double>(m_impl->api.playerGetTime(player.player));
    if (m_impl->api.playerGetLength) {
        const libvlc_time_t length = m_impl->api.playerGetLength(player.player);
        if (length > 0) out.durationMs = static_cast<double>(length);
    }
    {
        std::lock_guard<std::mutex> lock(player.frameMutex);
        out.width = player.width;
        out.height = player.height;
    }
#else
    (void)objectId;
#endif
    return out;
}

void VlcVideoBackend::setMaximumFrameSize(int width, int height) {
#ifdef _WIN32
    if (width > 0) m_impl->maxWidth = width;
    if (height > 0) m_impl->maxHeight = height;
#else
    (void)width; (void)height;
#endif
}

void VlcVideoBackend::remove(const std::string& objectId) {
#ifdef _WIN32
    const auto found = m_impl->players.find(objectId);
    if (found == m_impl->players.end()) return;
    m_impl->releasePlayer(*found->second);
    m_impl->players.erase(found);
#else
    (void)objectId;
#endif
}

void VlcVideoBackend::retainOnly(const std::vector<std::string>& objectIds) {
#ifdef _WIN32
    const std::set<std::string> keep(objectIds.begin(), objectIds.end());
    for (auto it = m_impl->players.begin(); it != m_impl->players.end();) {
        if (keep.count(it->first)) { ++it; continue; }
        m_impl->releasePlayer(*it->second);
        it = m_impl->players.erase(it);
    }
#else
    (void)objectIds;
#endif
}

std::vector<VideoBackendEvent> VlcVideoBackend::pollEvents() {
    std::vector<VideoBackendEvent> events;
#ifdef _WIN32
    if (!available()) return events;
    for (auto& entry : m_impl->players) {
        Impl::Player& player = *entry.second;
        const std::uint64_t format = player.formatSerial.load(std::memory_order_acquire);
        if (format > player.reportedFormat) {
            player.reportedFormat = format;
            std::lock_guard<std::mutex> lock(player.frameMutex);
            events.push_back({VideoBackendEvent::Kind::FormatReady, player.id,
                              player.width, player.height, {}});
        }
        const int state = m_impl->api.playerState(player.player);
        // libvlc_state_t: Ended=6, Error=7. Un flanco por play().
        if (state == 6 && !player.endedReported) {
            player.endedReported = true;
            events.push_back({VideoBackendEvent::Kind::Ended, player.id, 0, 0, {}});
        } else if (state == 7 && !player.errorReported) {
            player.errorReported = true;
            events.push_back({VideoBackendEvent::Kind::Error, player.id, 0, 0,
                              m_impl->apiError("libVLC playback error")});
        }
    }
#endif
    return events;
}

bool VlcVideoBackend::copyFrame(const std::string& objectId,
                                std::uint64_t afterSerial,
                                DecodedVideoFrame& frame) const {
#ifdef _WIN32
    const auto found = m_impl->players.find(objectId);
    if (found == m_impl->players.end()) return false;
    const Impl::Player& player = *found->second;
    const std::uint64_t serial = player.frameSerial.load(std::memory_order_acquire);
    if (serial == 0 || serial <= afterSerial) return false;
    std::lock_guard<std::mutex> lock(player.frameMutex);
    if (player.width <= 0 || player.height <= 0 || player.front.empty()) return false;
    frame.width = player.width;
    frame.height = player.height;
    frame.serial = player.frameSerial.load(std::memory_order_relaxed);
    frame.bgra = player.front;
    // RV32's fourth byte is padding, not an alpha channel.
    for(std::size_t i=3;i<frame.bgra.size();i+=4) frame.bgra[i]=255;
    return true;
#else
    (void)objectId; (void)afterSerial; (void)frame;
    return false;
#endif
}

}  // namespace fml
