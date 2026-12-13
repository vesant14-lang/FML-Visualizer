// Localizacion de la interfaz. Los textos de datos (charts, eventos, rutas y
// nombres de personajes) no pasan por aqui: solo se traduce la interfaz.
#pragma once

#include "../../third_party/imgui/imgui.h"

#include <cstdio>
#include <filesystem>
#include <string>
#include <type_traits>
#include <utility>

namespace fml {

enum class UiLanguage { Spanish, English };

UiLanguage uiLanguage();
void setUiLanguage(UiLanguage language);
const char* uiLanguageName(UiLanguage language);
bool loadUiLanguage(const std::filesystem::path& path);
bool saveUiLanguage(const std::filesystem::path& path);

// Devuelve un puntero estable para literales traducidos y el texto original
// para cadenas dinamicas o desconocidas.
const char* uiText(const char* english);
const char* uiText(const std::string& english);

// La pareja EXPLICITA de un rotulo (tabla ingles->espanol o bidireccional),
// o nulo. Es lo que comprueba la regla de cobertura: la heuristica de
// palabras sueltas no cuenta como traduccion.
const char* uiTextEntry(const char* caption);

inline std::string uiWindowTitle(const char* english, const char* stableId) {
    return std::string(uiText(english)) + "###" + stableId;
}

// Mensajes con datos dentro. "saved " + id no tiene pareja posible; "saved %s"
// si. El formato se traduce entero y los datos entran despues, en el mismo
// orden en los dos idiomas. Acepta std::string, const char* y numeros.
namespace detail {
inline const char* uiArg(const std::string& value) { return value.c_str(); }
inline const char* uiArg(const char* value) { return value; }
// Solo numeros: una ruta o un objeto colarian basura en el snprintf y esto
// lo convierte en error de compilacion.
template <typename T, typename = typename std::enable_if<std::is_arithmetic<T>::value>::type>
inline T uiArg(T value) { return value; }
}  // namespace detail

template <typename... Args>
inline std::string uiFormat(const char* english, Args&&... args) {
    const char* format = uiText(english);
    const int size = std::snprintf(nullptr, 0, format, detail::uiArg(args)...);
    std::string out(size > 0 ? static_cast<size_t>(size) : 0, '\0');
    if (size > 0) std::snprintf(&out[0], out.size() + 1, format, detail::uiArg(args)...);
    return out;
}

}  // namespace fml

