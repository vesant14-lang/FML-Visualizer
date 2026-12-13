#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualTextShape.hpp"
#include <algorithm>
#include <cctype>

namespace fml {
void VisualizerEditor::drawTextInspector(Layer& layer,float atMs,VisualizerHost& host) {
    drawTextStyles(layer);

        std::string value = layer.text;
        value.resize(std::max<size_t>(4096, value.size()+1), '\0');
        if (ImGui::InputTextMultiline("##visualizer-text", value.data(), value.size(),
                                      ImVec2(-1.0f, 78.0f))) {
            layer.text.assign(value.c_str());
            layer.textSignature.clear();
            markDirty();
        }
        propertyDrag(layer, LayerProperty::FontSize, uiText("Font size"), atMs,
                     1.0f, 4.0f, 512.0f, "%.0f px");
        int align = std::clamp(layer.textAlign, 0, 2);
        const char* aligns[] = {uiText("Left"), uiText("Centre"), uiText("Right")};
        if (ImGui::Combo(uiText("Align"), &align, aligns, 3)) {
            layer.textAlign = align;
            layer.textSignature.clear();
            markDirty();
        }
        if (ImGui::DragFloat(uiText("Letter spacing"), &layer.textLetterSpacing,
                             0.1f, -20.0f, 60.0f, "%.1f px")) {
            layer.textSignature.clear();
            markDirty();
        }
        if (ImGui::DragFloat(uiText("Box width"), &layer.textFieldWidth, 1.0f,
                             0.0f, 4096.0f, "%.0f px")) {
            layer.textSignature.clear();
            markDirty();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "0 = the label is as wide as its text. With a width, the text "
                "wraps by words."));
        if (layer.textFieldWidth > 0.5f &&
            ImGui::Checkbox(uiText("Wrap by words"), &layer.textWordWrap)) {
            layer.textSignature.clear();
            markDirty();
        }
        ImGui::SeparatorText(uiText("Shape and depth / 2.5D"));
        if(ImGui::Checkbox("Enable text deformation",&layer.textShapeEnabled)) markDirty();
        if(layer.textShapeEnabled) {
            ImGui::TextWrapped("%s",uiText("Warps the rendered label, not individual vector glyphs. Depth is a 2.5D extrusion, not a 3D mesh."));
            if(ImGui::SmallButton("Arc")) {applyPropertyEdit(layer,LayerProperty::TextBend,.45f,atMs);}
            ImGui::SameLine();if(ImGui::SmallButton("Wave")) {applyPropertyEdit(layer,LayerProperty::TextWave,.3f,atMs);}
            ImGui::SameLine();if(ImGui::SmallButton("Depth")) {applyPropertyEdit(layer,LayerProperty::TextDepth,14,atMs);}
            ImGui::SameLine();if(ImGui::SmallButton("Flatten")) {for(int i=0;i<8;++i) applyPropertyEdit(layer,static_cast<LayerProperty>(static_cast<int>(LayerProperty::TextBend)+i),viz::textShapeParams()[i].initial,atMs);}
            for(int i=0;i<8;++i) {const auto& p=viz::textShapeParams()[i];propertyDrag(layer,static_cast<LayerProperty>(static_cast<int>(LayerProperty::TextBend)+i),uiText(p.name),atMs,p.step,p.min,p.max,p.format);}
            if(ImGui::SliderFloat("Extrusion direction",&layer.textDepthAngle,-180,180,"%.1f deg")) markDirty();
            if(ImGui::ColorEdit4("Extrusion colour",layer.textDepthColor.data())) markDirty();
        }
        ImGui::SeparatorText(uiText("Style"));
        // Lo que un editor de imagen da por hecho en un rotulo. Lo que cambia
        // el bitmap invalida la firma; lo que es de dibujo, no hace falta.
        {
            const char* cases[] = {uiText("As typed"), uiText("UPPERCASE"),
                                   uiText("lowercase"), uiText("Title Case")};
            int mode = std::clamp(layer.textCase, 0, 3);
            if (ImGui::Combo(uiText("Case"), &mode, cases, 4)) {
                layer.textCase = mode;
                layer.textSignature.clear();
                markDirty();
            }
            if (ImGui::DragFloat(uiText("Bold"), &layer.textBold, 0.05f, 0.0f, 32.0f, "%.1f px")) {
                layer.textSignature.clear();
                markDirty();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", uiText("Faux bold: the glyph is repeated to the right this many pixels."));
            if (ImGui::DragFloat(uiText("Italic"), &layer.textItalic, 0.005f, -0.5f, 0.5f, "%.2f")) {
                layer.textSignature.clear();
                markDirty();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", uiText("Faux italic: 0.2 is about 11 degrees."));
            if (ImGui::DragFloat(uiText("Line height"), &layer.textLineHeight, 0.01f, 0.25f, 4.0f, "%.2fx")) {
                layer.textSignature.clear();
                markDirty();
            }
        }
        ImGui::SeparatorText(uiText("Fill"));
        if (ImGui::Checkbox(uiText("Gradient"), &layer.textGradientSet)) markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText("The layer colour on top, this one at the bottom."));
        if (layer.textGradientSet) {
            ImGui::SameLine();
            if (ImGui::ColorEdit4("##text-gradient", layer.textGradientColor.data(),
                                  ImGuiColorEditFlags_NoInputs)) markDirty();
        }
        if (ImGui::Checkbox(uiText("Background box"), &layer.textBoxSet)) markDirty();
        if (layer.textBoxSet) {
            ImGui::SameLine();
            if (ImGui::ColorEdit4("##text-box", layer.textBoxColor.data(),
                                  ImGuiColorEditFlags_NoInputs)) markDirty();
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90.0f);
            if (ImGui::DragFloat(uiText("margin"), &layer.textBoxPadding, 0.5f, 0.0f, 200.0f, "%.0f px"))
                markDirty();
        }
        ImGui::SeparatorText(uiText("Drop shadow"));
        if (ImGui::Checkbox(uiText("Shadow"), &layer.textShadow)) {
            layer.textSignature.clear();
            markDirty();
        }
        if (layer.textShadow) {
            ImGui::SameLine();
            if (ImGui::ColorEdit4("##text-shadow", layer.textShadowColor.data(),
                                  ImGuiColorEditFlags_NoInputs)) {
                layer.textSignature.clear();
                markDirty();
            }
            float offset[2] = {layer.textShadowX, layer.textShadowY};
            if (ImGui::DragFloat2(uiText("Shadow offset"), offset, 0.25f, -200.0f, 200.0f, "%.1f px")) {
                layer.textShadowX = offset[0];
                layer.textShadowY = offset[1];
                layer.textSignature.clear();
                markDirty();
            }
            if (ImGui::DragFloat(uiText("Shadow softness"), &layer.textShadowBlur, 0.1f, 0.0f, 64.0f, "%.1f px")) {
                layer.textSignature.clear();
                markDirty();
            }
        }
        ImGui::SeparatorText(uiText("Edge"));
        int border = std::clamp(layer.textBorderStyle, 0, 2);
        const char* borders[] = {uiText("None"), uiText("Drop shadow"),
                                 uiText("Outline")};
        if (ImGui::Combo(uiText("Edge style"), &border, borders, 3)) {
            layer.textBorderStyle = border;
            layer.textSignature.clear();
            markDirty();
        }
        if (layer.textBorderStyle != 0) {
            if (ImGui::DragFloat(uiText("Edge size"), &layer.textBorderSize,
                                 0.1f, 0.0f, 40.0f, "%.1f px")) {
                layer.textSignature.clear();
                markDirty();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", uiText(
                    "0 = automatic, proportional to the font size."));
            if (ImGui::DragFloat(uiText("Edge quality"),
                                 &layer.textBorderQuality, 0.05f, 0.1f, 4.0f,
                                 "%.2f")) {
                layer.textSignature.clear();
                markDirty();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", uiText(
                    "Passes per direction. With one, a thick edge looks "
                    "stepped."));
            if (ImGui::ColorEdit4(uiText("Edge colour"),
                                  layer.textBorderColor.data())) {
                layer.textSignature.clear();
                markDirty();
            }
        }
        ImGui::SeparatorText(uiText("Font"));
        // DE DONDE SALE LA FUENTE: del mod, del sistema, o de una carpeta que
        // elijas. Antes solo del mod, y con dos o tres fuentes por mod eso
        // dejaba el rotulo sin apenas eleccion. El nombre que se ensena es
        // el de la familia, leido de la propia fuente.
        scanSystemFonts();
        scanSavedFonts();
        std::string preview = uiText("No font");
        if (!layer.fontSource.empty()) {
            preview = std::filesystem::u8path(layer.fontSource).filename().u8string();
            for (const FontChoice& choice : m_systemFonts)
                if (choice.source == layer.fontSource) preview = choice.label;
            for (const FontChoice& choice : m_savedFonts)
                if (choice.source == layer.fontSource) preview = choice.label;
        }
        if (ImGui::BeginCombo(uiText("Font"), preview.c_str(),
                              ImGuiComboFlags_HeightLarge)) {
            // Un filtro arriba: la carpeta del sistema trae cientos.
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputTextWithHint("##font-filter", uiText("filter..."),
                                     m_fontFilter.data(), m_fontFilter.size());
            std::string needle(m_fontFilter.data());
            for (char& c : needle) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const auto matches = [&](const std::string& label) {
                if (needle.empty()) return true;
                std::string hay = label;
                for (char& c : hay) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                return hay.find(needle) != std::string::npos;
            };
            const auto pick = [&](const std::string& label, const std::string& source) {
                const bool selected = source == layer.fontSource;
                if (ImGui::Selectable((label + "##" + source).c_str(), selected)) {
                    layer.fontSource = source;
                    layer.textSignature.clear();
                    markDirty();
                }
                if (selected) ImGui::SetItemDefaultFocus();
            };
            ImGui::SeparatorText(uiText("Mod fonts"));
            bool anyMod = false;
            for (const VisualizerAsset& asset : m_modAssets) {
                if (asset.kind != VisualizerAssetKind::Font || !matches(asset.label)) continue;
                anyMod = true;
                pick(asset.label, asset.source);
            }
            if (!anyMod) ImGui::TextDisabled("%s", uiText("none"));
            if (!m_savedFonts.empty()) {
                std::string group;
                for (const FontChoice& choice : m_savedFonts) {
                    if (!matches(choice.label)) continue;
                    if (choice.group != group) {
                        group = choice.group;
                        ImGui::SeparatorText((std::string(uiText("Saved")) + ": " + group).c_str());
                    }
                    pick(choice.label, choice.source);
                }
            }
            ImGui::SeparatorText(uiText("System fonts"));
            int shown = 0;
            for (const FontChoice& choice : m_systemFonts) {
                if (!matches(choice.label)) continue;
                pick(choice.label, choice.source);
                if (++shown >= 400) {
                    ImGui::TextDisabled("%s", uiText("...filter to see the rest"));
                    break;
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::SmallButton(uiText("Add font folder...")) && host.requestFontFolder)
            host.requestFontFolder();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Another mod, a download: the folder is scanned for .ttf/.otf and "
                "its fonts are COPIED into FML's own store, so they stay for every "
                "document without choosing the folder again."));
        if (!m_savedFonts.empty()) {
            ImGui::SameLine();
            if (ImGui::SmallButton(uiText("Open the store")) && host.openPath)
                host.openPath(savedFontsRoot().u8string());
        }
    
}
} // namespace fml
