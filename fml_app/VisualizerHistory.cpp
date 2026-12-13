#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../../third_party/json.hpp"
#include <algorithm>
#include <functional>
namespace fml {
namespace {
size_t historyIdentity(const std::string& text) {
    auto j=nlohmann::json::parse(text);
    if(j.contains("layers"))for(auto& l:j["layers"]) {
        const int type=l.value("type",0);
        if(type==0 || type==1 || type==2){l.erase("natural");l.erase("videoDurationMs");}
        if(type==2)l.erase("font");
    }
    return std::hash<std::string>{}(j.dump());
}
}
size_t VisualizerEditor::historyBytes()const {
    size_t bytes=(m_undoStack.capacity()+m_redoStack.capacity())*sizeof(UndoStep);
    for(const auto* steps:{&m_undoStack,&m_redoStack})for(const auto& s:*steps)
        bytes+=s.label.capacity()+s.document.capacity()+s.inversePatch.capacity()+s.forwardPatch.capacity();
    return bytes;
}
void VisualizerEditor::trimHistory() {
    while(m_undoStack.size()>64)m_undoStack.erase(m_undoStack.begin());
    while(m_redoStack.size()>64)m_redoStack.erase(m_redoStack.begin());
    while(historyBytes()>m_historyBudgetBytes) {
        if(!m_undoStack.empty())m_undoStack.erase(m_undoStack.begin());
        else if(!m_redoStack.empty())m_redoStack.erase(m_redoStack.begin());
        else break;
        m_undoStack.shrink_to_fit();m_redoStack.shrink_to_fit();
    }
}
void VisualizerEditor::pushUndoSnapshot(const std::string& label) {
    std::string current=serializeDocumentText();
    if(current==m_undoBaseline)return;
    if(!m_undoBaseline.empty()) {
        UndoStep step;step.label=label;
        try {
            const auto before=nlohmann::json::parse(m_undoBaseline),after=nlohmann::json::parse(current);
            step.inversePatch=nlohmann::json::diff(after,before).dump();
            step.forwardPatch=nlohmann::json::diff(before,after).dump();
            if(step.inversePatch.size()+step.forwardPatch.size()<m_undoBaseline.size()) {
                step.kind=UndoStep::Kind::DocumentPatch;
                step.beforeHash=historyIdentity(m_undoBaseline);step.afterHash=historyIdentity(current);
            } else {step.inversePatch.clear();step.forwardPatch.clear();step.document=m_undoBaseline;}
        }catch(...){step.document=m_undoBaseline;step.inversePatch.clear();step.forwardPatch.clear();}
        m_undoStack.push_back(std::move(step));m_redoStack.clear();
    }
    m_undoBaseline=std::move(current);trimHistory();
}
bool VisualizerEditor::applyHistoryStep(bool forward) {
    auto& source=forward?m_redoStack:m_undoStack;auto& destination=forward?m_undoStack:m_redoStack;
    if(source.empty())return false;
    const UndoStep& step=source.back();const auto label=step.label;
    if(step.kind==UndoStep::Kind::TimeEdit) {
        if(!applyTimeEditStep(step,forward)){m_status=uiText("That step no longer applies");return false;}
        destination.push_back(step);source.pop_back();m_undoBaseline=serializeDocumentText();
    } else {
        const auto current=serializeDocumentText();std::string restored;
        UndoStep reverse;
        try {
            if(step.kind==UndoStep::Kind::DocumentPatch) {
                if(historyIdentity(current)!=(forward?step.beforeHash:step.afterHash))
                    throw std::runtime_error("History does not match the active document");
                restored=nlohmann::json::parse(current).patch(nlohmann::json::parse(forward?step.forwardPatch:step.inversePatch)).dump(2);
                if(historyIdentity(restored)!=(forward?step.afterHash:step.beforeHash))
                    throw std::runtime_error("Invalid history result");
                reverse=step;
            } else {restored=step.document;reverse.label=label;reverse.document=current;}
            destination.reserve(destination.size()+1);
        }catch(const std::exception& error){m_status=std::string(uiText("Could not restore this history step"))+": "+error.what();return false;}
        const int selection=m_selected>=0&&m_selected<int(m_layers.size())?m_layers[m_selected].id:-1;
        const int scope=compoundScope();const int effect=m_selectedEffectId;
        if(!applyDocumentText(restored))return false;
        source.pop_back();destination.push_back(std::move(reverse));m_undoBaseline=std::move(restored);
        m_compoundScope=scope;if(compoundScope()<0)m_compoundScope=-1;
        selectLayer(layerIndexById(selection));m_selectedEffectId=effect;
    }
    trimHistory();m_dirty=true;m_changedSinceSnapshot=false;
    m_status=std::string(uiText(forward?"Redo":"Undo"))+(label.empty()?"":": "+std::string(uiText(label)));
    return true;
}
void VisualizerEditor::undo(){applyHistoryStep(false);}
void VisualizerEditor::redo(){applyHistoryStep(true);}
void VisualizerEditor::drawHistoryControls() {
    if(!ImGui::BeginMenu(uiText("History memory")))return;
    ImGui::Text("%s: %.2f MiB",uiText("Stored operations"),double(historyBytes())/1048576.);
    int limit=int(m_historyBudgetBytes/1048576);
    if(ImGui::SliderInt(uiText("History budget (MiB)"),&limit,1,256)){m_historyBudgetBytes=size_t(limit)*1048576;trimHistory();}
    ImGui::TextWrapped("%s",uiText("Includes undo and redo. The active document baseline is separate. Oldest steps are removed first."));
    ImGui::EndMenu();
}
}
