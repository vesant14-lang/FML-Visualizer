void VisualizerEditor::drawTimeline(VisualizerHost& host) {
    finishEditorialGesture();
    rebuildMasterWaveform();
    drawTimelineNavigation();
    ImGui::TextUnformatted(uiText("Timeline"));
    ImGui::SameLine();
    ImGui::TextDisabled("%s", uiText(
        "Events from the mod are synchronized markers and remain read-only."));
    const float rowHeight = 28.0f;
    const float rulerHeight = 26.0f;
    const float labelWidth = 170.0f;
    const float visibleWidth = std::max(300.0f, ImGui::GetContentRegionAvail().x);
    m_timelineViewWidth = std::max(120.0f, visibleWidth - labelWidth - 12.0f);
    drawTimelineOverview();
    const float pixelsPerSecond = 85.0f * m_timelineZoom;
    const float timelineWidth = std::max(1.0f,
        static_cast<float>(m_durationMs / 1000.0) * pixelsPerSecond);
    // Cada capa desplegada anade una linea por efecto, asi que la altura ya no
    // es una multiplicacion: hay que sumarla.
    const float effectRowHeight = 17.0f;
    const auto layout=timelineLayout(rowHeight,effectRowHeight);
    m_layerTreeVisible.clear();
    for(const auto& row:layout.rows) m_layerTreeVisible.push_back(m_layers[row.index].id);
    const float layersHeight=layout.height;
    const float masterEffectsHeight =
        effectsNeedLanes(m_masterTimelineExpanded, m_masterEffects.size())
            ? effectRowHeight * static_cast<float>(m_masterEffects.size()) : 0.0f;
    const float contentHeight = rulerHeight + rowHeight * 4.0f +
        masterEffectsHeight + layersHeight + 8.0f;

    ImGui::BeginChild("##visualizer-timeline-scroll", ImVec2(0.0f, 0.0f),
                      ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_HorizontalScrollbar);
    captureKeyboardArea(viz::VisualKeyArea::Timeline);
    if(m_overviewCenter>=0) {
        ImGui::SetScrollX(std::max(0.f,m_overviewCenter*.001f*85*m_timelineZoom-m_timelineViewWidth*.5f));
        m_overviewCenter=-1;
    }
    m_overviewScrollX=ImGui::GetScrollX();
    ImGui::SetNextItemAllowOverlap();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 content(std::max(visibleWidth-12,labelWidth + timelineWidth), contentHeight);
    ImGui::InvisibleButton("##timeline-surface", content,
                           ImGuiButtonFlags_MouseButtonLeft |
                           ImGuiButtonFlags_MouseButtonRight |
                           ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(origin, ImVec2(origin.x + content.x, origin.y + content.y),
                        IM_COL32(19, 22, 29, 255));
    draw->AddRectFilled(origin, ImVec2(origin.x + labelWidth, origin.y + content.y),
                        IM_COL32(27, 30, 39, 255));
    draw->AddLine(ImVec2(origin.x + labelWidth, origin.y),
                  ImVec2(origin.x + labelWidth, origin.y + content.y),
                  IM_COL32(74, 80, 96, 255));
    const auto timeX = [&](double ms) {
        return origin.x + labelWidth + static_cast<float>(
            std::clamp(ms / std::max(1.0, m_durationMs), 0.0, 1.0)) * timelineWidth;
    };
    const auto xTime = [&](float x) {
        return std::clamp(static_cast<double>(x - origin.x - labelWidth) /
                          std::max(1.0f, timelineWidth), 0.0, 1.0) * m_durationMs;
    };
    const double magnetThresholdMs = std::max(1.0,
        static_cast<double>(m_snapPixels) * m_durationMs /
        std::max(1.0f, timelineWidth));

    // La biblioteca de efectos usa el timeline entero como destino. La Y
    // decide Master o capa; la X decide el In exacto del nuevo clip.
    if (ImGui::BeginDragDropTarget()) {
        const float mediaAt=static_cast<float>(xTime(ImGui::GetIO().MousePos.x));
        if(acceptMediaDrop(mediaAt) && host.playing && host.playing() && host.togglePlay) host.togglePlay();
        if (const ImGuiPayload* dropped =
                ImGui::AcceptDragDropPayload(kEffectPayload)) {
            if (dropped->IsDelivery()) {
                const int raw = *static_cast<const int*>(dropped->Data);
                const EffectType type = static_cast<EffectType>(std::clamp(
                    raw, 0, fxLastType()));
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                int targetLayer = -2;
                float targetY = origin.y + rulerHeight + rowHeight * 3.0f;
                const float masterSpan = rowHeight + masterEffectsHeight;
                if (mouse.y >= targetY && mouse.y < targetY + masterSpan) {
                    targetLayer = -1;
                } else {
                    targetY += masterSpan;
                    for (const auto& row:layout.rows) {
                        const int index = row.index;
                        const Layer& layer = m_layers[static_cast<std::size_t>(index)];
                        if (mouse.y >= targetY+row.offset && mouse.y < targetY+row.offset+row.height) {
                            if(targetLayer==-2) targetLayer=index;
                            const float at=float(xTime(mouse.x));
                            if(at>=layer.startMs && at<layer.endMs) {targetLayer=index;break;}
                        }
                    }
                }
                if (targetLayer != -2) {
                    double requested = xTime(mouse.x);
                    if (m_snapToGrid && !ImGui::GetIO().KeyAlt)
                        requested = snapTimelineTime(requested, targetLayer,
                                                     magnetThresholdMs);
                    float start = static_cast<float>(requested);
                    const bool master = targetLayer < 0 || effectMasterOnly(type);
                    float endLimit = static_cast<float>(m_durationMs);
                    if (!master) {
                        Layer& owner = m_layers[static_cast<std::size_t>(targetLayer)];
                        start = std::clamp(start, owner.startMs,
                            std::max(owner.startMs, owner.endMs - kMinimumClipMs));
                        endLimit = owner.endMs;
                    }
                    const float beat = static_cast<float>(std::max(1.0,
                        sourceBeatLengthMs(start)));
                    (void)beat;
                    const float end = std::min(endLimit, start + kDefaultEffectMs);
                    if (master) {
                        m_selected = -1;
                        m_selectedChannel = -1;
                        m_selectedMarker = -1;
                        m_masterTimelineExpanded = true;
                        addEffectTo(m_masterEffects, type, start,
                            std::max(start + kMinimumClipMs, end));
                        if (targetLayer >= 0 && effectMasterOnly(type))
                            m_status = uiText("Post effect routed to MASTER");
                    } else {
                        selectLayer(targetLayer);
                        Layer& owner = m_layers[static_cast<std::size_t>(targetLayer)];
                        owner.timelineExpanded = true;
                        addEffectTo(owner.effects, type, start,
                            std::min(endLimit,
                                std::max(start + kMinimumClipMs, end)));
                    }
                }
            }
        }
        ImGui::EndDragDropTarget();
    }

    // Ctrl+rueda sobre el timeline: es el gesto que todo el mundo intenta
    // primero, y hasta ahora el zoom solo estaba en un slider de la barra.
    // Amplia SOBRE el cursor, no sobre el principio: ampliar y perder de vista
    // lo que estabas mirando obliga a buscarlo otra vez, que es justo el
    // trabajo que el zoom deberia ahorrar.
    if (hovered && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0.0f) {
        // Solo con Ctrl: la rueda a secas sigue desplazando el timeline, que es
        // lo que se espera de ella ahi.
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        const float wheel = ImGui::GetIO().MouseWheel;
        const double anchor = xTime(ImGui::GetIO().MousePos.x);
        const float before = m_timelineZoom;
        m_timelineZoom = std::clamp(m_timelineZoom * std::exp(wheel * 0.12f),
                                    minTimelineZoom(), 24.0f);
        if (m_timelineZoom != before) {
            const float widthNext = std::max(1.0f,
                static_cast<float>(m_durationMs / 1000.0) * 85.0f * m_timelineZoom);
            const float ratio = static_cast<float>(
                std::clamp(anchor / std::max(1.0, m_durationMs), 0.0, 1.0));
            const float contentX = labelWidth + ratio * widthNext;
            ImGui::SetScrollX(origin.x + ImGui::GetScrollX() + contentX -
                              ImGui::GetIO().MousePos.x);
        }
    }
    // La rueda a secas NO toca la horizontal. Se desplazaba el timeline de
    // lado, y eso convierte cualquier intento de bajar por la lista de capas en
    // un salto lateral que hay que deshacer: se pierde de vista el sitio en el
    // que estabas por un gesto que no pedia moverse de sitio. Lo vertical se
    // deja a ImGui, que ya sabe recorrer el contenido de su ventana.
    //
    // Para ir de lado siguen estando -y son gestos que SI dicen «horizontal»-:
    // Mayus+rueda, la rueda horizontal del raton o del trackpad, el boton del
    // medio, la herramienta mano y la barra de abajo.
    if (hovered && !ImGui::GetIO().KeyCtrl) {
        const float sideways = ImGui::GetIO().MouseWheelH +
            (ImGui::GetIO().KeyShift ? ImGui::GetIO().MouseWheel : 0.0f);
        if (sideways != 0.0f)
            ImGui::SetScrollX(ImGui::GetScrollX() - sideways * 110.0f);
    }
    // Y el boton del medio arrastra el lienzo del timeline, igual que en el
    // lienzo de composicion: el mismo gesto en los dos sitios.
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
        ImGui::SetScrollX(ImGui::GetScrollX() - ImGui::GetIO().MouseDelta.x);
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }
    if (hovered && m_tool == Tool::Hand &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
        ImGui::SetScrollX(ImGui::GetScrollX() - ImGui::GetIO().MouseDelta.x);
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        m_followPlayhead = false;
    }
    if (hovered && m_tool == Tool::Zoom &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        ImGui::GetIO().MousePos.x >= origin.x + labelWidth) {
        const double anchor = xTime(ImGui::GetIO().MousePos.x);
        const float factor = ImGui::GetIO().KeyAlt ? (1.0f / 1.35f) : 1.35f;
        m_timelineZoom = std::clamp(m_timelineZoom * factor,
                                    minTimelineZoom(), 24.0f);
        const float widthNext = std::max(1.0f,
            static_cast<float>(m_durationMs / 1000.0) * 85.0f * m_timelineZoom);
        const float ratio = static_cast<float>(
            std::clamp(anchor / std::max(1.0, m_durationMs), 0.0, 1.0));
        const float contentX = labelWidth + ratio * widthNext;
        ImGui::SetScrollX(origin.x + ImGui::GetScrollX() + contentX -
                          ImGui::GetIO().MousePos.x);
    }

    const double majorMs = m_durationMs > 600000.0 ? 60000.0
                         : m_durationMs > 180000.0 ? 30000.0 : 10000.0;
    for (double ms = 0.0; ms <= m_durationMs + 0.5; ms += majorMs) {
        const float x = timeX(ms);
        draw->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + content.y),
                      IM_COL32(55, 60, 73, 150));
        draw->AddText(ImVec2(x + 4.0f, origin.y + 5.0f),
                      IM_COL32(164, 172, 190, 255), formatTime(ms).c_str());
    }

    // El rango de exportacion se ve sobre la regla. Que trozo del documento
    // acaba en el video es una decision que hay que poder comprobar de un
    // vistazo, no abriendo el dialogo de exportacion.
    if (m_exportRangeSet) {
        const float inX = timeX(m_exportInMs);
        const float outX = timeX(m_exportOutMs);
        const ImU32 outside = IM_COL32(10, 12, 17, 190);
        draw->AddRectFilled(ImVec2(origin.x + labelWidth, origin.y),
                            ImVec2(inX, origin.y + rulerHeight), outside);
        draw->AddRectFilled(ImVec2(outX, origin.y),
                            ImVec2(origin.x + labelWidth + timelineWidth,
                                   origin.y + rulerHeight), outside);
        const ImU32 edge = IM_COL32(120, 205, 255, 235);
        draw->AddLine(ImVec2(inX, origin.y),
                      ImVec2(inX, origin.y + content.y), edge, 1.5f);
        draw->AddLine(ImVec2(outX, origin.y),
                      ImVec2(outX, origin.y + content.y), edge, 1.5f);
        draw->AddTriangleFilled(ImVec2(inX, origin.y + 1.0f),
                                ImVec2(inX + 9.0f, origin.y + 1.0f),
                                ImVec2(inX, origin.y + 10.0f), edge);
        draw->AddTriangleFilled(ImVec2(outX, origin.y + 1.0f),
                                ImVec2(outX - 9.0f, origin.y + 1.0f),
                                ImVec2(outX, origin.y + 10.0f), edge);
    }

    // La rejilla que atrae tambien se ve. Un iman invisible parece que el clip
    // se atasca; estas lineas explican exactamente a que se esta pegando.
    if (m_snapToGrid && m_snapToTimeGrid) {
        double step = 1000.0;
        if (m_timelineGrid == TimelineGrid::Frames)
            step = 1000.0 / std::max(1.0f, m_timelineFps);
        else if (m_timelineGrid != TimelineGrid::Seconds) {
            int divisions = m_timelineGrid == TimelineGrid::Beat ? 1
                          : m_timelineGrid == TimelineGrid::HalfBeat ? 2
                          : m_timelineGrid == TimelineGrid::QuarterBeat ? 4
                          : std::max(1, m_sourceStepsPerBeat);
            step = sourceBeatLengthMs(0.0) / static_cast<double>(divisions);
        }
        int stride = 1;
        while (step * stride / std::max(1.0, m_durationMs) * timelineWidth < 8.0f)
            stride *= 2;
        for (double ms = 0.0; ms <= m_durationMs + 0.5;
             ms += step * static_cast<double>(stride)) {
            const float x = timeX(ms);
            draw->AddLine(ImVec2(x, origin.y + rulerHeight),
                          ImVec2(x, origin.y + content.y),
                          IM_COL32(75, 82, 98, 68), 1.0f);
        }
    }

    // El corte se anota y se aplica al terminar el bucle: partir una capa
    // mientras se recorre la lista invalida lo que se esta leyendo. Lo mismo
    // vale para reordenar.
    struct PendingCut { int index = -1; float atMs = 0.0f; } pendingCut;
    // Lo mismo para los efectos: `layer` negativo es la fila MASTER FX.
    struct PendingEffectCut { int layer = 0; int fx = -1; float atMs = 0.0f; }
        pendingEffectCut;
    struct PendingMove { int from = -1; int to = -1; } pendingMove;
    bool contextClaimed = false;
    // Donde ha quedado cada cosa EN PANTALLA. El cuadro de seleccion no puede
    // deducir la fila dividiendo la altura entre el numero de capas: una capa
    // desplegada mide mas y daria la fila equivocada. Se anota al dibujar, que
    // es el unico momento en que la posicion real se conoce.
    struct RowSpan { int index; float top; float bottom; float a; float b; };
    std::vector<RowSpan> rowSpans;
    struct FxSpan { int layer; int fx; float top; float bottom; float a; float b; };
    std::vector<FxSpan> fxSpans;
    // La primera fila de contenido: por encima estan la regla y las bandas de
    // audio y eventos, donde arrastrar significa recorrer, no seleccionar.
    float contentTop = 0.0f;
    // El clic que corta con las tijeras del cabezal no puede ademas empezar un
    // cuadro de seleccion ni mover el cabezal.
    bool playheadScissorsUsed = false;

    float rowY = origin.y + rulerHeight;
    draw->AddText(ImVec2(origin.x + 8.0f, rowY + 6.0f),
                  IM_COL32(203, 209, 223, 255), uiText("MASTER AUDIO"));
    draw->AddRectFilled(ImVec2(origin.x + labelWidth, rowY),
                        ImVec2(origin.x + labelWidth + timelineWidth, rowY + rowHeight),
                        IM_COL32(23, 27, 35, 255));
    if (m_waveVisible && m_waveform.size() > 1) {
        const float middle = rowY + rowHeight * 0.5f;
        const float reach = rowHeight * 0.42f;
        const ImU32 strong = IM_COL32(
            static_cast<int>(m_waveColor[0] * 255.0f),
            static_cast<int>(m_waveColor[1] * 255.0f),
            static_cast<int>(m_waveColor[2] * 255.0f), 235);
        const ImU32 soft = IM_COL32(
            static_cast<int>(m_waveColor[0] * 255.0f),
            static_cast<int>(m_waveColor[1] * 255.0f),
            static_cast<int>(m_waveColor[2] * 255.0f), 120);
        const auto peakAt = [&](std::size_t index) {
            return clamp01(std::abs(m_waveform[index]) * m_waveGain) * reach;
        };
        const auto columnX = [&](std::size_t index) {
            return origin.x + labelWidth + timelineWidth *
                   static_cast<float>(index) /
                   static_cast<float>(m_waveform.size() - 1);
        };
        for (std::size_t index = 1; index < m_waveform.size(); ++index) {
            const float x0 = columnX(index - 1);
            const float x1 = columnX(index);
            const float a = peakAt(index - 1);
            const float b = peakAt(index);
            switch (m_waveStyle) {
                case WaveStyle::Mirror:
                    draw->AddLine(ImVec2(x0, middle - a), ImVec2(x1, middle - b),
                                  strong, 1.0f);
                    draw->AddLine(ImVec2(x0, middle + a), ImVec2(x1, middle + b),
                                  soft, 1.0f);
                    break;
                case WaveStyle::Bars:
                    // Una barra por columna: lo mas legible en canciones densas,
                    // donde una linea continua se convierte en una mancha.
                    draw->AddLine(ImVec2(x1, middle - b), ImVec2(x1, middle + b),
                                  strong, 1.0f);
                    break;
                case WaveStyle::Filled:
                    draw->AddQuadFilled(ImVec2(x0, middle - a), ImVec2(x1, middle - b),
                                        ImVec2(x1, middle + b), ImVec2(x0, middle + a),
                                        soft);
                    break;
                case WaveStyle::Line:
                    draw->AddLine(ImVec2(x0, middle - a), ImVec2(x1, middle - b),
                                  strong, 1.5f);
                    break;
            }
        }
    }
    rowY += rowHeight;

    draw->AddText(ImVec2(origin.x + 8.0f, rowY + 6.0f),
                  IM_COL32(203, 209, 223, 255), uiText("Events"));
    draw->AddRectFilled(ImVec2(origin.x + labelWidth, rowY),
                        ImVec2(origin.x + labelWidth + timelineWidth, rowY + rowHeight),
                        IM_COL32(27, 25, 37, 255));
    for (const VisualizerEventMarker& marker : m_eventMarkers) {
        const float x = timeX(marker.timeMs);
        const ImU32 color = marker.detectedOnly ? IM_COL32(204, 142, 65, 255)
                                                : IM_COL32(183, 105, 225, 255);
        drawDiamond(draw, ImVec2(x, rowY + rowHeight * 0.5f), 5.0f, color);
        draw->AddLine(ImVec2(x, rowY + 2.0f), ImVec2(x, rowY + rowHeight - 2.0f),
                      color, 1.0f);
    }
    rowY += rowHeight;

    // Marcadores propios del documento. A diferencia de los eventos de FNF,
    // estos se pueden crear, nombrar, colorear y arrastrar.
    const float markerRowY = rowY;
    draw->AddText(ImVec2(origin.x + 8.0f, rowY + 6.0f),
                  IM_COL32(203, 209, 223, 255), uiText("Markers"));
    draw->AddRectFilled(ImVec2(origin.x + labelWidth, rowY),
                        ImVec2(origin.x + labelWidth + timelineWidth, rowY + rowHeight),
                        IM_COL32(31, 29, 24, 255));
    int hoveredMarker = -1;
    const ImVec2 timelineMouse = ImGui::GetIO().MousePos;
    for (int markerIndex = 0;
         markerIndex < static_cast<int>(m_markers.size()); ++markerIndex) {
        const TimelineMarker& marker = m_markers[static_cast<std::size_t>(markerIndex)];
        const float x = timeX(marker.atMs);
        const ImU32 color = colorU32(marker.color);
        draw->AddLine(ImVec2(x, origin.y + rulerHeight),
                      ImVec2(x, origin.y + content.y),
                      IM_COL32((color >> IM_COL32_R_SHIFT) & 0xff,
                               (color >> IM_COL32_G_SHIFT) & 0xff,
                               (color >> IM_COL32_B_SHIFT) & 0xff, 72), 1.0f);
        drawDiamond(draw, ImVec2(x, rowY + rowHeight * 0.5f),
                    markerIndex == m_selectedMarker ? 6.0f : 5.0f, color);
        if (timelineWidth > 260.0f)
            draw->AddText(ImVec2(x + 7.0f, rowY + 5.0f), color,
                          marker.name.c_str());
        if (std::abs(timelineMouse.x - x) <= 7.0f &&
            timelineMouse.y >= rowY && timelineMouse.y <= rowY + rowHeight)
            hoveredMarker = markerIndex;
    }
    if (hovered && timelineMouse.y >= rowY &&
        timelineMouse.y <= rowY + rowHeight) {
        if (hoveredMarker >= 0 && m_tool == Tool::Select &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            m_selected = -1;
            m_selectedEffectId = -1;
            m_selectedChannel = -1;
            m_selectedMarker = hoveredMarker;
            m_markerDrag = hoveredMarker;
            if (host.seek)
                seekTimeline(host,m_markers[static_cast<std::size_t>(hoveredMarker)].atMs);
        } else if (hoveredMarker < 0 && m_tool == Tool::Select &&
                   ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            addMarker(static_cast<float>(xTime(timelineMouse.x)));
        }
        if (hoveredMarker >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            contextClaimed = true;
            m_selectedMarker = hoveredMarker;
            const std::string& markerName =
                m_markers[static_cast<std::size_t>(hoveredMarker)].name;
            std::snprintf(m_markerEditName.data(), m_markerEditName.size(), "%s",
                          markerName.c_str());
            ImGui::OpenPopup("##marker-context");
        }
    }
    anchorNextPopup();
    if (ImGui::BeginPopup("##marker-context")) {
        if (m_selectedMarker >= 0 &&
            m_selectedMarker < static_cast<int>(m_markers.size())) {
            TimelineMarker& marker =
                m_markers[static_cast<std::size_t>(m_selectedMarker)];
            ImGui::TextDisabled("%s", formatTime(marker.atMs).c_str());
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::InputText(uiText("Name"), m_markerEditName.data(),
                                 m_markerEditName.size())) {
                marker.name.assign(m_markerEditName.data());
                markDirty();
            }
            if (ImGui::ColorEdit4(uiText("Color"), marker.color.data())) markDirty();
            if (ImGui::MenuItem(uiText("Move to playhead"))) {
                marker.atMs = m_playheadMs;
                markDirty();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(uiText("Delete marker"), "Supr")) {
                m_markers.erase(m_markers.begin() + m_selectedMarker);
                m_selectedMarker = -1;
                m_markerDrag = -1;
                markDirty();
            }
        }
        ImGui::EndPopup();
    }
    rowY += rowHeight;

    const auto effectLaneColor = [](EffectType type, bool enabled) {
        // El color vive en el catalogo con alfa 255; aqui solo se le pone el
        // alfa que corresponde a estar apagado.
        const unsigned int rgb = fxOf(type).laneColor & 0x00FFFFFFu;
        const unsigned int alpha = enabled ? 235u : 90u;
        return static_cast<ImU32>(rgb | (alpha << IM_COL32_A_SHIFT));
    };
    // EL CARRIL DIBUJADO (1.4). La curva del parametro DENTRO de la barra de
    // su efecto, a escala del timeline. Se muestrea con el MISMO muestreador
    // que usa la reproduccion, asi que lo que se ve es lo que va a sonar; una
    // segunda forma de calcular la curva se desincronizaria con la primera
    // clave que alguien anadiera.
    //
    // Los puntos solo salen al pasar por encima. Dibujarlos siempre convierte
    // el timeline en una sopa en cuanto hay tres carriles; lo que se quiere
    // ver de un vistazo es la FORMA, y los puntos cuando vas a tocarlos.
    // Devuelve si se quedo con el raton: un punto agarrado no puede dejar
    // que ademas empiece a arrastrarse la barra entera por debajo.
    const auto drawAutomationLanes = [&](Effect& effect, int layerId,
                                         float a, float b, float top,
                                         float bottom) -> bool {
        if (!m_advancedView) return false;
        const std::vector<const AutomationClip*> clips =
            automationClipsOf(layerId, effect.id);
        if (clips.empty()) return false;
        bool claimed = false;
        // Colores por orden de carril, no por parametro: dos carriles del
        // mismo efecto tienen que distinguirse entre si, que es el unico caso
        // en que se solapan.
        static const ImU32 kLaneTints[4] = {
            IM_COL32(126, 224, 255, 235), IM_COL32(255, 196, 120, 235),
            IM_COL32(170, 255, 168, 235), IM_COL32(238, 156, 236, 235)};
        const float height = std::max(6.0f, bottom - top - 5.0f);
        const float baseY = bottom - 2.5f;
        const bool over = hovered && timelineMouse.x >= a &&
                          timelineMouse.x <= b && timelineMouse.y >= top &&
                          timelineMouse.y <= bottom;
        std::string readout;
        for (std::size_t index = 0; index < clips.size(); ++index) {
            const AutomationClip& clip = *clips[index];
            const FxParamSpec* spec = fxSpecFor(effect.type, clip.property);
            if (!spec) continue;
            const float span = std::max(0.0001f, spec->max - spec->min);
            const ImU32 tint = clip.muted ? IM_COL32(118, 124, 138, 140)
                                          : kLaneTints[index % 4];
            std::vector<ImVec2> line;
            line.reserve(static_cast<std::size_t>((b - a) / 2.0f) + 2);
            for (float x = a; x <= b; x += 2.0f) {
                const float value = evaluateEffectPropertyBase(
                    effect, clip.property, static_cast<float>(xTime(x)));
                const float unit = std::clamp((value - spec->min) / span,
                                              0.0f, 1.0f);
                line.push_back(ImVec2(x, baseY - unit * height));
            }
            if (line.size() >= 2)
                draw->AddPolyline(line.data(), static_cast<int>(line.size()),
                                  tint, 0, clip.muted ? 1.0f : 1.8f);
            // El punto agarrado se mueve aqui, donde la geometria del
            // carril es la de verdad. Guardarla para aplicarla fuera seria
            // guardar una foto que el scroll deja vieja.
            const bool dragging = m_autoDrag.active &&
                m_autoDrag.layerId == layerId &&
                m_autoDrag.effectId == effect.id &&
                m_autoDrag.property == clip.property;
            if (dragging) {
                claimed = true;
                for (EffectKeyframe& key : effect.keys) {
                    if (key.property != clip.property ||
                        std::abs(key.atMs - m_autoDrag.atMs) > 0.5f) continue;
                    // El tiempo sale del raton; el valor, de la altura dentro
                    // del carril. Las dos cosas a la vez, que es lo que hace
                    // que esto se sienta como un editor y no como un panel.
                    const float when = std::clamp(
                        static_cast<float>(xTime(timelineMouse.x)),
                        effect.startMs, effect.endMs);
                    const float unit = std::clamp(
                        (baseY - timelineMouse.y) / std::max(1.0f, height),
                        0.0f, 1.0f);
                    key.atMs = when;
                    key.amount = spec->min + unit * span;
                    m_autoDrag.atMs = when;
                    markDirty();
                    break;
                }
            }
            if (!over && !dragging) continue;
            // Los puntos que moviste, a su altura de verdad.
            for (const EffectKeyframe& key : effect.keys) {
                if (key.property != clip.property) continue;
                const float unit = std::clamp((key.amount - spec->min) / span,
                                              0.0f, 1.0f);
                const ImVec2 at(timeX(key.atMs), baseY - unit * height);
                const bool onIt = std::abs(timelineMouse.x - at.x) <= 5.0f &&
                                  std::abs(timelineMouse.y - at.y) <= 5.0f;
                draw->AddCircleFilled(at, onIt ? 4.2f : 3.2f,
                                      IM_COL32(255, 255, 255, 240));
                draw->AddCircle(at, onIt ? 4.2f : 3.2f, tint, 0, 1.4f);
                if (!onIt || clip.muted || m_tool != Tool::Select) continue;
                claimed = true;
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    m_autoDrag.active = true;
                    m_autoDrag.layerId = layerId;
                    m_autoDrag.effectId = effect.id;
                    m_autoDrag.property = clip.property;
                    m_autoDrag.atMs = key.atMs;
                    m_pendingLabel = uiText("Edit automation");
                }
            }
            char row[128];
            std::snprintf(row, sizeof row, "%s%s: %.3f\n",
                          uiText(spec->label ? spec->label : "Intensity"),
                          clip.muted ? uiText(" (mute)") : "",
                          evaluateEffectPropertyBase(effect, clip.property,
                              static_cast<float>(xTime(timelineMouse.x))));
            readout += row;
        }
        if (over && !readout.empty()) {
            while (!readout.empty() && readout.back() == '\n') readout.pop_back();
            ImGui::SetTooltip("%s", readout.c_str());
        }
        return claimed;
    };

    const auto drawEffectKeyframes = [&](Effect& effect, float centerY,
                                         bool master, int layerIndex,
                                         int effectIndex) {
        std::vector<float> times;
        for (const EffectKeyframe& key : effect.keys) {
            if(key.atMs<effect.startMs || key.atMs>effect.endMs)continue;
            const bool seen = std::any_of(times.begin(), times.end(),
                [&](float at) { return std::abs(at - key.atMs) <= 0.5f; });
            if (!seen) times.push_back(key.atMs);
        }
        bool overAny = false;
        for (float at : times) {
            const ImVec2 where(timeX(at), centerY);
            const bool inside = at >= effect.startMs && at <= effect.endMs;
            const bool held = (m_effectKeyDragMaster == master) &&
                (master || m_effectKeyDragLayer == layerIndex) &&
                m_selectedEffectId == effect.id &&
                std::abs(m_effectKeyDragAtMs - at) <= 0.5f;
            const int ownerLayerId = master ? -1
                : m_layers[static_cast<std::size_t>(layerIndex)].id;
            bool chosenKey = false;
            for (const KeyRef& sel : m_selectedKeys)
                if (sel.layerId == ownerLayerId && sel.effectId == effect.id &&
                    std::abs(sel.atMs - at) <= 0.5f) chosenKey = true;
            if(held || chosenKey) {drawDiamond(draw,where,8.5f,IM_COL32(8,12,22,255));drawDiamond(draw,where,7,IM_COL32(255,255,255,255));}
            drawDiamond(draw, where, held || chosenKey ? 5.5f : 3.6f,
                held ? IM_COL32(255, 255, 255, 255)
                     : chosenKey ? IM_COL32(15, 60, 255, 255)
                     : inside ? IM_COL32(255, 232, 151, 255)
                              : IM_COL32(126, 116, 87, 190));
            const bool over = hovered && m_tool == Tool::Select &&
                std::abs(timelineMouse.x - where.x) <= 6.0f &&
                std::abs(timelineMouse.y - where.y) <= 6.0f;
            overAny = overAny || over;
            if (!over) continue;
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            {
                const std::vector<KeyRef> here = keysAt(ownerLayerId, effect.id, at);
                ImGui::BeginTooltip();
                ImGui::Text("%s  |  %d %s", formatTime(at).c_str(),
                            static_cast<int>(here.size()),
                            here.size() == 1 ? uiText("key") : uiText("keys"));
                for (const KeyRef& ref : here)
                    ImGui::TextDisabled("%s", describeKey(ref).c_str());
                ImGui::TextDisabled("%s", uiText("Click selects; Ctrl+click adds; right-click expands."));
                ImGui::EndTooltip();
            }
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                m_keyContext = {ownerLayerId, effect.id, 0, at};
                m_keyContextOpen = true;
                contextClaimed = true;
            }
            if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) continue;
            if (ImGui::GetIO().KeyCtrl) {
                selectKeysAt(ownerLayerId, effect.id, at, true);
                continue;
            }
            selectKeysAt(ownerLayerId, effect.id, at, false);
            if (master) {
                m_selected = -1;
                m_selectedChannel = -1;
                m_selectedMarker = -1;
            } else {
                selectLayer(layerIndex);
            }
            m_selectedEffectId = effect.id;
            m_effectKeyDragMaster = master;
            m_effectKeyDragLayer = master ? -1 : layerIndex;
            m_effectKeyDragAtMs = at;
            m_effectKeyDragLive = false;
            m_effectKeyDragGrabMs = static_cast<float>(xTime(timelineMouse.x)) - at;
            m_effectDrag = TimeEdit::None;
            for (const EffectKeyframe& key : effect.keys)
                if (std::abs(key.atMs - at) <= 0.5f) {
                    m_effectKeyframeProperty = static_cast<int>(key.property);
                    break;
                }
            if (host.seek) seekTimeline(host,at);
        }
        return overAny;
    };

    // Bus Master visible en el timeline. Sus efectos se recortan y se mueven
    // exactamente como los de un clip, pero procesan todas las capas.
    draw->AddRectFilled(ImVec2(origin.x, rowY),
                        ImVec2(origin.x + labelWidth + timelineWidth,
                               rowY + rowHeight),
                        (m_selected < 0 && m_selectedChannel < 0 &&
                         m_selectedMarker < 0) ? IM_COL32(50, 43, 31, 255)
                                              : IM_COL32(27, 30, 37, 255));
    float masterLabelX = origin.x + 7.0f;
    if (!m_masterEffects.empty()) {
        const ImVec2 arrow(masterLabelX + 4.0f, rowY + rowHeight * 0.5f);
        const float size = 4.0f;
        if (m_masterTimelineExpanded) {
            const ImVec2 triangle[3] = {
                {arrow.x - size, arrow.y - size * 0.6f},
                {arrow.x + size, arrow.y - size * 0.6f},
                {arrow.x, arrow.y + size * 0.8f}};
            draw->AddTriangleFilled(triangle[0], triangle[1], triangle[2],
                                    IM_COL32(235, 207, 140, 255));
        } else {
            const ImVec2 triangle[3] = {
                {arrow.x - size * 0.6f, arrow.y - size},
                {arrow.x + size * 0.8f, arrow.y},
                {arrow.x - size * 0.6f, arrow.y + size}};
            draw->AddTriangleFilled(triangle[0], triangle[1], triangle[2],
                                    IM_COL32(173, 154, 112, 255));
        }
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            std::abs(timelineMouse.x - arrow.x) <= 8.0f &&
            std::abs(timelineMouse.y - arrow.y) <= 9.0f)
            m_masterTimelineExpanded = !m_masterTimelineExpanded;
    }
    masterLabelX += 17.0f;
    draw->AddText(ImVec2(masterLabelX, rowY + 6.0f),
                  IM_COL32(244, 210, 131, 255), uiText("MASTER FX"));
    if(hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
       timelineMouse.x<origin.x+labelWidth && timelineMouse.y>=rowY && timelineMouse.y<rowY+rowHeight) {
        contextClaimed=true;ImGui::OpenPopup("##timeline-master-context");
    }
    if (hovered && m_tool == Tool::Select &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        timelineMouse.x < origin.x + labelWidth &&
        timelineMouse.y >= rowY && timelineMouse.y <= rowY + rowHeight) {
        selectLayer(-1);
    }
    for (int fx = 0; fx < static_cast<int>(m_masterEffects.size()); ++fx) {
        Effect& effect = m_masterEffects[static_cast<std::size_t>(fx)];
        const bool ownLane = effectsNeedLanes(m_masterTimelineExpanded,
                                             m_masterEffects.size());
        const float lane = rowY + rowHeight + effectRowHeight * static_cast<float>(fx);
        const float top = ownLane ? lane + 3.0f : rowY + rowHeight - 9.0f;
        const float bottom = ownLane ? lane + effectRowHeight - 2.0f
                                     : rowY + rowHeight - 2.0f;
        const float a = timeX(effect.startMs);
        const float b = std::max(a + 3.0f, timeX(effect.endMs));
        draw->AddRectFilled(ImVec2(a, top), ImVec2(b, bottom),
                            effectLaneColor(effect.type, effect.enabled), 3.0f);
        const bool overLane = drawAutomationLanes(effect, -1, a, b, top, bottom);
        if (ownLane)
            draw->AddText(ImVec2(origin.x + 34.0f, lane + 1.0f),
                          IM_COL32(184, 172, 143, 255), effect.name.c_str());
        if ((m_selected < 0 && m_selectedChannel < 0 &&
             m_selectedMarker < 0 && m_selectedEffectId == effect.id) ||
            isEffectMultiSelected(-1, effect.id))
            draw->AddRect(ImVec2(a - 1.0f, top - 1.0f),
                          ImVec2(b + 1.0f, bottom + 1.0f),
                          IM_COL32(255, 255, 255, 220), 2.0f);
        const bool overKey = drawEffectKeyframes(
            effect, (top + bottom) * 0.5f, true, -1, fx) || overLane;
        fxSpans.push_back({-1, fx, top, bottom, a, b});
        // Las tijeras tambien muerden un efecto: la linea sigue al raton por
        // dentro de la barra y el clic la parte en dos.
        if (hovered && m_tool == Tool::Cut &&
            timelineMouse.x > a && timelineMouse.x < b &&
            timelineMouse.y >= top - 2.0f && timelineMouse.y <= bottom + 2.0f) {
            double at = xTime(timelineMouse.x);
            if (m_snapToGrid && !ImGui::GetIO().KeyAlt)
                at = snapTimelineTime(at, -1, magnetThresholdMs);
            const float x = timeX(at);
            draw->AddLine(ImVec2(x, top), ImVec2(x, bottom),
                          IM_COL32(255, 120, 120, 255), 1.5f);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                pendingEffectCut = {-1, fx, static_cast<float>(at)};
        }
        if (hovered && timelineMouse.x >= a && timelineMouse.x <= b &&
            timelineMouse.y >= top - 2.0f && timelineMouse.y <= bottom + 2.0f &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            contextClaimed = true;
            m_selected = -1;
            m_selectedChannel = -1;
            m_selectedMarker = -1;
            m_selectedEffectId = effect.id;
            m_timelineContextMs = static_cast<float>(xTime(timelineMouse.x));
            ImGui::OpenPopup("##timeline-effect-context");
        }
        if (!hovered || m_tool != Tool::Select ||
            timelineMouse.y < top - 2.0f || timelineMouse.y > bottom + 2.0f)
            continue;
        const float grip = 5.0f;
        const bool onLeft = std::abs(timelineMouse.x - a) <= grip;
        const bool onRight = std::abs(timelineMouse.x - b) <= grip;
        const bool onBody = timelineMouse.x > a + grip &&
                            timelineMouse.x < b - grip && !overKey;
        if ((onLeft || onRight) && ImGui::IsMouseHoveringRect(
                ImVec2(a - grip, top), ImVec2(b + grip, bottom)))
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            (onLeft || onRight || onBody) && !overKey && ImGui::GetIO().KeyCtrl) {
            toggleMultiEffect(-1, effect.id);
            m_selected = -1;
            m_selectedEffectId = effect.id;
            m_effectDragMaster = true;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            (onLeft || onRight || onBody) && !overKey) {
            if (!isEffectMultiSelected(-1, effect.id)) clearMultiSelection();
            m_selected = -1;
            m_selectedChannel = -1;
            m_selectedMarker = -1;
            m_selectedEffectId = effect.id;
            m_effectDragMaster = true;
            m_effectDrag = onLeft ? TimeEdit::Start
                         : onRight ? TimeEdit::End : TimeEdit::Body;
            m_effectDragGrabMs = static_cast<float>(xTime(timelineMouse.x)) -
                                 effect.startMs;
            // El gesto se captura donde EMPIEZA, que es el unico momento en
            // que se sabe de donde venia.
            m_pendingFx = UndoStep{};
            m_pendingFx.edit = m_effectDrag;
            m_pendingFx.layerId = -1;
            m_pendingFx.effectId = effect.id;
            m_pendingFx.before = {effect.startMs, effect.endMs};
            m_pendingFx.beforeClock=effect.contentClock;
            m_pendingFx.label = timeEditLabel(m_effectDrag, true);
            m_pendingLabel = m_pendingFx.label;
            if (m_effectDrag == TimeEdit::Body &&
                multiSelectionHasOthers(-1, effect.id)) {
                m_pendingFx = UndoStep{};
                m_pendingLabel = uiText("Move selection");
            }
        }
    }
    rowY += rowHeight + masterEffectsHeight;
    contentTop = rowY;

    // Pista de la capa dibujada justo antes, y cuanto hay que bajar al terminar
    // la fila. Dos capas SEGUIDAS con la misma pista comparten fila: es lo que
    // hace que cortar un clip deje las dos mitades donde estaban en vez de
    // inventarse una fila encima.
    float rowExtra = 0.0f;
    const float layerRowsTop=rowY;
    for (int display = 0; display < static_cast<int>(layout.rows.size()); ++display) {
        const auto& timelineRow=layout.rows[display];
        const int index = timelineRow.index;
        Layer& layer = m_layers[static_cast<std::size_t>(index)];
        const bool sharesRow = !timelineRow.firstInTrack;
        rowY=layerRowsTop+timelineRow.offset;
        rowExtra=timelineRow.height;
        // Lo que el cuadro de arrastre ha cogido se ve seleccionado igual que
        // lo que se pico: si no se viera, la seleccion multiple seria un estado
        // invisible y las tijeras del cabezal harian algo que nadie pidio.
        const bool selected = index == m_selected || isMultiSelected(index);
        if (!sharesRow)
            draw->AddRectFilled(ImVec2(origin.x, rowY),
                ImVec2(origin.x + labelWidth + timelineWidth, rowY + rowHeight),
                selected ? IM_COL32(48, 45, 40, 255)
                         : (display % 2 == 0 ? IM_COL32(24, 27, 35, 255)
                                            : IM_COL32(21, 24, 31, 255)));
        // --- cabecera de la pista -------------------------------------------
        //
        // Antes era el nombre y nada mas. Una cabecera de pista de verdad lleva
        // los interruptores que se tocan sin salir del timeline -ver y
        // bloquear- y, si la capa tiene efectos, la flecha para desplegarlos.
        // La cabecera es de la FILA, no del clip: cuando dos mitades comparten
        // fila, el nombre, el ojo y el candado se dibujan una sola vez.
        float labelX = origin.x + 7.0f + std::min(6,timelineRow.depth)*10.f;
        const bool isGroup=layer.type==LayerType::Group && !layer.compound;
        if (!sharesRow && (isGroup || !layer.effects.empty())) {
            const ImVec2 arrow(labelX + 4.0f, rowY + rowHeight * 0.5f);
            const float size = 4.0f;
            if (isGroup ? !layer.groupCollapsed : layer.timelineExpanded) {
                const ImVec2 down[3] = {
                    ImVec2(arrow.x - size, arrow.y - size * 0.6f),
                    ImVec2(arrow.x + size, arrow.y - size * 0.6f),
                    ImVec2(arrow.x, arrow.y + size * 0.8f)};
                draw->AddTriangleFilled(down[0], down[1], down[2],
                                        IM_COL32(214, 220, 234, 255));
            } else {
                const ImVec2 right[3] = {
                    ImVec2(arrow.x - size * 0.6f, arrow.y - size),
                    ImVec2(arrow.x + size * 0.8f, arrow.y),
                    ImVec2(arrow.x - size * 0.6f, arrow.y + size)};
                draw->AddTriangleFilled(right[0], right[1], right[2],
                                        IM_COL32(150, 158, 176, 255));
            }
            if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                if (std::abs(mouse.x - arrow.x) <= 8.0f &&
                    std::abs(mouse.y - arrow.y) <= 9.0f) {
                    if(isGroup) layer.groupCollapsed=!layer.groupCollapsed;
                    else layer.timelineExpanded = !layer.timelineExpanded;
                    markDirty();
                }
            }
            labelX += 16.0f;
        } else {
            labelX += 16.0f;
        }
        // Ojo y candado. Glifos y no botones de ImGui: esto se dibuja sobre una
        // superficie que ya es un solo item, y meter widgets dentro obligaria a
        // partirla.
        const auto toggleGlyph = [&](const char* glyph, bool on, float& x) {
            const ImVec2 at(x, rowY + 6.0f);
            draw->AddText(at, on ? IM_COL32(206, 213, 228, 255)
                                 : IM_COL32(104, 111, 128, 255), glyph);
            const float advance = ImGui::CalcTextSize(glyph).x;
            bool clicked = false;
            if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                if (mouse.x >= at.x - 2.0f && mouse.x <= at.x + advance + 2.0f &&
                    mouse.y >= rowY + 2.0f && mouse.y <= rowY + rowHeight - 2.0f)
                    clicked = true;
            }
            x += advance + 7.0f;
            return clicked;
        };
        if (!sharesRow && toggleGlyph("O", layer.visible, labelX) && !layerEditingLocked(layer.parentGroupId)) {
            layer.visible = !layer.visible;
            markDirty();
        }
        if (!sharesRow && toggleGlyph("L", layer.locked, labelX) && !layerEditingLocked(layer.parentGroupId)) {
            layer.locked = !layer.locked;
            markDirty();
        }
        if (!sharesRow) {
            draw->PushClipRect(ImVec2(origin.x,rowY),ImVec2(origin.x+labelWidth-4,rowY+rowHeight),true);
            draw->AddText(ImVec2(labelX + 3.0f, rowY + 6.0f),
                selected ? IM_COL32(255, 207, 102, 255)
                         : IM_COL32(202, 207, 221, 255),
                layer.name.c_str());
            draw->PopClipRect();
        }
        // Arrastrar la CABECERA reordena. El cuerpo del clip ya significa
        // «mover en el tiempo»; la cabecera es el sitio libre para significar
        // «mover de plano», que es como funciona en cualquier editor de video.
        if (hovered && m_tool == Tool::Select && !sharesRow) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const bool overHead = mouse.x >= labelX+3 && mouse.x < origin.x + labelWidth &&
                                  mouse.y >= rowY && mouse.y <= rowY + rowHeight;
            if (overHead) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    selectLayerRow(layer.id,ImGui::GetIO().KeyShift,ImGui::GetIO().KeyCtrl);
                    if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        if(layer.compound) openCompound(layer.id);else requestLayerRename(layer.id);
                    }
                    m_rowDragLayer = (!ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift && !layerEditingLocked(layer.id)) ? index : -1;
                }
            }
            // La fila sobre la que sueltas es el destino. Se anota aqui, con
            // sus limites reales, porque una fila desplegada mide mas y
            // deducirla dividiendo la altura daria la fila equivocada.
            if (m_rowDragLayer >= 0 && m_rowDragLayer != index &&
                mouse.x < origin.x+labelWidth &&
                m_layers[m_rowDragLayer].parentGroupId==layer.parentGroupId &&
                mouse.y >= rowY && mouse.y <= rowY + rowHeight) {
                pendingMove.from = m_rowDragLayer;
                pendingMove.to = index;
            }
        }
        const float clipStart = timeX(layer.startMs);
        const float clipEnd = timeX(layer.endMs);
        const ImU32 clipColor = layer.clipColorSet
                                ? colorU32(layer.clipColor, 0.86f)
                                : layer.channel == 0 ? IM_COL32(73, 114, 171, 220)
                                : layer.channel == 1 ? IM_COL32(75, 153, 127, 220)
                                : layer.channel == 2 ? IM_COL32(181, 99, 156, 220)
                                                     : IM_COL32(158, 111, 203, 220);
        const float clipRight = std::max(clipStart + 2.0f, clipEnd);
        const float clipTop = rowY + 3.0f;
        const float clipBottom = rowY + rowHeight - 3.0f;
        const float titleBottom = std::min(clipTop + 12.0f, clipBottom);
        draw->AddRectFilled(ImVec2(clipStart, clipTop),
                            ImVec2(clipRight, clipBottom), clipColor, 4.0f);
        // Franja de titulo: el nombre va DENTRO del clip y no solo en la
        // cabecera, que es lo que permite reconocerlo cuando una pista lleva
        // varios. Debajo queda el cuerpo, donde vive el contenido.
        draw->PushClipRect(ImVec2(clipStart, clipTop),
                           ImVec2(clipRight, clipBottom), true);
        draw->AddRectFilled(ImVec2(clipStart, clipTop),
                            ImVec2(clipRight, titleBottom),
                            IM_COL32(0, 0, 0, 90), 4.0f, ImDrawFlags_RoundCornersTop);
        {
            char badge[128];
            std::snprintf(badge, sizeof badge, "%.1s  %s",
                          layerTypeName(static_cast<int>(layer.type)),
                          layer.name.c_str());
            draw->AddText(ImVec2(clipStart + 5.0f, clipTop + 0.5f),
                          IM_COL32(238, 242, 250, 235), badge);
        }
        draw->PopClipRect();
        // Indicador de animacion DENTRO del clip, como en Filmora. El rombo
        drawClipMotionTimeline(layer,draw,clipStart,clipRight,clipTop,clipBottom,(clipEnd-clipStart)/std::max(1.f,layer.endMs-layer.startMs));
        // suelto sobre la linea dice donde hay una clave; este boton dice que
        // el ARCHIVO tiene animacion y abre el panel donde se configura.
        const bool animatedClip = hasLayerAnimation(layer);
        const float keyBadgeSize = 11.0f;
        const float wantedBadgeX = clipStart + 28.0f +
            ImGui::CalcTextSize(layer.name.c_str()).x;
        const float keyBadgeX = std::clamp(wantedBadgeX, clipStart + 8.0f,
                                           std::max(clipStart + 8.0f,
                                                    clipRight - keyBadgeSize - 3.0f));
        const ImVec2 keyBadgeMin(keyBadgeX, clipTop + 0.5f);
        const ImVec2 keyBadgeMax(keyBadgeX + keyBadgeSize,
                                 clipTop + 0.5f + keyBadgeSize);
        const ImVec2 timelineMouse = ImGui::GetIO().MousePos;
        const bool showKeyBadge = animatedClip && clipRight - clipStart >= 22.0f;
        const bool overKeyBadge = showKeyBadge &&
            timelineMouse.x >= keyBadgeMin.x && timelineMouse.x <= keyBadgeMax.x &&
            timelineMouse.y >= keyBadgeMin.y && timelineMouse.y <= keyBadgeMax.y;
        if (showKeyBadge) {
            draw->AddRectFilled(keyBadgeMin, keyBadgeMax,
                                overKeyBadge ? IM_COL32(255, 255, 255, 245)
                                             : IM_COL32(235, 239, 247, 220), 2.0f);
            drawDiamond(draw,
                ImVec2((keyBadgeMin.x + keyBadgeMax.x) * 0.5f,
                       (keyBadgeMin.y + keyBadgeMax.y) * 0.5f),
                3.1f, IM_COL32(48, 55, 68, 255));
            if (hovered && m_tool == Tool::Select && overKeyBadge) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    selectLayer(index);
                    m_keyframeEditorOpen = true;
                    m_layerDrag = TimeEdit::None;
                }
            }
        }
        // Un clip de audio ensena SU onda, no la de la mezcla. Es lo que
        // permite colocar un corte contra la voz sin adivinar cual de los dos
        // picos era la bateria.
        if (feedsAudio(layer) &&
            static_cast<std::size_t>(layer.audioTrack) < m_trackWaveforms.size()) {
            const std::vector<float>& peaks =
                m_trackWaveforms[static_cast<std::size_t>(layer.audioTrack)];
            if (peaks.size() > 1) {
                const float middle = (titleBottom + clipBottom) * 0.5f;
                const float reach = (clipBottom - titleBottom) * 0.46f;
                // La onda se mapea por TIEMPO, no por fraccion del clip. Antes
                // se estiraba la pista entera al ancho del clip, asi que al
                // recortarlo la onda se aplastaba en vez de ensenar el trozo
                // que suena ahi, que es justo para lo que se mira.
                const float from = std::max(clipStart, origin.x + labelWidth);
                const float to = std::min(clipRight,
                                          origin.x + labelWidth + timelineWidth);
                for (float x = from; x <= to; x += 1.0f) {
                    // La onda es la del TROZO que suena aqui. Un clip que se
                    // partio y se movio lleva su audio consigo, asi que
                    // dibujar la pista en su sitio ensenaria una onda que no
                    // es la que se va a oir.
                    const double source = xTime(x) - layer.startMs +
                                          layer.audioSourceMs;
                    const double ratio = std::clamp(
                        source / std::max(1.0, m_audioDurationMs), 0.0, 1.0);
                    const std::size_t column = static_cast<std::size_t>(
                        ratio * static_cast<double>(peaks.size() - 1));
                    const float amplitude =
                        clamp01(std::abs(peaks[column]) * m_waveGain) * reach;
                    draw->AddLine(ImVec2(x, middle - amplitude),
                                  ImVec2(x, middle + amplitude),
                                  IM_COL32(178, 240, 218, 205), 1.0f);
                }
                // Linea de cero: da referencia cuando el pasaje es suave y la
                // onda casi no se levanta del centro.
                draw->AddLine(ImVec2(from, middle), ImVec2(to, middle),
                              IM_COL32(120, 190, 172, 90), 1.0f);
            }
        }
        // Agarre del clip: extremos para recortar, cuerpo para desplazar. Se
        // comprueba antes de dibujar el borde para poder cambiar el cursor.
        const bool fadeClaimed=drawTimelineFades(index,draw,clipStart,clipRight,clipTop,clipBottom,pixelsPerSecond*.001f,hovered && m_tool==Tool::Select && m_editorialGesture.owner<0);
        if(fadeClaimed && ImGui::IsMouseClicked(ImGuiMouseButton_Right))contextClaimed=true;
        // El mismo menu que en la jerarquia y en el lienzo. Que el click
        // derecho ofrezca lo mismo en los tres sitios es la mitad de la
        // sensacion de que el programa responde igual en todas partes.
        if (hovered && !fadeClaimed && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const bool overCollapsedEffect = !layer.effects.empty() &&
                !layer.timelineExpanded && mouse.y >= rowY + rowHeight - 10.0f;
            const bool exactClip=mouse.x>=timeX(layer.startMs) && mouse.x<=timeX(layer.endMs);
            const bool exactHeader=!sharesRow && mouse.x<origin.x+labelWidth;
            if (!contextClaimed && (exactHeader || exactClip) && mouse.y >= rowY && mouse.y <= rowY + rowHeight &&
                !overCollapsedEffect) {
                contextClaimed = true;
                if(isLayerIdMultiSelected(layer.id)) {m_selected=index;m_selectedEffectId=-1;m_selectedChannel=-1;m_selectedMarker=-1;}
                else selectLayer(index);
                m_timelineContextMs=float(xTime(mouse.x));
                ImGui::OpenPopup("##timeline-context");
            }
        }
        if (hovered && m_tool == Tool::Cut) {
            // Con las tijeras el clic no selecciona ni arrastra: corta donde
            // apuntas. La linea sigue al raton para que se vea por donde va a
            // partir antes de hacerlo.
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            // La franja de abajo es de los efectos plegados: ahi las tijeras
            // cortan el efecto, no el clip. Sin esto el gesto seria ambiguo
            // justo donde los dos se pisan.
            const bool overCollapsedEffect = !layer.effects.empty() &&
                !layer.timelineExpanded && mouse.y >= rowY + rowHeight - 10.0f;
            const bool inRow = !overCollapsedEffect &&
                               mouse.y >= rowY && mouse.y <= rowY + rowHeight;
            const bool inClip = mouse.x > clipStart && mouse.x < clipEnd;
            if (inRow && inClip) {
                double at = xTime(mouse.x);
                if (m_snapToGrid && !ImGui::GetIO().KeyAlt)
                    at = snapTimelineTime(at, index, magnetThresholdMs);
                at=viz::cutFrameTime(at,layer.startMs,layer.endMs,std::max(1.f,m_timelineFps));
                if(at>=0) {
                requestCutPreview(layer.id,float(at),{clipStart,rowY},{clipEnd,rowY+rowHeight-10});
                const float x = timeX(at);
                draw->AddLine(ImVec2(x, rowY + 2.0f),
                              ImVec2(x, rowY + rowHeight - 2.0f),
                              IM_COL32(255, 120, 120, 255), 1.5f);
                if(ImGui::IsMouseHoveringRect({clipStart,rowY},{clipEnd,rowY+rowHeight-10},false))
                    ImGui::SetTooltip("%s · %s",uiText("Cut preview"),formatTime(at).c_str());
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                    pendingCut = {index, static_cast<float>(at)};
                }
            }
        }
        if(hovered && (m_tool==Tool::Slip || m_tool==Tool::Roll) && m_editorialGesture.owner<0 &&
           timelineMouse.y>=clipTop && timelineMouse.y<=clipBottom && timelineMouse.x>=clipStart && timelineMouse.x<=clipEnd &&
           (layer.type==LayerType::Video || layer.type==LayerType::Audio)) {
            const bool previous=std::abs(timelineMouse.x-clipStart)<std::abs(timelineMouse.x-clipEnd);
            const int neighbor=m_tool==Tool::Roll?rollNeighbor(layer.id,previous):-1;
            const bool available=m_tool==Tool::Slip || neighbor>=0;
            if(available) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                ImGui::SetTooltip("%s",uiText(m_tool==Tool::Slip?"Drag to slip source content. Escape cancels.":"Drag to roll the nearest shared cut. Escape cancels."));
                if(ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !layerEditingLocked(layer.id)) {
                    selectLayer(index);
                    beginEditorialGesture(m_tool==Tool::Roll && previous?neighbor:layer.id,m_tool,TimeEdit::None,timelineMouse.x,
                                          m_tool==Tool::Roll?(previous?layer.id:neighbor):-1);
                }
            }
        }
        if (hovered && !fadeClaimed && m_editorialGesture.owner<0 && m_tool == Tool::Select && m_layerDrag == TimeEdit::None && m_fadeDragLayer<0) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const bool inRow = mouse.y >= rowY + 4.0f &&
                               mouse.y <= rowY + rowHeight - 10.0f;
            const bool overAnotherClip=std::any_of(layout.rows.begin(),layout.rows.end(),[&](const auto& row){
                if(row.index==index || row.offset!=timelineRow.offset)return false;
                const auto& other=m_layers[row.index];return mouse.x>=timeX(other.startMs) && mouse.x<=timeX(other.endMs);
            });
            if (inRow && (!overAnotherClip || (mouse.x>=clipStart && mouse.x<=clipEnd))) {
                const float grip = 6.0f;
                const bool onLeft = std::abs(mouse.x - clipStart) <= grip;
                const bool onRight = std::abs(mouse.x - clipEnd) <= grip;
                const bool onBody = mouse.x > clipStart + grip &&
                                    mouse.x < clipEnd - grip && !overKeyBadge;
                if (onLeft || onRight) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                    (onLeft || onRight || onBody) && !layerEditingLocked(layer.id) &&
                    (ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift)) {
                    // Ctrl+clic: entra o sale de la seleccion sin arrastrar.
                    // Es como se junta un grupo a mano cuando el cuadro no
                    // puede -dos clips con otros en medio-.
                    selectLayerRow(layer.id,ImGui::GetIO().KeyShift,ImGui::GetIO().KeyCtrl);
                } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                    (onLeft || onRight || onBody) && !layerEditingLocked(layer.id)) {
                    // Clic sobre algo que ya esta en la seleccion: la
                    // seleccion se queda, y este pasa a ser el lider del
                    // arrastre. Un clic fuera de ella la sustituye, como
                    // siempre.
                    if (isLayerIdMultiSelected(layer.id)) {
                        m_selected = index;
                        m_selectedEffectId = -1;
                        m_selectedMarker = -1;
                        m_selectedChannel = -1;
                    } else {
                        selectLayer(index);
                    }
                    if(onBody && layer.compound && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        openCompound(layer.id);
                    } else m_layerDrag = onLeft ? TimeEdit::Start
                                : onRight ? TimeEdit::End : TimeEdit::Body;
                    m_layerDragGrabMs = static_cast<float>(
                        xTime(mouse.x)) - layer.startMs;
                    m_layerDragOriginalStartMs = layer.startMs;
                    m_layerDragOriginalEndMs = layer.endMs;
                    if(m_layerDrag==TimeEdit::Start || m_layerDrag==TimeEdit::End)
                        beginEditorialGesture(layer.id,Tool::Select,m_layerDrag,mouse.x);
                    // La capa NO deja comando -su recorte puede empujar a las
                    // demas del canal-, pero si deja nombre: la foto tambien
                    // merece decir de que fue.
                    m_pendingLabel = timeEditLabel(m_layerDrag, false);
                    if (m_layerDrag == TimeEdit::Body &&
                        multiSelectionHasOthers(layer.id, -1))
                        m_pendingLabel = uiText("Move selection");
                }
            }
        }
        draw->AddRect(ImVec2(clipStart, clipTop), ImVec2(clipRight, clipBottom),
                      selected ? IM_COL32(255, 218, 121, 255) : IM_COL32(26, 29, 37, 255),
                      4.0f, 0, selected ? 2.0f : 1.0f);
        // Un rombo por INSTANTE, no por propiedad: si X e Y tienen clave en el
        // mismo sitio se dibuja uno solo, que es lo que el ojo espera. El
        // detalle de que propiedades hay en ese instante esta en el panel.
        {
            std::vector<float> keyTimes;
            for (const PropertyTrack& track : layer.tracks)
                for (const PropertyKey& key : track.keys) {
                    if(key.atMs<layer.startMs || key.atMs>layer.endMs)continue;
                    const bool seen = std::any_of(keyTimes.begin(), keyTimes.end(),
                        [&](float t) { return std::abs(t - key.atMs) <= 0.5f; });
                    if (!seen) keyTimes.push_back(key.atMs);
                }
            for (float at : keyTimes) {
                const ImVec2 where(timeX(at), rowY + rowHeight * 0.5f);
                const bool held = m_keyDragLayer == index &&
                                  std::abs(m_keyDragAtMs - at) <= 0.5f;
                // Una clave puede quedar FUERA del clip -recortar no desplaza
                // nada, y ahi esta bien que se quede donde estaba-, pero
                // entonces no se aplica. Dibujarla igual que las demas hacia
                // creer que si. Apagada dice la verdad: existe y no cuenta.
                const bool inside = at >= layer.startMs && at <= layer.endMs;
                // Seleccionada: mas grande y blanca, como la que se arrastra.
                bool chosenKey = false;
                for (const KeyRef& sel : m_selectedKeys)
                    if (sel.layerId == layer.id && sel.effectId < 0 &&
                        std::abs(sel.atMs - at) <= 0.5f) chosenKey = true;
                // Azul la seleccionada: el blanco ya era «la que se arrastra».
                if(held || chosenKey) {drawDiamond(draw,where,9.5f,IM_COL32(8,12,22,255));drawDiamond(draw,where,8,IM_COL32(255,255,255,255));}
                drawDiamond(draw, where, held || chosenKey ? 6.0f : 4.5f,
                            held    ? IM_COL32(255, 255, 255, 255)
                            : chosenKey ? IM_COL32(15, 60, 255, 255)
                            : inside ? IM_COL32(255, 226, 128, 255)
                                     : IM_COL32(122, 112, 82, 190));
                if (!hovered || m_tool != Tool::Select ||
                    m_keyDragLayer >= 0 || layerEditingLocked(layer.id)) continue;
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                if (std::abs(mouse.x - where.x) > 6.0f ||
                    std::abs(mouse.y - where.y) > 7.0f) continue;
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                // QUE TOCA ESTE ROMBO. Un rombo son todas las propiedades con
                // clave en ese instante; sin esto solo se sabia mirando el
                // panel, propiedad a propiedad.
                {
                    const std::vector<KeyRef> here = keysAt(layer.id, -1, at);
                    ImGui::BeginTooltip();
                    ImGui::Text("%s  |  %d %s", formatTime(at).c_str(),
                                static_cast<int>(here.size()),
                                here.size() == 1 ? uiText("key") : uiText("keys"));
                    for (const KeyRef& ref : here)
                        ImGui::TextDisabled("%s", describeKey(ref).c_str());
                    ImGui::TextDisabled("%s", uiText("Click selects; Ctrl+click adds; right-click expands."));
                    ImGui::EndTooltip();
                }
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                    m_keyContext = {layer.id, -1, 0, at};
                    m_keyContextOpen = true;
                    contextClaimed = true;
                }
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                    if (ImGui::GetIO().KeyCtrl) {
                        // Ctrl+clic solo suma o quita: no cambia de capa ni
                        // empieza a arrastrar, que es lo que permite juntar
                        // claves de varias capas.
                        selectKeysAt(layer.id, -1, at, true);
                    } else {
                        selectLayer(index);
                        selectKeysAt(layer.id, -1, at, false);
                        m_keyDragLayer = index;
                        m_keyDragAtMs = at;
                        m_keyDragLive = false;
                        m_keyDragGrabMs = static_cast<float>(xTime(mouse.x)) - at;
                        m_keyframeEditorOpen = true;
                        if (host.seek) seekTimeline(host,at);
                    }
                    // El clip ya reclamo este clic mas arriba en la fila: el
                    // rombo esta dentro de su banda. Coger la clave gana, que
                    // es lo que el raton estaba senalando.
                    m_layerDrag = TimeEdit::None;
                }
            }
        }
        for (const AnimationCue& cue : layer.animationCues) {
            const float x = timeX(cue.atMs);
            draw->AddLine(ImVec2(x, rowY + 5.0f),
                          ImVec2(x, rowY + rowHeight - 5.0f),
                          IM_COL32(110, 219, 255, 255), 2.0f);
            drawDiamond(draw, ImVec2(x, rowY + 8.0f), 3.5f,
                        IM_COL32(110, 219, 255, 255));
        }
        // Los efectos eran una linea de 2 px: se veia que habia algo pero no se
        // podia coger. Ahora son barras con cuerpo, en su propia franja bajo la
        // capa, y se agarran por los extremos para durar mas o menos.
        for (int fx = 0; fx < static_cast<int>(layer.effects.size()); ++fx) {
            Effect& effect = layer.effects[static_cast<std::size_t>(fx)];
            // Plegado: una banda fina al pie del clip, solo para saber que hay
            // algo. Desplegado: su propia linea, con nombre y sitio de sobra
            // para cogerlo por los extremos.
            const bool own = effectsNeedLanes(layer.timelineExpanded,
                                              layer.effects.size());
            const float lane = own
                ? rowY + rowHeight + effectRowHeight * static_cast<float>(fx)
                : 0.0f;
            const float top = own ? lane + 3.0f : rowY + rowHeight - 9.0f;
            const float bottom = own ? lane + effectRowHeight - 2.0f
                                     : rowY + rowHeight - 2.0f;
            const float visibleStart=layer.compound ? std::max(effect.startMs,layer.startMs) : effect.startMs;
            const float visibleEnd=layer.compound ? std::min(effect.endMs,layer.endMs) : effect.endMs;
            if(visibleEnd<=visibleStart) continue;
            const float a = timeX(visibleStart);
            const float b = std::max(a + 3.0f, timeX(visibleEnd));
            const bool chosen = (m_selected == index &&
                                 m_selectedEffectId == effect.id) ||
                                isEffectMultiSelected(layer.id, effect.id);
            const ImU32 base = effectLaneColor(effect.type, effect.enabled);
            draw->AddRectFilled(ImVec2(a, top), ImVec2(b, bottom), base, 3.0f);
            const bool overLane =
                drawAutomationLanes(effect, layer.id, a, b, top, bottom);
            if (own) {
                // El nombre y la duracion, dentro de su propia barra: es donde
                // se mira cuando lo que quieres es ajustar cuanto dura.
                draw->AddText(ImVec2(origin.x + 34.0f, lane + 1.0f),
                              IM_COL32(168, 176, 194, 255), effect.name.c_str());
                draw->PushClipRect(ImVec2(a, top), ImVec2(b, bottom), true);
                char span[64];
                std::snprintf(span, sizeof span, "%s",
                              formatTime(effect.endMs - effect.startMs).c_str());
                draw->AddText(ImVec2(a + 4.0f, top - 1.0f),
                              IM_COL32(24, 26, 33, 220), span);
                draw->PopClipRect();
            }
            if (chosen)
                draw->AddRect(ImVec2(a - 1.0f, top - 1.0f), ImVec2(b + 1.0f, bottom + 1.0f),
                              IM_COL32(255, 255, 255, 220), 2.0f);
            const bool overEffectKey = overLane || drawEffectKeyframes(
                effect, (top + bottom) * 0.5f, false, index, fx);
            fxSpans.push_back({index, fx, top, bottom, a, b});
            if (hovered && m_tool == Tool::Cut &&
                timelineMouse.x > a && timelineMouse.x < b &&
                timelineMouse.y >= top - 2.0f && timelineMouse.y <= bottom + 2.0f) {
                double at = xTime(timelineMouse.x);
                if (m_snapToGrid && !ImGui::GetIO().KeyAlt)
                    at = snapTimelineTime(at, index, magnetThresholdMs);
                const float x = timeX(at);
                draw->AddLine(ImVec2(x, top), ImVec2(x, bottom),
                              IM_COL32(255, 120, 120, 255), 1.5f);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                    pendingEffectCut = {index, fx, static_cast<float>(at)};
            }
            if (hovered && timelineMouse.x >= a && timelineMouse.x <= b &&
                timelineMouse.y >= top - 2.0f && timelineMouse.y <= bottom + 2.0f &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                contextClaimed = true;
                if(isEffectMultiSelected(layer.id,effect.id)) {m_selected=index;m_selectedChannel=-1;m_selectedMarker=-1;}
                else selectLayer(index);
                m_selectedEffectId = effect.id;
                m_timelineContextMs = static_cast<float>(xTime(timelineMouse.x));
                ImGui::OpenPopup("##timeline-effect-context");
            }
            if (!hovered || m_tool != Tool::Select) continue;
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            if (mouse.y < top - 2.0f || mouse.y > bottom + 2.0f) continue;
            const float grip = 5.0f;
            const bool onLeft = std::abs(mouse.x - a) <= grip;
            const bool onRight = std::abs(mouse.x - b) <= grip;
            const bool onBody = mouse.x > a + grip && mouse.x < b - grip &&
                                !overEffectKey;
            if (onLeft || onRight)
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                (onLeft || onRight || onBody) && !overEffectKey &&
                ImGui::GetIO().KeyCtrl) {
                toggleMultiEffect(layer.id, effect.id);
                m_selected = index;
                m_selectedEffectId = effect.id;
                m_effectDragMaster = false;
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                (onLeft || onRight || onBody) && !overEffectKey) {
                if (!isEffectMultiSelected(layer.id, effect.id)) clearMultiSelection();
                m_selected = index;
                m_selectedEffectId = effect.id;
                m_effectDragMaster = false;
                m_effectDrag = onLeft ? TimeEdit::Start
                             : onRight ? TimeEdit::End : TimeEdit::Body;
                // Igual que el clip de la capa: se recuerda por donde lo
                // cogiste. Centrarlo en el raton al agarrarlo lo hace saltar
                // antes de haberlo movido.
                m_effectDragGrabMs = static_cast<float>(xTime(mouse.x)) -
                                     effect.startMs;
                m_pendingFx = UndoStep{};
                m_pendingFx.edit = m_effectDrag;
                m_pendingFx.layerId = layer.id;
                m_pendingFx.effectId = effect.id;
                m_pendingFx.before = {effect.startMs, effect.endMs};
                m_pendingFx.beforeClock=effect.contentClock;
                m_pendingFx.label = timeEditLabel(m_effectDrag, true);
                m_pendingLabel = m_pendingFx.label;
                // Un movimiento de GRUPO no cabe en un comando: el comando
                // describe exactamente un efecto. Se deja sin comando y el
                // cierre del gesto hace foto, que es lo que cubre a varios.
                if (m_effectDrag == TimeEdit::Body &&
                    multiSelectionHasOthers(layer.id, effect.id)) {
                    m_pendingFx = UndoStep{};
                    m_pendingLabel = uiText("Move selection");
                }
            }
        }
        rowSpans.push_back({index, rowY, rowY + rowHeight,
                            timeX(layer.startMs), timeX(layer.endMs)});
        // Lo que ocupa ESTA capa dentro de la fila. Si comparte fila con la
        // anterior manda la mas alta: las lineas de efectos de una no pueden
        // pisar el clip de la otra.
        float mine = rowHeight;
        if (effectsNeedLanes(layer.timelineExpanded, layer.effects.size()))
            mine += effectRowHeight * static_cast<float>(layer.effects.size());
        rowExtra = std::max(rowExtra, mine);
    }
    rowY += rowExtra;

    if (pendingMove.from >= 0 && pendingMove.to >= 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        reorderLayerRow(m_layers[pendingMove.from].id,m_layers[pendingMove.to].id);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_rowDragLayer = -1;
    if (pendingCut.index >= 0) splitLayerAt(pendingCut.index, pendingCut.atMs);
    // Solo uno de los dos por fotograma: un clic no puede ser dos tijeretazos,
    // y aplicar los dos moveria los indices del segundo.
    else if (pendingEffectCut.fx >= 0)
        splitEffectAt(pendingEffectCut.layer, pendingEffectCut.fx,
                      pendingEffectCut.atMs);
    // EL MENU DEL ROMBO: sus claves, una a una, con lo que tocan y cuanto
    // valen, y una X por cada una. Es la forma de EXPANDIR un instante con
    // varias propiedades sin abrir el panel de cada una.
    if (m_keyContextOpen) {
        m_keyContextOpen = false;
        m_keyContextRadiusMs=std::max(.5f,8000.0f/pixelsPerSecond);
        ImGui::OpenPopup("##timeline-key-context");
    }
    anchorNextPopup();
    if (ImGui::BeginPopup("##timeline-key-context")) {
        std::vector<KeyRef> here = keysAt(m_keyContext.layerId, m_keyContext.effectId,
                                                m_keyContext.atMs,m_keyContextRadiusMs);
        std::stable_sort(here.begin(),here.end(),[](const auto& a,const auto& b){return a.atMs<b.atMs;});
        ImGui::TextDisabled("%s  |  %d %s", formatTime(m_keyContext.atMs).c_str(),
                            static_cast<int>(here.size()),
                            here.size() == 1 ? uiText("key") : uiText("keys"));
        ImGui::Separator();
        ImGui::TextDisabled("Claves cercanas: +/- %.1f ms. Doble clic: editar esa propiedad.",m_keyContextRadiusMs);
        ImGui::BeginChild("##dense-key-list",ImVec2(480,std::min(260.0f,std::max(36.0f,here.size()*ImGui::GetFrameHeightWithSpacing()))));
        ImGuiListClipper keyClipper; keyClipper.Begin(static_cast<int>(here.size()),ImGui::GetFrameHeightWithSpacing());
        while(keyClipper.Step()) for (int at=keyClipper.DisplayStart;at<keyClipper.DisplayEnd;++at) {
            ImGui::PushID(static_cast<int>(at));
            if (ImGui::SmallButton("x")) deleteKey(here[at]);
            ImGui::SameLine();
            const bool selected = keySelected(here[at]);
            const std::string label=formatTime(here[at].atMs)+"  |  "+describeKey(here[at]);
            if (ImGui::Selectable(label.c_str(), selected,
                                  ImGuiSelectableFlags_DontClosePopups|ImGuiSelectableFlags_AllowDoubleClick,
                                  ImVec2(0,ImGui::GetFrameHeight()))) {
                if (selected)
                    m_selectedKeys.erase(std::remove_if(m_selectedKeys.begin(), m_selectedKeys.end(),
                        [&](const KeyRef& sel) {
                            return sel.layerId == here[at].layerId && sel.effectId == here[at].effectId &&
                                   sel.property == here[at].property &&
                                   std::abs(sel.atMs - here[at].atMs) <= 0.5f;
                        }), m_selectedKeys.end());
                else m_selectedKeys.push_back(here[at]);
                if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    m_selectedKeys={here[at]};
                    m_selected=layerIndexById(here[at].layerId); m_selectedEffectId=here[at].effectId;
                    if(here[at].effectId<0) { m_keyframeProperty=here[at].property; m_keyframeEditorOpen=true; }
                    else m_effectKeyframeProperty=here[at].property;
                    if(host.seek) seekTimeline(host,here[at].atMs);
                }
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::Separator();
        if (ImGui::MenuItem("Ampliar esta region",nullptr,false,!here.empty())) {
            const float span=std::max(50.0f,here.back().atMs-here.front().atMs);
            m_timelineZoom=std::clamp(m_timelineViewWidth*1000/(85*(span+100)),minTimelineZoom(),24.0f);
            m_timelineFocusMs=(here.front().atMs+here.back().atMs)*.5f;
        }
        if (ImGui::MenuItem("Seleccionar todas las claves de esta region")) m_selectedKeys=here;
        if (ImGui::MenuItem("Borrar todas las claves de esta region"))
            for (const KeyRef& ref : here) deleteKey(ref);
        if (!m_selectedKeys.empty() &&
            ImGui::MenuItem(uiText("Delete selected keyframes"), "Supr"))
            deleteSelectedKeys();
        ImGui::EndPopup();
    }
    anchorNextPopup();
    if (ImGui::BeginPopup("##timeline-effect-context")) {
        drawTimelineBlockActions();
        if (Effect* picked = selectedEffect()) {
            Effect& effect = *picked;
            // Un carril por parametro, y solo los que ESE efecto declara:
            // ofrecer un parametro que el efecto no usa es ofrecer una curva
            // que no hace nada.
            const int ownerId = m_effectDragMaster || m_selected < 0 ? -1
                : m_layers[static_cast<std::size_t>(m_selected)].id;
            if(ImGui::MenuItem(uiText("Edit effect curves"))) openEffectCurveDialog(static_cast<EffectProperty>(m_effectKeyframeProperty));
            if (!m_advancedView) {
                if (ImGui::MenuItem(uiText("Enable advanced mode for automation lanes")))
                    requestAdvancedView(true);
            } else if (ImGui::BeginMenu(uiText("Automation lane"))) {
                const FxDescriptor& descriptor = fxOf(effect.type);
                const auto entry = [&](EffectProperty property,
                                       const char* label) {
                    const bool on = automationClipFor(ownerId, effect.id,
                                                      property) != nullptr;
                    if (ImGui::MenuItem(uiText(label), nullptr, on))
                        toggleAutomationClip(ownerId, effect.id, property);
                };
                for(int i=0;i<static_cast<int>(EffectProperty::Count);++i) {
                    const auto p=static_cast<EffectProperty>(i);
                    if(const auto* spec=fxSpecFor(effect.type,p)) if(continuousEffectProperty(effect.type,p)) entry(p,spec->label);
                }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            ImGui::TextDisabled("%s  |  %s", effect.name.c_str(),
                                formatTime(effect.endMs - effect.startMs).c_str());
            if (ImGui::MenuItem(uiText("Enabled"), nullptr, effect.enabled)) {
                effect.enabled = !effect.enabled;
                markDirty();
            }
            if (ImGui::MenuItem(uiText("Move playhead to effect")) && host.seek)
                seekTimeline(host,effect.startMs);
            ImGui::Separator();
            if (ImGui::MenuItem(uiText("Cut"), "Ctrl+X")) {
                copySelectedEffect();
                deleteSelectedEffect();
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::MenuItem(uiText("Copy"), "Ctrl+C"))
                copySelectedEffect();
            if (ImGui::MenuItem(uiText("Paste effect here"), "Ctrl+V", false,
                                m_hasClipboardEffect)) {
                pasteEffectAt(m_timelineContextMs);
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::MenuItem(uiText("Duplicate"), "Ctrl+D")) {
                duplicateSelectedEffect();
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::MenuItem(uiText("Delete"), "Supr")) {
                deleteSelectedEffect();
                ImGui::CloseCurrentPopup();
            }
            // Las claves del efecto. Solo aparecen cuando las hay: un menu
            // con opciones que no pueden hacer nada es ruido.
            if (keyCountOf(ownerId, effect.id) > 0) {
                ImGui::Separator();
                if (!m_selectedKeys.empty() &&
                    ImGui::MenuItem(uiText("Delete selected keyframes")))
                    deleteSelectedKeys();
                char all[96];
                std::snprintf(all, sizeof all, "%s (%d)", uiText("Delete all keyframes"),
                              keyCountOf(ownerId, effect.id));
                if (ImGui::MenuItem(all)) deleteAllKeysOf(ownerId, effect.id);
            }
        }
        ImGui::EndPopup();
    }
    // Fuera del bucle de filas: una fila que ya no se dibuja no puede sostener
    // su propio popup, y el menu se cerraria solo al desplazar la lista.
    anchorNextPopup();
    if (ImGui::BeginPopup("##timeline-context")) {
        if(m_multiLayers.size()<=1) drawTimelineBlockActions();
        if (m_selected >= 0 && m_selected < static_cast<int>(m_layers.size())) {
            ImGui::TextDisabled("%s",
                m_layers[static_cast<std::size_t>(m_selected)].name.c_str());
            ImGui::Separator();
            drawLayerContextMenu(m_selected);
        }
        ImGui::EndPopup();
    }
    anchorNextPopup();
    if(ImGui::BeginPopup("##timeline-master-context")) {drawMasterContextMenu();ImGui::EndPopup();}
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) &&
        !contextClaimed && timelineMouse.x >= origin.x + labelWidth) {
        m_timelineContextMs = static_cast<float>(xTime(timelineMouse.x));
        m_gapContextLayer=-1;
        for(const auto& span:rowSpans)if(timelineMouse.y>=span.top && timelineMouse.y<=span.bottom){m_gapContextLayer=m_layers[span.index].id;break;}
        ImGui::OpenPopup("##timeline-surface-context");
    }
    anchorNextPopup();
    if (ImGui::BeginPopup("##timeline-surface-context")) {
        if(m_gapContextLayer>=0) {
            if(ImGui::MenuItem(uiText("Close this track gap")))closeTrackGaps(m_gapContextLayer,m_timelineContextMs,false);
            if(ImGui::MenuItem(uiText("Close all gaps in this track")))closeTrackGaps(m_gapContextLayer,m_timelineContextMs,true);
            ImGui::Separator();
        }
        drawTimelineBlockActions();
        ImGui::TextDisabled("%s", formatTime(m_timelineContextMs).c_str());
        if (ImGui::MenuItem(uiText("Move playhead here")) && host.seek)
            seekTimeline(host,m_timelineContextMs);
        if (ImGui::MenuItem(uiText("Add marker here"), "M"))
            addMarker(m_timelineContextMs);
        if (ImGui::MenuItem(uiText("Split selected clip here"), "S", false,
                            m_selected >= 0))
            splitLayerAt(m_selected, m_timelineContextMs);
        if (ImGui::MenuItem(uiText("Paste effect here"), "Ctrl+V", false,
                            m_hasClipboardEffect))
            pasteEffectAt(m_timelineContextMs);
        if (ImGui::MenuItem(uiText("Paste layer here"), nullptr, false,
                            m_hasClipboardLayer))
            pasteCopiedAt(m_timelineContextMs);
        ImGui::Separator();
        if (ImGui::MenuItem(uiText("Set export In here"), "I")) {
            m_exportInMs = std::max(0.0f, m_timelineContextMs);
            if (!m_exportRangeSet || m_exportOutMs <= m_exportInMs + 100.0f)
                m_exportOutMs = static_cast<float>(m_durationMs);
            m_exportRangeSet = true;
            markDirty();
        }
        if (ImGui::MenuItem(uiText("Set export Out here"), "O")) {
            m_exportOutMs = std::max(100.0f, m_timelineContextMs);
            if (!m_exportRangeSet || m_exportInMs >= m_exportOutMs - 100.0f)
                m_exportInMs = 0.0f;
            m_exportRangeSet = true;
            markDirty();
        }
        if (ImGui::MenuItem(uiText("Clear export range"), "Shift+X", false,
                            m_exportRangeSet)) {
            m_exportRangeSet = false;
            markDirty();
        }
        ImGui::Separator();
        if (ImGui::MenuItem(uiText("Timeline snap"), nullptr, m_snapToGrid))
            m_snapToGrid = !m_snapToGrid;
        if (ImGui::MenuItem(uiText("Ripple edit"), nullptr, m_rippleEditing))
            m_rippleEditing = !m_rippleEditing;
        if (ImGui::MenuItem(uiText("Fit whole document"))) {
            const float desired = (visibleWidth - labelWidth - 12.0f) /
                std::max(1.0f, static_cast<float>(m_durationMs / 1000.0) * 85.0f);
            // Sin tope inferior fijo: encajar el documento entero significa
            // encajarlo, no encajar los primeros treinta y siete segundos.
            m_timelineZoom = std::clamp(desired, minTimelineZoom(), 24.0f);
            ImGui::SetScrollX(0.0f);
        }
        ImGui::EndPopup();
    }

    if (m_markerDrag >= 0) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) ||
            m_markerDrag >= static_cast<int>(m_markers.size())) {
            if (m_markerDrag >= 0 &&
                m_markerDrag < static_cast<int>(m_markers.size())) {
                const int markerId = m_markers[static_cast<std::size_t>(m_markerDrag)].id;
                std::sort(m_markers.begin(), m_markers.end(),
                          [](const TimelineMarker& a, const TimelineMarker& b) {
                              return a.atMs < b.atMs;
                          });
                for (int index = 0; index < static_cast<int>(m_markers.size()); ++index)
                    if (m_markers[static_cast<std::size_t>(index)].id == markerId) {
                        m_selectedMarker = index;
                        break;
                    }
            }
            m_markerDrag = -1;
        } else {
            double target = xTime(ImGui::GetIO().MousePos.x);
            if (m_snapToGrid && !ImGui::GetIO().KeyAlt) {
                SnapHit hit;
                target = snapTimelineTime(target, -1, magnetThresholdMs,
                                          m_markerDrag, &hit);
                m_snapFeedback = hit;
                m_snapFeedbackActive = hit.target != SnapTarget::None;
            }
            TimelineMarker& marker =
                m_markers[static_cast<std::size_t>(m_markerDrag)];
            const float value = static_cast<float>(target);
            if (std::abs(marker.atMs - value) > 0.01f) {
                marker.atMs = value;
                markDirty();
            }
        }
    }
    // Coger no es mover. La clave se suelta del sitio cuando el raton recorre
    // el umbral de arrastre -el de cualquier control de ImGui-, y desde
    // entonces sigue al raton con el desfase con que se cogio. Antes se movia
    // desde el primer cuadro: con el iman puesto, una clave fuera de la reja
    // saltaba a la reja con solo hacer clic en ella.
    if (m_keyDragLayer >= 0) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_keyDragLayer = -1;
            m_keyDragLive = false;
        } else if (!m_keyDragLive) {
            m_keyDragLive = ImGui::IsMouseDragging(ImGuiMouseButton_Left, -1.0f);
        }
        if (m_keyDragLive && m_keyDragLayer >= 0 &&
            m_keyDragLayer < static_cast<int>(m_layers.size())) {
            Layer& layer = m_layers[static_cast<std::size_t>(m_keyDragLayer)];
            double target = xTime(ImGui::GetIO().MousePos.x) - m_keyDragGrabMs;
            // Mismo iman que los clips: una clave puesta a ojo entre dos beats
            // se oye desalineada aunque se vea centrada.
            if (m_snapToGrid && !ImGui::GetIO().KeyAlt)
                target = snapTimelineTime(target, m_keyDragLayer,
                                          magnetThresholdMs);
            const float to = static_cast<float>(
                std::clamp(target, 0.0, m_durationMs));
            if (std::abs(to - m_keyDragAtMs) > 0.01f) {
                moveLayerKeysAt(layer, m_keyDragAtMs, to);
                retargetSelectedKeys(layer.id, -1, m_keyDragAtMs, to);
                m_keyDragAtMs = to;
            }
        }
    }
    if (m_effectKeyDragMaster || m_effectKeyDragLayer >= 0) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_effectKeyDragMaster = false;
            m_effectKeyDragLayer = -1;
            m_effectKeyDragLive = false;
        } else if (!m_effectKeyDragLive) {
            m_effectKeyDragLive = ImGui::IsMouseDragging(ImGuiMouseButton_Left, -1.0f);
        }
        if (m_effectKeyDragLive &&
            (m_effectKeyDragMaster || m_effectKeyDragLayer >= 0)) {
            std::vector<Effect>* stack = m_effectKeyDragMaster
                ? &m_masterEffects
                : (m_effectKeyDragLayer >= 0 &&
                   m_effectKeyDragLayer < static_cast<int>(m_layers.size())
                    ? &m_layers[static_cast<std::size_t>(m_effectKeyDragLayer)].effects
                    : nullptr);
            const int keyAt = stack ? effectIndexById(*stack, m_selectedEffectId)
                                    : -1;
            if (keyAt >= 0) {
                Effect& effect = (*stack)[static_cast<std::size_t>(keyAt)];
                double target = xTime(ImGui::GetIO().MousePos.x) - m_effectKeyDragGrabMs;
                const int ignoreLayer = m_effectKeyDragMaster
                    ? -1 : m_effectKeyDragLayer;
                if (m_snapToGrid && !ImGui::GetIO().KeyAlt)
                    target = snapTimelineTime(target, ignoreLayer,
                                              magnetThresholdMs);
                const float to = static_cast<float>(std::clamp(
                    target, static_cast<double>(effect.startMs),
                    static_cast<double>(effect.endMs)));
                if (std::abs(to - m_effectKeyDragAtMs) > 0.01f) {
                    for (EffectKeyframe& key : effect.keys)
                        if (std::abs(key.atMs - m_effectKeyDragAtMs) <= 0.5f)
                            key.atMs = to;
                    std::sort(effect.keys.begin(), effect.keys.end(),
                        [](const EffectKeyframe& a, const EffectKeyframe& b) {
                            if (a.atMs != b.atMs) return a.atMs < b.atMs;
                            return static_cast<int>(a.property) <
                                   static_cast<int>(b.property);
                        });
                    retargetSelectedKeys(
                        m_effectKeyDragMaster ? -1
                            : m_layers[static_cast<std::size_t>(m_effectKeyDragLayer)].id,
                        effect.id, m_effectKeyDragAtMs, to);
                    m_effectKeyDragAtMs = to;
                    if (host.seek) seekTimeline(host,to);
                    markDirty();
                }
            }
        }
    }
    if(m_editorialGesture.owner>=0 && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
       (m_editorialGesture.tool==Tool::Slip || m_editorialGesture.tool==Tool::Roll)) {
        auto& gesture=m_editorialGesture;
        const float delta=(ImGui::GetIO().MousePos.x-gesture.mouseX)*1000.f/pixelsPerSecond;
        bool changed=false;
        if(gesture.tool==Tool::Slip) {
            changed=slipMediaClip(gesture.owner,delta-gesture.applied,false);
            if(changed)gesture.applied=delta;
        }else {
            double target=gesture.cutMs+delta;
            if(m_snapToGrid && !ImGui::GetIO().KeyAlt)target=snapTimelineTime(target,layerIndexById(gesture.owner),magnetThresholdMs);
            changed=rollMediaCut(gesture.owner,gesture.neighbor,float(target),false);
        }
        ImGui::SetTooltip("%s: %+.3f s\n%s",uiText(gesture.tool==Tool::Slip?"Slip clip contents":"Roll shared cut"),delta*.001f,uiText("Escape cancels the complete gesture."));
    }
    if (m_layerDrag != TimeEdit::None) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_layerDrag = TimeEdit::None;
        } else if (m_selected >= 0 && m_selected < static_cast<int>(m_layers.size())) {
            Layer& layer = m_layers[static_cast<std::size_t>(m_selected)];
            // Entrada, salida y duracion a la vista mientras recortas: es el
            // numero que estas buscando, y tenerlo que deducir soltando y
            // mirando el inspector convierte cada ajuste en dos gestos.
            // Entrada, salida, duracion, a que se pego y cuanto se ha movido.
            // El desplazamiento importa tanto como la hora: casi siempre lo que
            // se busca es «medio segundo mas tarde», no «en el 00:12.480».
            std::string caption = formatTime(layer.startMs) + "  ->  " +
                formatTime(layer.endMs) + "    (" +
                formatTime(layer.endMs - layer.startMs) + ")";
            if (m_snapFeedbackActive) {
                caption += "\n";
                caption += uiText("snapped to");
                caption += " ";
                caption += snapTargetName(m_snapFeedback.target);
                if (m_snapFeedback.others > 0) {
                    char extra[64];
                    std::snprintf(extra, sizeof extra, "  (+%d %s)",
                                  m_snapFeedback.others, uiText("more nearby"));
                    caption += extra;
                }
            } else if (m_snapToGrid && ImGui::GetIO().KeyAlt) {
                caption += "\n";
                caption += uiText("magnet off while Alt is held");
            }
            const float moved = m_layerDrag == TimeEdit::End
                ? layer.endMs - m_layerDragOriginalEndMs
                : layer.startMs - m_layerDragOriginalStartMs;
            if (std::abs(moved) > 0.5f) {
                char shift[96];
                std::snprintf(shift, sizeof shift, "\n%s %s%s",
                              uiText("moved"), moved > 0.0f ? "+" : "-",
                              formatTime(std::abs(moved)).c_str());
                caption += shift;
            }
            ImGui::SetTooltip("%s", caption.c_str());
            SnapHit hit;
            const TimeRange was{layer.startMs, layer.endMs};
            const TimeRange now = resolveTimeEdit(
                was, m_layerDrag, xTime(ImGui::GetIO().MousePos.x),
                m_layerDragGrabMs, m_selected, magnetThresholdMs,
                m_snapToGrid && !ImGui::GetIO().KeyAlt, &hit);
            // Lo capturado se guarda para pintar la guia mas abajo, cuando ya
            // esta calculado el ancho de la fila y el timeline entero.
            m_snapFeedback = hit;
            m_snapFeedbackActive = hit.target != SnapTarget::None;
            if (m_layerDrag == TimeEdit::Body) {
                // Mover se lleva el contenido. Recortar no, y la diferencia es
                // deliberada: recortar ensena u oculta, mover traslada.
                float delta = now.startMs - was.startMs;
                // EL GRUPO VA CON EL LIDER, el mismo delta. Se acota ANTES de
                // mover al lider por el hueco que le queda al grupo hacia
                // atras: si un seguidor se parara solo en cero, dejaria de ir
                // con los demas y el grupo se descuadraria.
                if (multiSelectionHasOthers(layer.id, -1))
                    delta = std::max(delta, -multiSelectionLeftRoomMs(layer.id, -1));
                layer.startMs = was.startMs + delta;
                layer.endMs = was.endMs + delta;
                shiftLayerContent(layer, delta);
                moveMultiSelectionBy(delta, layer.id, -1);
                if(std::abs(delta)>.001f)markDirty();
            } else {
                applyClipWindow(layer.id,now.startMs,now.endMs,false);
            }
        }
    }

    // Aplicar el arrastre del efecto. Se hace FUERA del bucle de capas porque
    // el raton puede salirse de la fila mientras arrastra y el gesto no debe
    // cortarse por eso.
    // El punto se suelta aunque el raton se haya ido de la fila.
    if (m_autoDrag.active && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        m_autoDrag = AutomationDrag{};
    if (m_effectDrag != TimeEdit::None) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_effectDrag = TimeEdit::None;
            m_effectDragMaster = false;
        } else if (m_selectedEffectId >= 0) {
            std::vector<Effect>* stack = nullptr;
            int ignoreLayer = -1;
            if (m_effectDragMaster) {
                stack = &m_masterEffects;
            } else if (m_selected >= 0 &&
                       m_selected < static_cast<int>(m_layers.size())) {
                stack = &m_layers[static_cast<std::size_t>(m_selected)].effects;
                ignoreLayer = m_selected;
            }
            const int dragAt = stack ? effectIndexById(*stack, m_selectedEffectId)
                                     : -1;
            if (dragAt >= 0) {
                Effect& effect = (*stack)[static_cast<std::size_t>(dragAt)];
                SnapHit hit;
                const TimeRange was{effect.startMs, effect.endMs};
                const TimeRange now = resolveTimeEdit(
                    was, m_effectDrag, xTime(ImGui::GetIO().MousePos.x),
                    m_effectDragGrabMs, ignoreLayer, magnetThresholdMs,
                    m_snapToGrid && !ImGui::GetIO().KeyAlt, &hit);
                m_snapFeedback = hit;
                m_snapFeedbackActive = hit.target != SnapTarget::None;
                if (m_effectDrag == TimeEdit::Body) {
                    const int ownerId = ignoreLayer >= 0
                        ? m_layers[static_cast<std::size_t>(ignoreLayer)].id : -1;
                    float delta = now.startMs - was.startMs;
                    // Si la CAPA del efecto tambien va en el grupo, el
                    // movimiento se lo lleva la capa -que arrastra sus
                    // efectos-, y el efecto no se mueve dos veces.
                    const bool layerInGroup = ownerId >= 0 && isLayerIdMultiSelected(ownerId);
                    const int leaderLayer = layerInGroup ? -1 : ownerId;
                    if (multiSelectionHasOthers(leaderLayer, effect.id))
                        delta = std::max(delta, -multiSelectionLeftRoomMs(leaderLayer, effect.id));
                    if (!layerInGroup) {
                        effect.startMs = was.startMs + delta;
                        effect.endMs = was.endMs + delta;
                        effect.contentClock.shift(delta);
                        // Las claves del efecto viajan con su barra, por lo
                        // mismo que las de la capa viajan con su clip.
                        for (EffectKeyframe& key : effect.keys) key.atMs += delta;
                    }
                    moveMultiSelectionBy(delta, leaderLayer, effect.id);
                } else {
                    freezeEffectTiming(effect);
                    effect.startMs = now.startMs;
                    effect.endMs = now.endMs;
                }
                markDirty();
            }
        }
    }

    const double currentMs = host.positionMs ? host.positionMs() : 0.0;
    const float playhead = timeX(currentMs);
    // Mantener el cabezal a la vista mientras suena. Se centra solo cuando esta
    // a punto de salirse, no en cada frame: reencuadrar continuamente marea y
    // hace imposible leer nada.
    if(m_timelineFocusMs>=0) {
        ImGui::SetScrollX(std::max(0.0f,labelWidth+m_timelineFocusMs*.001f*85*m_timelineZoom-visibleWidth*.5f));
        m_timelineFocusMs=-1;
    } else if (m_followPlayhead && host.playing && host.playing()) {
        const float scroll = ImGui::GetScrollX();
        const float local = playhead - origin.x;
        const float margin = std::max(80.0f, visibleWidth * 0.15f);
        if (local < scroll + margin || local > scroll + visibleWidth - margin)
            ImGui::SetScrollX(std::max(0.0f, local - visibleWidth * 0.5f));
    }
    // La guia del iman. Se pinta ANTES del cabezal para que este quede encima
    // cuando coinciden: el cabezal es la referencia, la guia es la ayuda.
    if (m_snapFeedbackActive && m_layerDrag == TimeEdit::None &&
        m_effectDrag == TimeEdit::None && m_markerDrag < 0)
        m_snapFeedbackActive = false;   // se solto: la guia deja de valer
    if (m_snapFeedbackActive) {
        const float guide = timeX(m_snapFeedback.atMs);
        const ImU32 color = IM_COL32(255, 214, 102, 220);
        // A trazos, para no confundirla con el cabezal ni con un borde de clip.
        for (float y = origin.y; y < origin.y + content.y; y += 10.0f)
            draw->AddLine(ImVec2(guide, y), ImVec2(guide, std::min(y + 6.0f,
                          origin.y + content.y)), color, 1.5f);
        const std::string label = std::string(snapTargetName(m_snapFeedback.target)) +
                                  "  " + formatTime(m_snapFeedback.atMs);
        const ImVec2 size = ImGui::CalcTextSize(label.c_str());
        // El rotulo se coloca al lado que quepa: pegado al borde derecho se
        // saldria del timeline justo cuando mas falta hace leerlo.
        const float boxX = guide + size.x + 14.0f <
                           origin.x + labelWidth + timelineWidth
            ? guide + 6.0f : guide - size.x - 14.0f;
        draw->AddRectFilled(ImVec2(boxX, origin.y + rulerHeight + 2.0f),
                            ImVec2(boxX + size.x + 8.0f,
                                   origin.y + rulerHeight + size.y + 8.0f),
                            IM_COL32(28, 24, 12, 235), 3.0f);
        draw->AddText(ImVec2(boxX + 4.0f, origin.y + rulerHeight + 5.0f),
                      color, label.c_str());
    }
    draw->AddLine(ImVec2(playhead, origin.y), ImVec2(playhead, origin.y + content.y),
                  IM_COL32(255, 81, 89, 255), 2.0f);
    const ImVec2 playheadTriangle[3] = {
        {playhead - 6.0f, origin.y}, {playhead + 6.0f, origin.y},
        {playhead, origin.y + 8.0f},
    };
    draw->AddConvexPolyFilled(playheadTriangle, 3, IM_COL32(255, 81, 89, 255));

    // --- las tijeras del cabezal --------------------------------------------
    //
    // Cortar por donde suena es el gesto mas comun del montaje, y hasta ahora
    // pedia elegir la herramienta tijeras y volver a apuntar a mano justo donde
    // ya estaba la linea roja. Aqui van pegadas al cabezal, con la regla de
    // siempre: si hay algo seleccionado corta eso, y si no, corta todo lo que
    // cruce la linea.
    {
        const ImVec2 at(playhead + 11.0f, origin.y + 9.0f);
        const bool over = hovered &&
            std::abs(ImGui::GetIO().MousePos.x - at.x) <= 7.0f &&
            std::abs(ImGui::GetIO().MousePos.y - at.y) <= 8.0f;
        const ImU32 tone = over ? IM_COL32(255, 232, 232, 255)
                                : IM_COL32(255, 141, 147, 235);
        if (over)
            draw->AddRectFilled(ImVec2(at.x - 7.0f, at.y - 8.0f),
                                ImVec2(at.x + 7.0f, at.y + 8.0f),
                                IM_COL32(70, 26, 30, 220), 3.0f);
        // Dibujadas a mano: dos hojas cruzadas y sus dos anillos. Con una letra
        // en una fuente de 13 pixeles no se leeria que son tijeras.
        draw->AddLine(ImVec2(at.x - 3.5f, at.y - 6.0f),
                      ImVec2(at.x + 3.0f, at.y + 3.0f), tone, 1.6f);
        draw->AddLine(ImVec2(at.x + 3.5f, at.y - 6.0f),
                      ImVec2(at.x - 3.0f, at.y + 3.0f), tone, 1.6f);
        draw->AddCircle(ImVec2(at.x - 3.4f, at.y + 5.0f), 2.4f, tone, 0, 1.4f);
        draw->AddCircle(ImVec2(at.x + 3.4f, at.y + 5.0f), 2.4f, tone, 0, 1.4f);
        if (over) {
            const bool onSelection = !m_multiLayers.empty() ||
                                     !m_multiEffects.empty() ||
                                     m_selected >= 0 || m_selectedEffectId >= 0;
            ImGui::SetTooltip("%s", onSelection
                ? uiText("Cut the selection at the playhead")
                : uiText("Cut everything at the playhead"));
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                cutAtPlayhead();
                playheadScissorsUsed = true;
            }
        }
    }

    if (hovered) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const int row = static_cast<int>((mouse.y - origin.y - rulerHeight) / rowHeight);
        const bool overTimeline = mouse.x >= origin.x + labelWidth;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            // Aqui vivia un segundo arrastre de clip que calculaba la capa
            // dividiendo la altura entre filas iguales. Ya no lo son -una capa
            // desplegada mide mas- y ademas sobraba: el agarre por cuerpo y
            // extremos con iman lo sustituye, y tener dos mecanismos sobre el
            // mismo gesto solo produce peleas entre ellos.
            if (row == 1) {
                double nearestDistance = 10.0;
                const VisualizerEventMarker* nearest = nullptr;
                for (const VisualizerEventMarker& marker : m_eventMarkers) {
                    const double distance = std::abs(timeX(marker.timeMs) - mouse.x);
                    if (distance < nearestDistance) {
                        nearestDistance = distance; nearest = &marker;
                    }
                }
                if (nearest && host.seek) seekTimeline(host,nearest->timeMs);
            }
            if (overTimeline && host.seek && row < 2 && m_tool == Tool::Select &&
                !playheadScissorsUsed) {
                seekTimeline(host,xTime(mouse.x));
                // Empieza un arrastre del cabezal. Hasta ahora un clic saltaba
                // y ya: para recorrer la cancion habia que picar una y otra vez
                // en sitios distintos, que es justo lo que se hacia pesado.
                m_scrubbing = true;
            }
        }
    }
    // El arrastre del cabezal se atiende FUERA del `hovered`: al recorrer la
    // cancion el raton se sale de la banda constantemente, y cortar el gesto
    // por eso lo volveria inutil.
    if (m_scrubbing) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_scrubbing = false;
        } else if (host.seek) {
            seekTimeline(host,xTime(ImGui::GetIO().MousePos.x));
        }
    }

    // --- el cuadro de seleccion ---------------------------------------------
    //
    // Mantener el clic sobre el hueco y arrastrar coge todo lo que el cuadro
    // toque. Es lo que hace falta antes de las tijeras del cabezal: sin una
    // forma de decir «estas y estas», cortar solo lo seleccionado se quedaba en
    // cortar UNA cosa.
    //
    // Empieza solo si el clic no ha caido sobre nada: los clips y los efectos
    // ya se han dibujado este fotograma con sus limites reales, asi que se
    // pregunta a esos limites en vez de deducir la fila por la altura.
    if (hovered && m_tool == Tool::Select && !playheadScissorsUsed &&
        !m_marqueeActive && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        m_layerDrag == TimeEdit::None && m_effectDrag == TimeEdit::None &&
        m_rowDragLayer < 0 && m_markerDrag < 0 && !m_scrubbing) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        bool onSomething = mouse.x < origin.x + labelWidth || mouse.y < contentTop;
        for (const RowSpan& span : rowSpans)
            if (mouse.y >= span.top && mouse.y <= span.bottom &&
                mouse.x >= span.a - 6.0f && mouse.x <= span.b + 6.0f)
                onSomething = true;
        for (const FxSpan& span : fxSpans)
            if (mouse.y >= span.top - 2.0f && mouse.y <= span.bottom + 2.0f &&
                mouse.x >= span.a - 6.0f && mouse.x <= span.b + 6.0f)
                onSomething = true;
        if (!onSomething) {
            m_marqueeActive = true;
            m_marqueeFromX = mouse.x;
            m_marqueeFromY = mouse.y;
            m_marqueeLayersBefore=ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift ? m_multiLayers : std::vector<int>{};
            m_marqueeEffectsBefore=ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift ? m_multiEffects : std::vector<std::pair<int,int>>{};
            clearMultiSelection();m_selectedKeys.clear();
        }
    }
    if (m_marqueeActive) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const float x0 = std::min(m_marqueeFromX, mouse.x);
        const float x1 = std::max(m_marqueeFromX, mouse.x);
        const float y0 = std::min(m_marqueeFromY, mouse.y);
        const float y1 = std::max(m_marqueeFromY, mouse.y);
        draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1),
                            IM_COL32(255, 207, 102, 34), 2.0f);
        draw->AddRect(ImVec2(x0, y0), ImVec2(x1, y1),
                      IM_COL32(255, 207, 102, 190), 2.0f, 0, 1.2f);
        {
            m_marqueeActive = ImGui::IsMouseDown(ImGuiMouseButton_Left);
            m_multiLayers=m_marqueeLayersBefore;m_multiEffects=m_marqueeEffectsBefore;
            // Un clic sin arrastre no es un cuadro: es un clic en el hueco, y
            // lo que hace es deseleccionar.
            if (x1 - x0 >= 4.0f || y1 - y0 >= 4.0f) {
                const auto touches = [&](float a, float b, float top, float bottom) {
                    return a <= x1 && b >= x0 && top <= y1 && bottom >= y0;
                };
                for (const RowSpan& span : rowSpans)
                    if (touches(span.a, span.b, span.top, span.bottom) && !isLayerIdMultiSelected(m_layers[span.index].id))
                        m_multiLayers.push_back(
                            m_layers[static_cast<std::size_t>(span.index)].id);
                for (const FxSpan& span : fxSpans)
                    if (touches(span.a, span.b, span.top, span.bottom) && !isEffectMultiSelected(span.layer<0 ? -1 : m_layers[span.layer].id,effectIdAt(span.layer,span.fx)))
                        m_multiEffects.emplace_back(
                            span.layer < 0 ? -1
                                : m_layers[static_cast<std::size_t>(span.layer)].id,
                            effectIdAt(span.layer, span.fx));
                // El inspector solo sabe ensenar una cosa: se queda con la
                // primera del cuadro, que ya esta en la lista y por eso no se
                // corta dos veces.
                if (!m_multiLayers.empty()) {
                    m_selected = layerIndexById(m_multiLayers.front());
                    m_selectedEffectId = -1;
                    m_selectedChannel = -1;
                    m_selectedMarker = -1;
                } else if (!m_multiEffects.empty()) {
                    m_selected = m_multiEffects.front().first < 0 ? -1
                        : layerIndexById(m_multiEffects.front().first);
                    m_selectedEffectId = m_multiEffects.front().second;
                    m_effectDragMaster = m_multiEffects.front().first < 0;
                }
                if (!m_multiLayers.empty() || !m_multiEffects.empty()) {
                    char picked[96];
                    std::snprintf(picked, sizeof picked, "%s: %d + %d",
                                  uiText("Selected with the box"),
                                  static_cast<int>(m_multiLayers.size()),
                                  static_cast<int>(m_multiEffects.size()));
                    m_status = picked;
                }
            } else {
                m_selected = -1;
                m_selectedEffectId = -1;
            }
        }
    }
    ImGui::EndChild();
}
