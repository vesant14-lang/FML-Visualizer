// Navegador de solo lectura para Song Lab.
//
// SongPanel sigue siendo dueno de autoría/importacion. Este componente solo
// cambia la seleccion que se mira y, por tanto, puede navegar sin mezclar su
// estado con borradores sin guardar. App.selectedSong/selectedDiff continúan
// siendo la unica fuente de verdad compartida con Preview y ChartEditor.
#pragma once

#include "../fml_core/Chart.hpp"
#include "../fml_core/Model.hpp"

#include <functional>
#include <string>

namespace fml {

struct SongBrowserHost {
    ProjectIndex* px = nullptr;
    UniversalChart* chart = nullptr;

    std::function<int()> currentSong;
    std::function<std::string()> currentDifficulty;
    std::function<std::string()> currentVariant;
    std::function<bool()> songLoaded;
    std::function<void(int, const std::string&)> openSong;
    std::function<bool(int, const std::string&, const std::string&)> openSelection;
    std::function<void(int, const std::string&)> openChartEditor;
    std::function<void(int, const std::string&)> openFxEditor;
};

class SongBrowser {
public:
    void draw(SongBrowserHost& host);

private:
    char m_filter[128] = "";
};

}  // namespace fml
