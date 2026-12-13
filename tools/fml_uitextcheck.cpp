// Regression for localized widget IDs and the real OpenPopup/BeginPopupModal
// boundary. No SDL window, project, imported assets, or ini files are needed.
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../fml_app/UiText.hpp"
#include "../fml_app/UiPopup.hpp"
#include "../fml_app/VisualizerText.hpp"
#include "../fml_core/VisualClassicFx.hpp"
#include "../fml_core/VisualTextShape.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

static void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

static void popupRegression(fml::UiLanguage language) {
    fml::setUiLanguage(language);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2(1280, 720);
    io.DeltaTime = 1.0f / 60.0f;
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    int visibleFrames = 0;
    for (int frame = 0; frame < 4; ++frame) {
        ImGui::NewFrame();
        ImGui::Begin("import panel");
        if(frame==0) {
            // ImGui exige que el viewport actual sea el de la ventana actual
            // -GetWindowViewport lo comprueba-, asi que el emisor falso se pone
            // en los dos sitios y se devuelve en los dos.
            auto* owner=ImGui::GetCurrentWindow();auto* previous=owner->Viewport;auto* previousCurrent=GImGui->CurrentViewport;
            ImGuiViewportP detached;detached.ID=0x123456;detached.WorkPos={2000,100};detached.WorkSize={800,600};owner->Viewport=&detached;GImGui->CurrentViewport=&detached;
            fml::centerNextModal();
            require(GImGui->NextWindowData.ViewportId==detached.ID && GImGui->NextWindowData.PosVal.x==2400 && GImGui->NextWindowData.PosVal.y==400,"modal was sent behind the detached owner to the main viewport");
            GImGui->NextWindowData.ClearFlags();fml::anchorNextPopup();
            require(GImGui->NextWindowData.ViewportId==detached.ID,"context popup lost its owner viewport");
            GImGui->NextWindowData.ClearFlags();owner->Viewport=previous;GImGui->CurrentViewport=previousCurrent;
        }
        // This is the actual importer pattern: translate the visible title,
        // append the ID, then pass it through the localized modal wrapper.
        const std::string title = fml::uiWindowTitle("Before importing", "psych-song-ask");
        if (frame == 0) ImGui::OpenPopup(title.c_str());
        const bool drawn = ImGui::BeginPopupModal(title.c_str(), nullptr,
                                                   ImGuiWindowFlags_AlwaysAutoResize);
        if (drawn) {
            ++visibleFrames;
            ImGui::TextUnformatted("Stage dependency decision");
            if (frame == 3) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::End();
        ImGui::Render();
    }
    const bool closed = GImGui->OpenPopupStack.empty();
    ImGui::DestroyContext();
    require(visibleFrames == 4 && closed,
        std::string(language == fml::UiLanguage::Spanish ? "Spanish" : "English") +
        " dependency modal must draw and close, not remain open-but-invisible");
}

// EL MODAL CON "##". OpenPopup("Unsaved changes##fx-close") y
// BeginPopupModal(uiText("Unsaved changes##fx-close")) hacian ids distintos en
// espanol (el hash de ImGui solo se reinicia con "###"), y el modal nunca se
// abria. Ahora los dos pasan por uiText y el modal se dibuja en los dos idiomas.
static void hiddenIdPopupRegression(fml::UiLanguage language) {
    fml::setUiLanguage(language);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr; io.LogFilename = nullptr;
    io.DisplaySize = ImVec2(1280, 720); io.DeltaTime = 1.0f / 60.0f;
    unsigned char* pixels = nullptr; int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    int visible = 0;
    for (int frame = 0; frame < 3; ++frame) {
        ImGui::NewFrame();
        ImGui::Begin("chart editor");
        if (frame == 0) ImGui::OpenPopup("Unsaved changes##fx-close");
        if (ImGui::BeginPopupModal("Unsaved changes##fx-close", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ++visible;
            if (frame == 2) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::End();
        ImGui::Render();
    }
    ImGui::DestroyContext();
    require(visible == 3, std::string(language == fml::UiLanguage::Spanish ? "Spanish" : "English") +
        ": a modal opened with a \"##\" id must draw in both languages");
}

static void labelRegressions() {
    fml::setUiLanguage(fml::UiLanguage::Spanish);
    const std::vector<std::pair<std::string, std::string>> labels = {
        {"Roll cut", "Ajustar corte"}, // montage command has a different meaning from camera Roll
        {"Antes de importar###psych-song-ask", "Antes de importar###psych-song-ask"},
        {"Before importing###psych-song-ask", "Antes de importar###psych-song-ask"},
        {"Open##song-stage", "Abrir##song-stage"},
        {"Save all##chart", "Guardar todo##chart"}, // existing full-key dictionary entry
        {"song controls##stage-camera", "cancion controls##stage-camera"}, // fallback
        {"Unmapped label###song-camera", "Unmapped label###song-camera"},
        {"##song-stage", "##song-stage"},
        {"###song-camera", "###song-camera"},
        {"Open###song##stage", "Abrir###song##stage"}, // preserve the WHOLE suffix
        {"Open##song/path.json", "Abrir##song/path.json"},
        {"songs/stage.json", "songs/stage.json"}, // asset data remains untouched
        {"stage.lua", "stage.lua"},
        {"", ""},
    };
    require(fml::uiText(static_cast<const char*>(nullptr)) == nullptr, "null label changed");
    for (const auto& label : labels) {
        const std::string translated = fml::uiText(label.first);
        require(translated == label.second, "wrong label: " + label.first + " -> " + translated);
        require(std::string(fml::uiText(translated)) == translated,
            "double localization changed the label/ID: " + translated);
        const auto suffix = label.first.find("##");
        if (suffix != std::string::npos)
            require(translated.substr(translated.find("##")) == label.first.substr(suffix),
                "localized hidden ID: " + label.first);
        if (label.first.find("###") != std::string::npos)
            require(ImHashStr(translated.c_str()) == ImHashStr(label.first.c_str()),
                "stable window ID differs between languages: " + label.first);
    }
    // Dynamic labels should not collide simply because their IDs contain
    // words present in the translation dictionary.
    const std::string first = fml::uiText("Open###song-stage");
    const std::string second = fml::uiText("Open###song-camera");
    require(ImHashStr(first.c_str()) != ImHashStr(second.c_str()), "distinct IDs collapsed");
    fml::setUiLanguage(fml::UiLanguage::English);
    for (const auto& label : labels)
        require(std::string(fml::uiText(label.first)) == label.first, "English label changed");
}

// LA COBERTURA. Cada rotulo de widget de fml_app, cada uiText(...) y cada
// mensaje de estado escrito entero tiene que tener PAREJA EXPLICITA en una de
// las dos tablas (UiText.cpp ingles->espanol, VisualizerText.hpp en los dos
// sentidos). Sin pareja, un rotulo ingles se ve en ingles dentro de la
// interfaz espanola (o pasa por la heuristica de palabras sueltas, que no es
// una traduccion) y uno espanol se ve en espanol dentro de la inglesa, y nada
// avisa: esto avisa. Se pasa la raiz de las fuentes como argumento; sin ella
// la regla no corre.
//
// Lo que NO se exige: identificadores (BeginChild/BeginTable/OpenPopup y
// nombres sin espacios con puntos, guiones o camelCase), titulos de ventana
// (Begin: son ids de docking, se traducen con uiWindowTitle), formatos que son
// solo datos ("%s"), rutas y nombres de archivo, y las ventanas de regresion.
static bool identifierLike(const std::string& caption) {
    if (caption.find(' ') != std::string::npos) return false;
    if (caption.find_first_of(".-_/") != std::string::npos) return true;
    for (size_t i = 1; i < caption.size(); ++i)
        if (std::isupper(static_cast<unsigned char>(caption[i])) && std::islower(static_cast<unsigned char>(caption[i - 1])))
            return true;
    return false;
}

// Lee una cadena de literales adyacentes desde `at` (que apunta a la primera
// comilla), deshaciendo los escapes; devuelve la posicion tras la ultima.
static bool readLiterals(const std::string& text, size_t& at, std::string& caption) {
    caption.clear();
    if (at >= text.size() || text[at] != '"') return false;
    while (at < text.size() && text[at] == '"') {
        ++at;
        while (at < text.size() && text[at] != '"') {
            if (text[at] == '\\' && at + 1 < text.size()) {
                const char next = text[at + 1];
                caption.push_back(next == 'n' ? '\n' : next == 't' ? '\t' : next);
                at += 2;
            } else {
                caption.push_back(text[at++]);
            }
        }
        if (at >= text.size()) return false;
        ++at;  // la comilla de cierre
        size_t next = at;
        while (next < text.size() && std::isspace(static_cast<unsigned char>(text[next]))) ++next;
        if (next < text.size() && text[next] == '"') at = next; else break;
    }
    return true;
}

static size_t skipSpaces(const std::string& text, size_t at) {
    while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) ++at;
    return at;
}

static void captionCoverage(const std::filesystem::path& sourceRoot) {
    std::vector<std::filesystem::path> files;
    for (const char* folder : {"src/fml_app", "src/fml_app/chart_editor"})
        for (const auto& entry : std::filesystem::directory_iterator(sourceRoot / folder))
            if ((entry.path().extension() == ".cpp" || entry.path().extension() == ".inl") && entry.path().filename() != "UiText.cpp")
                files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    // Los widgets cuyo primer literal se ve (TextColored lleva el color
    // delante), lo que entra por uiText/uiWindowTitle, y los mensajes de
    // estado escritos enteros.
    static const char* widgets[] = {
        "Button", "SmallButton", "MenuItem", "Checkbox", "Selectable", "BeginCombo", "Combo", "TreeNode", "TreeNodeEx",
        "BeginMenu", "BeginTabItem", "RadioButton", "SliderFloat", "SliderInt", "DragFloat", "DragFloat2", "DragInt",
        "InputDouble", "InputFloat", "InputInt", "InputText", "InputTextWithHint", "SeparatorText", "TextUnformatted",
        "TextWrapped", "TextDisabled", "TextColored", "BulletText", "SetTooltip", "Text", "BeginPopupModal",
        "TableSetupColumn", "CollapsingHeader", "LabelText"};
    static const char* statusNames[] = {"saveStatus", "songStatus", "reloadStatus", "advancedGifStatus", "m_status", "m_recoveryStatus"};
    static const std::regex dataLike("\\.(json|xml|png|lua|hx|ogg|txt|md|ini)\\b");
    const auto isIdentChar = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == ':' || c == '.' || c == '[' || c == ']'; };
    std::string missing;
    int captions = 0, unpaired = 0;
    for (const auto& file : files) {
        std::ifstream input(file, std::ios::binary);
        require(bool(input), "cannot read " + file.u8string());
        const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        const std::string relative = file.lexically_relative(sourceRoot).generic_u8string();
        struct Hit { size_t at; std::string caption; };
        std::vector<Hit> hits;
        // 1) ImGui::Widget( ... "literal"
        for (size_t at = text.find("ImGui::"); at != std::string::npos; at = text.find("ImGui::", at + 7)) {
            size_t p = at + 7, nameEnd = p;
            while (nameEnd < text.size() && (std::isalnum(static_cast<unsigned char>(text[nameEnd])) || text[nameEnd] == '_')) ++nameEnd;
            const std::string name = text.substr(p, nameEnd - p);
            bool known = false;
            for (const char* w : widgets) if (name == w) { known = true; break; }
            if (!known) continue;
            p = skipSpaces(text, nameEnd);
            if (p >= text.size() || text[p] != '(') continue;
            p = skipSpaces(text, p + 1);
            if (name == "TextColored") {
                if (text.compare(p, 7, "ImVec4(") == 0) { p = text.find(')', p); if (p == std::string::npos) continue; ++p; }
                else { while (p < text.size() && isIdentChar(text[p])) ++p; }
                p = skipSpaces(text, p);
                if (p >= text.size() || text[p] != ',') continue;
                p = skipSpaces(text, p + 1);
            }
            if (text.compare(p, 4, "\"%s\"") == 0) {
                const size_t comma = skipSpaces(text, p + 4);
                if (comma < text.size() && text[comma] == ',') p = skipSpaces(text, comma + 1);
            }
            std::string caption;
            if (readLiterals(text, p, caption)) hits.push_back({at, caption});
        }
        // 2) uiText("...") y uiWindowTitle("...")
        for (const char* head : {"uiText(", "uiWindowTitle("}) {
            const size_t len = std::strlen(head);
            for (size_t at = text.find(head); at != std::string::npos; at = text.find(head, at + len)) {
                if (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_')) continue;
                size_t p = skipSpaces(text, at + len);
                std::string caption;
                if (readLiterals(text, p, caption)) hits.push_back({at, caption});
            }
        }
        // 3) estado = "..."; y setStatus("..."): solo si el literal es la
        //    sentencia entera ("saved " + id es un uiFormat pendiente).
        for (const char* name : statusNames) {
            const size_t len = std::strlen(name);
            for (size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + len)) {
                if (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_')) continue;
                size_t p = skipSpaces(text, at + len);
                if (p >= text.size() || text[p] != '=' || (p + 1 < text.size() && text[p + 1] == '=')) continue;
                p = skipSpaces(text, p + 1);
                std::string caption;
                if (!readLiterals(text, p, caption)) continue;
                p = skipSpaces(text, p);
                if (p < text.size() && text[p] == ';') hits.push_back({at, caption});
            }
        }
        for (size_t at = text.find("setStatus("); at != std::string::npos; at = text.find("setStatus(", at + 10)) {
            size_t p = skipSpaces(text, at + 10);
            std::string caption;
            if (!readLiterals(text, p, caption)) continue;
            p = skipSpaces(text, p);
            if (p < text.size() && text[p] == ')') hits.push_back({at, caption});
        }
        std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.at < b.at; });
        for (const Hit& hit : hits) {
            std::string caption = hit.caption;
            const auto hidden = caption.find("##");
            if (hidden != std::string::npos) caption = caption.substr(0, hidden);
            if (caption.size() < 3 || caption[0] == '%') continue;
            bool prose = false;
            for (size_t i = 0, run = 0; i < caption.size() && !prose; ++i)
                run = std::isalpha(static_cast<unsigned char>(caption[i])) ? run + 1 : 0, prose = run >= 3;
            if (!prose || identifierLike(caption) || std::regex_search(caption, dataLike)) continue;
            if (caption.find("Aa Bb") != std::string::npos) continue;  // muestras de fuente
            if (caption.size() > 11 && caption.compare(caption.size() - 11, 11, " regression") == 0) continue;
            ++captions;
            if (fml::uiTextEntry(caption.c_str()) != nullptr) continue;
            ++unpaired;
            const auto line = 1 + std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(hit.at), '\n');
            if (unpaired <= 40) missing += "\n  " + relative + ":" + std::to_string(line) + ": " + caption.substr(0, 110);
        }
    }
    require(captions > 1500, "the caption scan found almost nothing: the pattern no longer matches the sources");
    require(missing.empty(), "captions without an explicit pairing (" + std::to_string(unpaired) + "):" + missing);
    std::cout << "fml_uitextcheck: " << captions << " captions in " << files.size() << " files, all paired\n";
}

