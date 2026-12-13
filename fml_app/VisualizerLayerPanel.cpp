#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
namespace fml {
void VisualizerEditor::drawLayerPanel(VisualizerHost& host) {
    // Las flechas eran U+2191 y U+2193. Si la fuente cargada no trae
    // esos glifos salen como un hueco, y un boton que no se ve es un
    // boton que no existe: por eso «no se podian mover las capas».
    ImGui::BeginDisabled(m_selected < 0);
    if (ImGui::Button(uiText("Up"))) moveSelected(1);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", uiText("Closer to the front"));
    ImGui::SameLine();
    if (ImGui::Button(uiText("Down"))) moveSelected(-1);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", uiText("Further back"));
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(m_selected<0);
    if (ImGui::Button(uiText("Duplicate"))) duplicateSelected();
    ImGui::SameLine();
    if (ImGui::Button(uiText("Delete"))) removeSelected();
    ImGui::EndDisabled();
    ImGui::Separator();

    // El Master es un bus real del arbol, no una configuracion oculta
    // que solo aparece cuando por casualidad no hay nada seleccionado.
    // Sus efectos cuelgan de el igual que los efectos de cada clip.
    ImGui::PushID("master-bus");
    ImGuiTreeNodeFlags masterFlags =
        ImGuiTreeNodeFlags_OpenOnArrow |
        ImGuiTreeNodeFlags_SpanAvailWidth;
    const bool masterSelected = m_selected < 0 &&
        m_selectedChannel < 0 && m_selectedMarker < 0;
    if (masterSelected) masterFlags |= ImGuiTreeNodeFlags_Selected;
    if (m_masterEffects.empty()) masterFlags |= ImGuiTreeNodeFlags_Leaf;
    const bool masterOpen = ImGui::TreeNodeEx(uiText("MASTER / Output"),
                                               masterFlags);
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
        selectLayer(-1);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", uiText(
            "Effects here process every visible layer."));
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* dropped =
                ImGui::AcceptDragDropPayload("FML_VIS_EFFECT");
                dropped && dropped->IsDelivery() && dropped->DataSize==sizeof(int)) {
            const int raw = *static_cast<const int*>(dropped->Data);
            const EffectType type = static_cast<EffectType>(std::clamp(
                raw, 0, fxLastType()));
            const float start=std::clamp(insertAtMs(),0.0f,static_cast<float>(m_durationMs));
            selectLayer(-1);
            m_masterTimelineExpanded=true;
            addEffectTo(m_masterEffects,type,start,
                std::max(start+1.0f,std::min(static_cast<float>(m_durationMs),start+10000.0f)));
        }
        ImGui::EndDragDropTarget();
    }
    if(ImGui::BeginPopupContextItem("##master-actions")) {drawMasterContextMenu();ImGui::EndPopup();}
    if (masterOpen) {
        for (int fx = 0; fx < static_cast<int>(m_masterEffects.size()); ++fx) {
            Effect& effect = m_masterEffects[static_cast<std::size_t>(fx)];
            ImGui::PushID(effect.id);
            if (ImGui::Checkbox("##master-fx-on", &effect.enabled)) markDirty();
            ImGui::SameLine();
            const std::string label = std::to_string(fx + 1) + ". " + effect.name;
            const bool selected = masterSelected &&
                                 m_selectedEffectId == effect.id;
            if (ImGui::Selectable(label.c_str(), selected)) {
                m_selected = -1;
                m_selectedChannel = -1;
                m_selectedMarker = -1;
                m_selectedEffectId = effect.id;
            }
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
    ImGui::Separator();

    const bool busesOpen=ImGui::TreeNodeEx(uiText("BUSES / Shared controls"),
                          ImGuiTreeNodeFlags_SpanAvailWidth);
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText("Top of the layer stack renders in front. Buses only share visibility and opacity."));
    if (busesOpen) {
        for (int channelIndex = 3; channelIndex >= 0; --channelIndex) {
            Channel& channel = m_channels[static_cast<std::size_t>(channelIndex)];
            ImGui::PushID(channelIndex);
            if (ImGui::Checkbox("##channel-enabled", &channel.enabled)) markDirty();
            ImGui::SameLine();
            const std::string busLabel = channel.name + "  -  " +
                std::to_string(static_cast<int>(channel.opacity * 100.0f)) + "%";
            if (ImGui::Selectable(busLabel.c_str(),
                                  m_selectedChannel == channelIndex)) {
                m_selected = -1;
                m_selectedEffectId = -1;
                m_selectedMarker = -1;
                m_selectedChannel = channelIndex;
            }
            // Soltar sobre un bus asigna el activo al bus, pero su capa
            // sigue apareciendo en la pila global: pertenencia y orden
            // de render dejan de estar mezclados visualmente.
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* dropped =
                        ImGui::AcceptDragDropPayload("FML_VIS_ASSET");
                        dropped && dropped->IsDelivery() && dropped->DataSize==sizeof(int)) {
                    const int assetIndex = *static_cast<const int*>(dropped->Data);
                    if (assetIndex >= 0 &&
                        assetIndex < static_cast<int>(m_modAssets.size()))
                        dropModAsset(host,
                            m_modAssets[static_cast<std::size_t>(assetIndex)],
                            -1.0f, -1.0f, channelIndex);
                }
                ImGui::EndDragDropTarget();
            }
            if (ImGui::BeginPopupContextItem("##bus-menu")) {
                if (ImGui::MenuItem(uiText("Enabled"), nullptr,
                                    channel.enabled)) {
                    channel.enabled = !channel.enabled;
                    markDirty();
                }
                if (ImGui::MenuItem(uiText("Reset opacity"))) {
                    channel.opacity = 1.0f;
                    markDirty();
                }
                if (ImGui::MenuItem(uiText("Enable every bus"))) {
                    for (Channel& item : m_channels) item.enabled = true;
                    markDirty();
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        ImGui::TreePop();
    }

    ImGui::SeparatorText(uiText("LAYER STACK - top is front"));
    drawSceneTree(host);
}
} // namespace fml
