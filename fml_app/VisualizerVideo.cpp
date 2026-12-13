#include "Visualizer.hpp"
#include "VisualizerVideoRuntime.hpp"
#include "UiText.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../fml_core/Diagnostics.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
namespace fml {
namespace fs=std::filesystem;
void VisualizerEditor::drawVideoProxyInspector(Layer& layer) {
    if(!m_video)return;
    auto& cache=m_video->proxies;cache.poll();
    if(cache.store.root.empty() && !m_storageRoot.empty())cache.store.root=m_storageRoot/"preview-proxies-v1";
    ImGui::SeparatorText(uiText("Video proxy"));
    int readers=int(m_video->readers.limit);
    if(ImGui::SliderInt(uiText("Shared video readers"),&readers,1,32))m_video->readers.limit=size_t(readers);
    ImGui::TextDisabled("%s: %zu / %zu",uiText("Video reader pool"),m_video->readers.slots.size(),m_video->readers.limit);
    ImGui::Checkbox(uiText("Use available proxies"),&cache.enabled);
    ImGui::Checkbox(uiText("Keep proxies between sessions"),&cache.persistent);
    int gib=int(cache.store.budgetBytes/(1024ull*1024*1024));
    if(ImGui::SliderInt(uiText("Proxy disk budget (GiB)"),&gib,1,32))cache.store.budgetBytes=uintmax_t(gib)*1024*1024*1024;
    if(ImGui::Button(uiText("Inspect proxy disk usage")))cache.problem=std::to_string(cache.store.bytes()/1048576)+" MiB";
    if(!cache.busy() && ImGui::Button(uiText("Clear persistent proxies"))){cache.store.prune(0,true);cache.records.clear();cache.status="Persistent proxies cleared; locked files may remain.";}
    ImGui::TextWrapped("%s",uiText(cache.status.c_str()));
    if(!cache.problem.empty())ImGui::TextWrapped("%s",cache.problem.c_str());
    ImGui::TextDisabled("%s",uiText(cache.find(layer.source)?"This clip uses its proxy for preview.":"This clip uses the original video."));
    ImGui::TextWrapped("%s",uiText("Proxies are reduced-resolution opaque previews. Audio and export use originals. Validated copies can persist in app data, within the disk budget. Generation uses two low-priority CPU threads."));
    if(cache.busy()) {
        if(ImGui::Button(uiText("Cancel proxy generation")))cache.cancel();
    } else if(ImGui::Button(uiText("Generate video proxy"))) {
        wchar_t executable[MAX_PATH]{};GetModuleFileNameW(nullptr,executable,MAX_PATH);
        const auto bundled=fs::path(executable).parent_path()/"tools"/"ffmpeg.exe";
        std::error_code ec;
        const auto info=probeFfmpeg(fs::is_regular_file(bundled,ec)?bundled.u8string():std::string{});
        if(info.present)cache.start(layer.source,info.path);
        else cache.status="FFmpeg is required to generate proxies.";
    }
}
VideoSyncCommands decideVideoSync(VideoSyncMemory& memory, const VideoSyncInput& in) {
    VideoSyncCommands cmd;
    const VideoPlayerView& player = in.player;
    if (!player.loaded) return cmd;

    // R1. REPRODUCTOR NUEVO. Todo lo recordado era de otro: se tira. Antes las
    // banderas vivian en la capa y sobrevivian al reproductor, asi que un
    // clip al que volvias despues de dejarlo atras nunca recibia `play`.
    if (memory.generation != player.generation) {
        memory = VideoSyncMemory{};
        memory.generation = player.generation;
    }

    // Lo que se quiere. Un clip que no esta en pantalla se precarga: abierto
    // y aparcado en su primer cuadro, para que cuando toque no haya que abrir.
    const double want = in.active ? std::max(0.0, in.localMs) : 0.0;
    const bool wantPlaying = in.transportPlaying && in.active && !in.exporting;

    // R7 (fin). En `Ended` no responde nada: ni la busqueda ni la pausa. Si
    // el instante pedido esta dentro del medio, se arranca otra vez -y la
    // busqueda pendiente lo lleva a su sitio-. Acotado por reloj de pared:
    // un archivo que termina nada mas abrirse no puede meter esto en un bucle.
    if (player.state == 6) {
        const bool inside = player.durationMs <= 0.0 || want < player.durationMs - 50.0;
        if (inside && in.wallMs - memory.lastRestartWallMs >= 400.0) {
            memory.lastRestartWallMs = in.wallMs;
            memory.playSent = false;
            cmd.why = "restart after end";
        } else {
            return cmd;
        }
    }

    // R2. ARRANCAR. Un reproductor sin `play` no decodifica nada, asi que se
    // arranca aunque el transporte este parado; la pausa llega despues (R4),
    // cuando VLC diga que de verdad reproduce.
    if (!memory.playSent) {
        cmd.play = true;
        memory.playSent = true;
        memory.pendingSeekMs = want > 0.5 ? want : -1.0;
        memory.lastLocalMs = want;
        memory.pauseRequests = memory.resumeRequests = 0;
        if (cmd.why.empty()) cmd.why = "play";
        return cmd;
    }
    if (player.state == 7) {
        cmd.why = "error";
        return cmd;
    }

    const bool playerPlaying = player.state == 3;
    const bool playerPaused = player.state == 4;

    // R4. PAUSA FIABLE. `set_pause(1)` durante la apertura no es fiable: hay
    // MP4 que siguen hasta el final aunque se insista (VideoPreview.cpp:338).
    // Se compara lo que se quiere con lo que VLC DICE que hace, y solo cuando
    // dice `Playing` se pausa. Y no se insiste cada cuadro: tres veces y se
    // espera a que cambie de estado.
    if (playerPlaying && !wantPlaying && memory.pauseRequests < 3) {
        cmd.pause = true;
        ++memory.pauseRequests;
        memory.resumeRequests = 0;
    } else if (playerPaused && wantPlaying && memory.resumeRequests < 3) {
        cmd.resume = true;
        ++memory.resumeRequests;
        memory.pauseRequests = 0;
    }
    if (playerPaused && !wantPlaying) memory.pauseRequests = 0;
    if (playerPlaying && wantPlaying) memory.resumeRequests = 0;

    // R5. DISCONTINUIDAD. El instante pedido salto: busqueda pendiente.
    // Exportando cada cuadro se pide expresamente, sea cual sea el salto.
    if (in.active) {
        const double delta = want - memory.lastLocalMs;
        const bool jump = memory.lastLocalMs < 0.0 || delta < -1.0 ||
                          std::abs(delta) > (wantPlaying ? 240.0 : 8.0);
        if (in.exporting || jump) memory.pendingSeekMs = want;
    }
    memory.lastLocalMs = want;

    // R6. DERIVA. Reproduciendo, cada 250 ms de pared se compara el reloj de
    // VLC con el pedido. Antes no se leia el reloj de VLC: cualquier desfase
    // real -una busqueda perdida, un tiron de disco- era permanente.
    if (wantPlaying && playerPlaying && player.positionMs >= 0.0 &&
        memory.pendingSeekMs < 0.0 &&
        in.wallMs - memory.lastDriftCheckWallMs >= 250.0) {
        memory.lastDriftCheckWallMs = in.wallMs;
        if (std::abs(player.positionMs - want) > 120.0) {
            memory.pendingSeekMs = want;
            cmd.why = "drift";
        }
    }

    // R3. LA BUSQUEDA SOLO CUANDO NO SE PIERDE. Durante la apertura se
    // descarta; sin formato tambien. Se guarda y se manda cuando VLC este en
    // `Playing` o `Paused` con el formato ya dicho. Y mas alla del final del
    // medio no se busca: «set_time mas alla del final no produce EOF de forma
    // consistente entre contenedores» (VideoPreview.cpp:269).
    if (memory.pendingSeekMs >= 0.0 && player.formatReady &&
        (playerPlaying || playerPaused)) {
        if (player.durationMs > 0.0 && memory.pendingSeekMs >= player.durationMs - 1.0) {
            memory.pendingSeekMs = -1.0;
            if (cmd.why.empty()) cmd.why = "past end";
        } else {
            cmd.seekMs = memory.pendingSeekMs;
            memory.pendingSeekMs = -1.0;
            // Justo despues de saltar el reloj de VLC tarda en reflejarlo:
            // medir la deriva ahi seria volver a saltar por nada.
            memory.lastDriftCheckWallMs = in.wallMs + 300.0;
        }
    }
    return cmd;
}

void VisualizerEditor::syncVideoLayers(VisualizerHost& host) {
    // Mientras se exporta manda el reloj de la exportacion. Si esta rutina
    // siguiera al cabezal a la vez, las dos se estarian peleando por el mismo
    // reproductor y el fotograma escrito seria el que ganara la carrera.
    if (m_export.running) return;
    syncVideoLayersAt(host, cutPreviewActive(host)?m_cutAudition.at:(host.positionMs ? host.positionMs() : 0.0),
                      host.playing && host.playing(), false);
}

bool VisualizerEditor::syncVideoLayersAt(VisualizerHost& host, double timeline,
                                         bool playing, bool waitForFrame) {
    if (!m_video || !host.renderer) return !waitForFrame;
    m_video->proxies.poll();
    if (host.videoProviderRoot != m_video->root) {
        m_video->backend.shutdown();
        m_video->root = host.videoProviderRoot;
        m_video->error.clear();
        if (!m_video->root.empty())
            m_video->backend.initialize(m_video->root, m_video->error);
        for (Layer& layer : m_layers) layer.videoSync = VideoSyncMemory{};
    }
    // Un cuadro mas grande que lo que se va a componer es coste puro: VLC
    // escala al decodificar si se le pide. El tope es el mayor de lienzo y
    // exportacion, que es lo mas grande que un cuadro puede llegar a verse.
    m_video->backend.setMaximumFrameSize(
        std::max({m_canvasWidth, m_export.width, 1920}),
        std::max({m_canvasHeight, m_export.height, 1080}));
    const double wallMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    // Cuanto antes se abre el medio. Lo que tarda un video en arrancar no es
    // decodificar, es ABRIRLO -demux, formato, primer fotograma-, y hacerlo
    // justo en el instante en que el clip aparece es el peor momento posible.
    const double preloadMs = 1500.0;
    auto note = [&](const char* code, const std::string& message, const Layer& layer) {
        if (host.sink) host.sink->info(code, message, layer.source);
    };
    std::vector<std::string> alive;
    m_video->readers.beginTick();
    std::vector<Layer*> scheduled;for(auto& l:m_layers)if(l.type==LayerType::Video)scheduled.push_back(&l);
    const auto serviced=[&](int id){const auto i=m_video->native.find(id);return i==m_video->native.end()?uint64_t(0):i->second.serviced;};
    std::stable_sort(scheduled.begin(),scheduled.end(),[&](const auto* a,const auto* b){
        const bool activeA=a->visible&&timeline>=a->startMs&&timeline<a->endMs,activeB=b->visible&&timeline>=b->startMs&&timeline<b->endMs;
        return activeA!=activeB?activeA:serviced(a->id)<serviced(b->id);
    });
    for (Layer* pointer : scheduled) {
        Layer& layer=*pointer;
        if (layer.type != LayerType::Video) continue;
        const std::string id = "visualizer-" + std::to_string(layer.id);
        const std::string decodeSource=m_video->proxies.sourceFor(layer.source,waitForFrame || m_export.running);
        auto previous = m_video->native.find(layer.id);
        if (previous != m_video->native.end() && previous->second.source != decodeSource) {
            // Invalidate BEFORE the old duration/reachability can skip this clip.
            // In particular, VLC must not keep the old filename's player/frame.
            m_video->backend.remove(id);
            if (!layer.videoTexture.empty()) host.renderer->removeDynamicFrame(layer.videoTexture);
            m_video->native.erase(previous);
            layer.videoFrameReady = false; layer.videoFrameSerial = 0;
            layer.videoSync = VideoSyncMemory{};
            layer.videoDurationMs = 0;
            layer.naturalWidth = layer.naturalHeight = 0;
        }
        auto& native = m_video->native[layer.id];
        native.source = decodeSource;
        if (layer.source.empty()) { layer.videoFrameReady = false; continue; }
        const bool active = layer.visible && timeline >= layer.startMs &&
                            timeline < layer.endMs;
        // OJO CON EL NOMBRE: `near` es una macro heredada de <windows.h>.
        const bool reachable = layer.visible &&
                               timeline >= layer.startMs - preloadMs &&
                               timeline < layer.endMs;
        if (!reachable) {
            layer.videoFrameReady = false;
            native.lastRequestMs = -1;
            continue;
        }
        if (layer.videoTexture.empty())
            layer.videoTexture = "fml-visualizer-video://" + std::to_string(layer.id);
        const double wanted=layer.videoTime.enabled&&layer.videoDurationMs<=0?0:videoSourceTime(layer,std::max(double(layer.startMs),timeline));
        auto* shared=m_video->readers.acquire(decodeSource,wanted,waitForFrame);
        if(!shared) {
            const bool covered=wanted>=native.presentFrom&&wanted<native.presentTo;
            const bool lag=playing&&wanted>=native.presentTo&&wanted-native.presentTo<250;
            layer.videoFrameReady=native.presentFrom>=0&&(covered||lag)&&host.renderer->dynamicFrameReady(layer.videoTexture);
            continue;
        }
        native.serviced=m_video->readers.tick;
        auto* decoder=shared->decoder.get();
        if(layer.videoTime.enabled && layer.videoDurationMs<=0) {
            // Learn the media bounds before wrapping/clamping a first request
            // at a late timeline position. Never publish this probe as output.
            native.lastWallMs=wallMs; // Keep the asynchronous probe alive between UI ticks.
            auto& probe=shared->frame;std::string problem;decoder->request(0);
            const bool ready=waitForFrame ? decoder->frameAt(0,probe,problem):decoder->latestIfChanged(probe,shared->revision,problem);
            if(!ready || probe.durationMs<=0) {
                layer.videoFrameReady=false;
                if(!problem.empty())m_status=problem;
                if(waitForFrame && active){m_export.error="Video: "+layer.name+" — "+problem;return false;}
                continue;
            }
            layer.videoDurationMs=probe.durationMs;
        }
        const double local=videoSourceTime(layer,std::max(double(layer.startMs),timeline));
        if (local<0) {
            layer.videoFrameReady = false;
            native.lastRequestMs = -1;
            continue;
        }
        if(local!=shared->wanted) {
            shared=m_video->readers.acquire(decodeSource,local,waitForFrame);
            if(!shared){layer.videoFrameReady=false;continue;}
            decoder=shared->decoder.get();
        }
        TimelineVideoFrame& exact=shared->frame;
        std::string nativeError;
        const double requestMs=local;
        const double elapsed=std::max(0.0,wallMs-native.lastWallMs);
        const bool discontinuity = native.lastRequestMs < 0 || requestMs < native.lastRequestMs ||
            ((!playing || waitForFrame) && requestMs != native.lastRequestMs) ||
            requestMs-native.lastRequestMs > std::max(100.0,elapsed+80.0);
        native.lastWallMs=wallMs;native.lastRequestMs=requestMs;
        decoder->request(requestMs,discontinuity && shared->lastRequest!=requestMs);
        shared->lastRequest=requestMs;
        const bool nativeGot = waitForFrame && active
            ? (exact.covers(requestMs) || decoder->frameAt(requestMs, exact, nativeError))
            : decoder->latestIfChanged(exact,shared->revision,nativeError);
        if (nativeGot) {
            // latest() only publishes this seek generation. It need not catch
            // the moving playhead exactly to recover from decoder latency.
            const bool usable = exact.usableAt(requestMs, !waitForFrame && playing && active);
            layer.videoFrameReady = usable;
            native.presentFrom=exact.fromMs;native.presentTo=exact.toMs;
            if (usable && (native.uploadedMs != exact.fromMs ||
                          !host.renderer->dynamicFrameReady(layer.videoTexture))) {
                layer.videoFrameReady = host.renderer->uploadDynamicFrame(layer.videoTexture,
                    exact.bgra.data(), exact.width, exact.height);
                if (layer.videoFrameReady) native.uploadedMs = exact.fromMs;
            }
            layer.naturalWidth = static_cast<float>(exact.width);
            layer.naturalHeight = static_cast<float>(exact.height);
            if(decodeSource!=layer.source)if(const auto* proxy=m_video->proxies.find(layer.source)) {
                layer.naturalWidth=float(proxy->width);layer.naturalHeight=float(proxy->height);
            }
            if (exact.durationMs > 0 && layer.videoDurationMs <= 0) {
                layer.videoDurationMs = exact.durationMs;
                const float ownEnd = layer.startMs + static_cast<float>(exact.durationMs) -
                                     std::max(0.0f, layer.audioSourceMs);
                if (!layer.videoTime.enabled && layer.endMs >= static_cast<float>(m_durationMs)-1 && ownEnd < layer.endMs) {
                    layer.endMs = std::max(layer.startMs, ownEnd); markDirty();
                }
            }
            if (waitForFrame && active && !layer.videoFrameReady) {
                m_export.error = std::string(uiText("Could not upload the video frame: ")) + layer.name;
                return false;
            }
            continue;
        }
        if (waitForFrame) {
            if (!active) continue;
            m_export.error = "Video '" + layer.name + "' " + uiText("at") + " " + std::to_string(requestMs) +
                " ms: " + nativeError + uiText(". A stale frame was not exported.");
            return false;
        }
        // Opening/seeking is asynchronous, never run a second playback clock
        // while the native reader is still preparing its frame.
        if (!decoder->unavailable(&nativeError)) {
            layer.videoFrameReady = false;
            if (!nativeError.empty()) m_status = nativeError;
            continue;
        }
        if(layer.videoTime.enabled) {
            layer.videoFrameReady=false;m_status=uiText("Time remapping needs the precise native decoder; compatibility playback is not used.");continue;
        }
        if (!m_video->backend.available()) {
            layer.videoFrameReady = false; m_status = nativeError; continue;
        }
        // A terminal open failure survives new requests. Keep the same VLC
        // player alive on every tick instead of depending on request timing.
        alive.push_back(id);
        std::string error;
        // Sin audio en VLC. Su sonido salia por el sistema con su propio
        // reloj, no llegaba a la exportacion y sonaba aunque el cabezal
        // estuviera parado. El audio del video entra por la mezcla del
        // documento, como cualquier otra pista.
        if (!m_video->backend.load(id, fs::u8path(layer.source), {":no-audio"}, error)) {
            m_status = std::string(uiText("Video unavailable")) + ": " + error;
            continue;
        }
        VideoSyncInput in;
        in.player = m_video->backend.view(id);
        in.localMs = local;
        in.wallMs = wallMs;
        in.transportPlaying = playing;
        in.active = active;
        in.exporting = false; // VLC is only the compatibility preview above.
        const bool freshPlayer = layer.videoSync.generation != in.player.generation;
        if (freshPlayer) {
            layer.videoFrameSerial = 0;
            layer.videoFrameReady = false;
        }
        const VideoSyncCommands cmd = decideVideoSync(layer.videoSync, in);
        if (freshPlayer) note("FML-VIDEO-201", "video abierto", layer);
        if (cmd.play) m_video->backend.control(id, "play", error);
        if (cmd.pause) m_video->backend.control(id, "pause", error);
        if (cmd.resume) m_video->backend.control(id, "resume", error);
        if (cmd.seekMs >= 0.0) m_video->backend.seek(id, cmd.seekMs, error);
        if (cmd.why == "drift")
            note("FML-VIDEO-204", "deriva corregida: VLC en " +
                 std::to_string(static_cast<int>(in.player.positionMs)) + " ms, pedido " +
                 std::to_string(static_cast<int>(in.localMs)) + " ms", layer);
        else if (cmd.why == "restart after end")
            note("FML-VIDEO-205", "video terminado, se vuelve a arrancar", layer);
        else if (cmd.why == "error")
            note("FML-VIDEO-206", "libVLC en estado de error", layer);
        // La duracion, en cuanto VLC la dice. El clip nacio hasta el final del
        // documento porque entonces no se sabia; ahora se recorta a lo que
        // dura el medio, y solo si nadie lo habia recortado ya.
        if (in.player.formatReady && !layer.videoSync.formatSeen) {
            layer.videoSync.formatSeen = true;
            note("FML-VIDEO-202", "formato " + std::to_string(in.player.width) + "x" +
                 std::to_string(in.player.height) + ", " +
                 std::to_string(static_cast<int>(in.player.durationMs)) + " ms", layer);
        }
        if (in.player.durationMs > 1.0 && layer.videoDurationMs <= 0.0) {
            layer.videoDurationMs = in.player.durationMs;
            const float ownEnd = layer.startMs + static_cast<float>(layer.videoDurationMs);
            if (layer.endMs >= static_cast<float>(m_durationMs) - 1.0f && ownEnd < layer.endMs) {
                layer.endMs = ownEnd;
                markDirty();
            }
        }
        DecodedVideoFrame frame;
        bool got = m_video->backend.copyFrame(id, layer.videoFrameSerial, frame);
        if (got && host.renderer->uploadDynamicFrame(
                layer.videoTexture, frame.bgra.data(), frame.width, frame.height)) {
            layer.videoFrameSerial = frame.serial;
            layer.videoFrameReady = true;
            layer.naturalWidth = static_cast<float>(frame.width);
            layer.naturalHeight = static_cast<float>(frame.height);
            if (!layer.videoSync.firstFrameSeen) {
                layer.videoSync.firstFrameSeen = true;
                note("FML-VIDEO-203", "primer cuadro en pantalla", layer);
            }
        }
    }
    m_video->backend.retainOnly(alive);
    for (auto it = m_video->native.begin(); it != m_video->native.end();) {
        const bool exists = std::any_of(m_layers.begin(), m_layers.end(),
            [&](const Layer& l) { return l.id == it->first && l.type == LayerType::Video; });
        if (!exists) it = m_video->native.erase(it);
        else {
            // Release idle decoding resources, but remember the filename so a
            // later replacement invalidates old duration and texture metadata.
            if (wallMs - it->second.lastWallMs > 3000) {
                it->second.uploadedMs = it->second.lastRequestMs = -1;
            }
            ++it;
        }
    }
    // Los eventos se consumen aqui para que no se acumulen; lo que deciden
    // -fin, error- ya se lee del estado en `view`.
    (void)m_video->backend.pollEvents();
    m_video->readers.trim();
    return true;
}


} // namespace fml