int main(int argc, char** argv) {
    try {
        popupRegression(fml::UiLanguage::Spanish);
        popupRegression(fml::UiLanguage::English);
        hiddenIdPopupRegression(fml::UiLanguage::Spanish);
        hiddenIdPopupRegression(fml::UiLanguage::English);
        labelRegressions();
        for(const char* message:{"Audio exceeds the PCM WAV format limits.",
            "Group and compound GPU cache","Group cache storage","Clear group cache",
            "Reuses identical group and nested compound contents after two matching renders. Animation stays live. Feedback, masks and unsupported callbacks bypass caching. Session setting; no project changes or disk bake.",
            "Waiting for the GPU frame... You can cancel.","Could not read the GPU frame. Export stopped.",
            "Responsive GPU transfer","Yields while a GPU frame is pending. Turn off to use classic transfer; export speed depends on the GPU.",
            "Could not create the export audio file.","Could not write the export audio file.",
            "Could not finish the export audio file.","Could not prepare the export audio block.",
            "Audio mixer returned an incomplete or invalid block.",
            "Export audio is not ready. Wait for loading or remove the audio sources.",
            "Finalizing video file... You can still cancel.","Frames queued for the encoder: %d",
            "Preparing export audio... You can cancel.","Audio or project changed during preparation. Restart the export."}) {
            require(fml::uiTextEntry(message)!=nullptr,"unpaired export audio diagnostic");
            fml::setUiLanguage(fml::UiLanguage::Spanish);
            require(std::string(fml::uiText(message))!=message,"export audio diagnostic remains English in Spanish mode");
            fml::setUiLanguage(fml::UiLanguage::English);
            require(std::string(fml::uiText(message))==message,"export audio diagnostic changed in English mode");
        }
        // uiFormat: el formato entero se traduce y los datos entran despues.
        fml::setUiLanguage(fml::UiLanguage::Spanish);
        require(fml::uiFormat("saved %s/%s", std::string("song"), "hard") == "guardado song/hard", "uiFormat did not translate the whole format");
        require(fml::uiFormat("%s note(s) copied", std::to_string(3)) == "3 nota(s) copiadas", "uiFormat with a number as text");
        require(fml::uiTextEntry("Unsaved changes") != nullptr && fml::uiTextEntry("Ir al beat") != nullptr &&
                fml::uiTextEntry("this caption has no pairing anywhere") == nullptr, "uiTextEntry must report explicit pairings only");
        fml::setUiLanguage(fml::UiLanguage::English);
        require(std::string(fml::uiText("Avanzado###workspace-mode"))=="Advanced###workspace-mode","Spanish-authored toggle is not localized in English");
        require(std::string(fml::uiText("Guardar como..."))=="Save as...","Save As English caption");
        fml::setUiLanguage(fml::UiLanguage::Spanish);
        for(int type=0;type<19;++type) for(const auto& p:fml::fx::classicDetails(type)) if(p.name)
            require(fml::visualizerUiTranslation(p.name,true)!=nullptr,"missing classic control translation: "+std::string(p.name));
        for(const auto& p:fml::viz::textShapeParams()) require(fml::visualizerUiTranslation(p.name,true)!=nullptr,"missing text shape translation");
        std::cout << "fml_uitextcheck: localized IDs and real modal rendering OK (es/en)\n";
        if (argc > 1) captionCoverage(std::filesystem::u8path(argv[1]));
        else std::cout << "fml_uitextcheck: no source root given, caption coverage skipped\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
}