// Dear ImGui recibe muchas etiquetas directamente. Estos wrappers traducen la
// primera etiqueta de cada control sin alterar sus IDs ni sus datos.
namespace ImGui {

template <typename... Args>
inline bool FmlButton(const char* label, Args&&... args) {
    return Button(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlSmallButton(const char* label, Args&&... args) {
    return SmallButton(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlCheckbox(const char* label, Args&&... args) {
    return Checkbox(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlSelectable(const char* label, Args&&... args) {
    return Selectable(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlBeginCombo(const char* label, const char* preview, Args&&... args) {
    return BeginCombo(fml::uiText(label), fml::uiText(preview),
                      std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlCombo(const char* label, Args&&... args) {
    return Combo(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlTreeNode(const char* label, Args&&... args) {
    return TreeNode(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlTreeNodeEx(const char* label, Args&&... args) {
    return TreeNodeEx(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlMenuItem(const char* label, Args&&... args) {
    return MenuItem(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlBeginMenu(const char* label, Args&&... args) {
    return BeginMenu(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlCollapsingHeader(const char* label, Args&&... args) {
    return CollapsingHeader(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlBeginTabItem(const char* label, Args&&... args) {
    return BeginTabItem(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlBeginPopupModal(const char* label, Args&&... args) {
    return BeginPopupModal(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlRadioButton(const char* label, Args&&... args) {
    return RadioButton(fml::uiText(label), std::forward<Args>(args)...);
}
// El id de un popup se traduce en los dos lados o en ninguno. BeginPopupModal
// ya traducia su titulo; OpenPopup recibia el ingles, y con "##" el hash de
// ImGui es de la cadena entera: el modal se abria con un id y se dibujaba con
// otro, y nunca aparecia. Con "###" o "##..." sin rotulo no cambia nada.
template <typename... Args>
inline bool FmlOpenPopup(const char* id, Args&&... args) {
    return OpenPopup(fml::uiText(id), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlOpenPopup(ImGuiID id, Args&&... args) {
    return OpenPopup(id, std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlBeginPopup(const char* id, Args&&... args) {
    return BeginPopup(fml::uiText(id), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlInputText(const char* label, Args&&... args) {
    return InputText(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlInputTextWithHint(const char* label, const char* hint, Args&&... args) {
    return InputTextWithHint(fml::uiText(label), fml::uiText(hint),
                             std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlInputFloat(const char* label, Args&&... args) {
    return InputFloat(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlInputInt(const char* label, Args&&... args) {
    return InputInt(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlDragFloat(const char* label, Args&&... args) {
    return DragFloat(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlDragFloat2(const char* label, Args&&... args) {
    return DragFloat2(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlDragInt(const char* label, Args&&... args) {
    return DragInt(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline bool FmlSliderFloat(const char* label, Args&&... args) {
    return SliderFloat(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline void FmlText(const char* format, Args&&... args) {
    Text(fml::uiText(format), std::forward<Args>(args)...);
}
template <typename... Args>
inline void FmlTextUnformatted(const char* text, Args&&... args) {
    TextUnformatted(fml::uiText(text), std::forward<Args>(args)...);
}
template <typename... Args>
inline void FmlTextDisabled(const char* format, Args&&... args) {
    TextDisabled(fml::uiText(format), std::forward<Args>(args)...);
}
template <typename... Args>
inline void FmlTextWrapped(const char* format, Args&&... args) {
    TextWrapped(fml::uiText(format), std::forward<Args>(args)...);
}
template <typename... Args>
inline void FmlTextColored(const ImVec4& color, const char* format, Args&&... args) {
    TextColored(color, fml::uiText(format), std::forward<Args>(args)...);
}
template <typename... Args>
inline void FmlBulletText(const char* format, Args&&... args) {
    BulletText(fml::uiText(format), std::forward<Args>(args)...);
}
template <typename... Args>
inline void FmlTableSetupColumn(const char* label, Args&&... args) {
    TableSetupColumn(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline void FmlSeparatorText(const char* label, Args&&... args) {
    SeparatorText(fml::uiText(label), std::forward<Args>(args)...);
}
template <typename... Args>
inline void FmlSetTooltip(const char* format, Args&&... args) {
    SetTooltip(fml::uiText(format), std::forward<Args>(args)...);
}

}  // namespace ImGui

#define Button(...) FmlButton(__VA_ARGS__)
#define SmallButton(...) FmlSmallButton(__VA_ARGS__)
#define Checkbox(...) FmlCheckbox(__VA_ARGS__)
#define Selectable(...) FmlSelectable(__VA_ARGS__)
#define BeginCombo(...) FmlBeginCombo(__VA_ARGS__)
#define Combo(...) FmlCombo(__VA_ARGS__)
#define TreeNode(...) FmlTreeNode(__VA_ARGS__)
#define TreeNodeEx(...) FmlTreeNodeEx(__VA_ARGS__)
#define MenuItem(...) FmlMenuItem(__VA_ARGS__)
#define BeginMenu(...) FmlBeginMenu(__VA_ARGS__)
#define CollapsingHeader(...) FmlCollapsingHeader(__VA_ARGS__)
#define BeginTabItem(...) FmlBeginTabItem(__VA_ARGS__)
#define BeginPopupModal(...) FmlBeginPopupModal(__VA_ARGS__)
#define RadioButton(...) FmlRadioButton(__VA_ARGS__)
#define OpenPopup(...) FmlOpenPopup(__VA_ARGS__)
#define BeginPopup(...) FmlBeginPopup(__VA_ARGS__)
#define InputText(...) FmlInputText(__VA_ARGS__)
#define InputTextWithHint(...) FmlInputTextWithHint(__VA_ARGS__)
#define InputFloat(...) FmlInputFloat(__VA_ARGS__)
#define InputInt(...) FmlInputInt(__VA_ARGS__)
#define DragFloat(...) FmlDragFloat(__VA_ARGS__)
#define DragFloat2(...) FmlDragFloat2(__VA_ARGS__)
#define DragInt(...) FmlDragInt(__VA_ARGS__)
#define SliderFloat(...) FmlSliderFloat(__VA_ARGS__)
#define Text(...) FmlText(__VA_ARGS__)
#define TextUnformatted(...) FmlTextUnformatted(__VA_ARGS__)
#define TextDisabled(...) FmlTextDisabled(__VA_ARGS__)
#define TextWrapped(...) FmlTextWrapped(__VA_ARGS__)
#define TextColored(...) FmlTextColored(__VA_ARGS__)
#define BulletText(...) FmlBulletText(__VA_ARGS__)
#define TableSetupColumn(...) FmlTableSetupColumn(__VA_ARGS__)
#define SeparatorText(...) FmlSeparatorText(__VA_ARGS__)
#define SetTooltip(...) FmlSetTooltip(__VA_ARGS__)
