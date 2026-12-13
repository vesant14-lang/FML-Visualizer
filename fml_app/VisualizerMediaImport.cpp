#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualMediaValidation.hpp"
namespace fml {
bool VisualizerEditor::validateMediaImport(const std::string& source) {
    using P=viz::MediaFileProblem;
    switch(viz::inspectMediaFile(source)) {
    case P::None:return true;
    case P::InvalidPath:m_status=uiText("Media import cancelled: invalid local file path.");break;
    case P::Missing:m_status=uiText("Media import cancelled: the file is missing or is a folder.");break;
    case P::Empty:m_status=uiText("Media import cancelled: the file is empty.");break;
    case P::Unreadable:m_status=uiText("Media import cancelled: the file cannot be read.");break;
    }
    return false;
}
} // namespace fml
