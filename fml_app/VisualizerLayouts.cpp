#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualLayerEditing.hpp"
#include "../../third_party/imgui/imgui_internal.h"
#include "../../third_party/json.hpp"
#include <fstream>
#include <chrono>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
namespace fml {
namespace {
nlohmann::json readLayouts(const std::filesystem::path& path) {
    std::error_code ec;if(!std::filesystem::is_regular_file(path,ec) || std::filesystem::file_size(path,ec)>131072 || ec)return nlohmann::json::object();
    try{std::ifstream in(path);auto j=nlohmann::json::parse(in);return j.is_object() && j.value("version",0)==1?j:nlohmann::json::object();}catch(...){return nlohmann::json::object();}
}
float layoutValue(const nlohmann::json& value,const char* name,float initial,float low,float high) {
    const auto i=value.find(name);if(i==value.end() || !i->is_number())return initial;
    const float n=i->get<float>();return std::isfinite(n)?std::clamp(n,low,high):initial;
}
}
bool VisualizerEditor::saveNamedWorkspace(const std::string& requested) {
    const auto name=viz::validLayerName(requested);
    if(!name || m_storageRoot.empty()){m_status=uiText("Choose a workspace name and a valid preferences folder.");return false;}
    const auto file=m_storageRoot/"basic-layouts.json";auto root=readLayouts(file);
    if(!root.contains("views") || !root["views"].is_object())root["views"]=nlohmann::json::object();
    auto& views=root["views"];if(views.size()>=32 && !views.contains(*name)){m_status=uiText("Maximum saved workspaces: 32.");return false;}
    views[*name]={{"split",m_basicWorkspaceSplit},{"libraryWidth",m_libraryWidth},{"inspectorWidth",m_inspectorWidth},
        {"libraryVisible",m_libraryVisible},{"inspectorVisible",m_inspectorVisible},{"detached",m_detachedMonitor},
        {"monitorX",m_monitorLayoutPos.x},{"monitorY",m_monitorLayoutPos.y},{"monitorW",m_monitorLayoutSize.x},{"monitorH",m_monitorLayoutSize.y}};
    root["version"]=1;
    std::error_code ec;std::filesystem::create_directories(m_storageRoot,ec);if(ec)return false;
    auto temporary=file;temporary+=L".pending-"+std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count());
    {std::ofstream out(temporary,std::ios::binary);out<<root.dump(2);out.close();if(!out){std::filesystem::remove(temporary,ec);return false;}}
#ifdef _WIN32
    const bool published=MoveFileExW(temporary.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
#else
    std::filesystem::rename(temporary,file,ec);const bool published=!ec;
#endif
    if(!published){std::filesystem::remove(temporary,ec);m_status=uiText("Could not save the workspace layout.");return false;}
    m_layoutsLoaded=false;m_status=uiText("Workspace saved. The composition was not changed.");return true;
}
bool VisualizerEditor::loadNamedWorkspace(const std::string& name) {
    const auto root=readLayouts(m_storageRoot/"basic-layouts.json");
    if(!root.contains("views") || !root["views"].is_object() || !root["views"].contains(name) || !root["views"][name].is_object())return false;
    const auto& v=root["views"][name];
    m_basicWorkspaceSplit=layoutValue(v,"split",.61f,.2f,.8f);
    m_libraryWidth=layoutValue(v,"libraryWidth",270,140,640);m_inspectorWidth=layoutValue(v,"inspectorWidth",310,180,640);
    const auto boolean=[&](const char* key,bool def){const auto i=v.find(key);return i!=v.end() && i->is_boolean()?i->get<bool>():def;};
    m_libraryVisible=boolean("libraryVisible",true);m_inspectorVisible=boolean("inspectorVisible",true);m_detachedMonitor=boolean("detached",false);
    m_monitorLayoutPos={layoutValue(v,"monitorX",80,-20000,20000),layoutValue(v,"monitorY",80,-20000,20000)};
    m_monitorLayoutSize={layoutValue(v,"monitorW",720,240,8192),layoutValue(v,"monitorH",480,180,8192)};
    m_applyLayoutWidths=true;m_applyMonitorLayout=true;
    m_status=uiText("Workspace restored. The composition was not changed.");return true;
}
void VisualizerEditor::drawWorkspaceLayouts() {
    if(!m_layoutsLoaded) {
        m_layoutNames.clear();const auto root=readLayouts(m_storageRoot/"basic-layouts.json");
        if(root.contains("views") && root["views"].is_object())for(const auto& v:root["views"].items())if(v.value().is_object() && m_layoutNames.size()<32)m_layoutNames.push_back(v.key());
        m_layoutsLoaded=true;
    }
    if(ImGui::MenuItem(uiText("Show media panel"),nullptr,m_libraryVisible)){m_libraryVisible=!m_libraryVisible;m_applyLayoutWidths=true;}
    if(ImGui::MenuItem(uiText("Show inspector"),nullptr,m_inspectorVisible)){m_inspectorVisible=!m_inspectorVisible;m_applyLayoutWidths=true;}
    if(ImGui::MenuItem(uiText("Reset basic layout"))) {
        m_libraryVisible=m_inspectorVisible=true;m_libraryWidth=270;m_inspectorWidth=310;m_basicWorkspaceSplit=.61f;
        m_detachedMonitor=false;m_applyLayoutWidths=true;
    }
    ImGui::Separator();
    for(const auto& name:m_layoutNames)if(ImGui::MenuItem(name.c_str()))loadNamedWorkspace(name);
    ImGui::SetNextItemWidth(240);ImGui::InputTextWithHint("##layout-name",uiText("Workspace name"),m_layoutName.data(),m_layoutName.size());
    if(ImGui::Button(uiText("Save current workspace")))saveNamedWorkspace(m_layoutName.data());
}
void VisualizerEditor::configureBasicLayoutColumns() {
    ImGui::TableSetupColumn("library",ImGuiTableColumnFlags_WidthFixed,m_libraryWidth);
    ImGui::TableSetupColumn("canvas",ImGuiTableColumnFlags_WidthStretch|ImGuiTableColumnFlags_NoHide);
    ImGui::TableSetupColumn("inspector",ImGuiTableColumnFlags_WidthFixed,m_inspectorWidth);
    if(m_applyLayoutWidths) {
        ImGui::TableSetColumnWidth(0,m_libraryWidth);ImGui::TableSetColumnWidth(2,m_inspectorWidth);
        ImGui::TableSetColumnEnabled(0,m_libraryVisible);ImGui::TableSetColumnEnabled(2,m_inspectorVisible);m_applyLayoutWidths=false;
    }
}
void VisualizerEditor::captureBasicLayoutColumns() {
    const auto* table=ImGui::GetCurrentTable();if(!table)return;
    m_libraryVisible=table->Columns[0].IsEnabled;m_inspectorVisible=table->Columns[2].IsEnabled;
    if(m_libraryVisible)m_libraryWidth=std::clamp(table->Columns[0].WidthGiven,140.f,640.f);
    if(m_inspectorVisible)m_inspectorWidth=std::clamp(table->Columns[2].WidthGiven,180.f,640.f);
}
void VisualizerEditor::drawBasicWorkspace(VisualizerHost& host,float height) {
    if(!ImGui::BeginTable("##visualizer-workspace",3,ImGuiTableFlags_Resizable|ImGuiTableFlags_BordersInnerV|ImGuiTableFlags_Hideable,{0,height}))return;
    configureBasicLayoutColumns();const ImVec2 size{0,std::max(100.f,height-8)};
    if(ImGui::TableNextColumn()){ImGui::BeginChild("##visualizer-library",size);drawHierarchy(host);ImGui::EndChild();}
    if(ImGui::TableNextColumn()) {
        ImGui::BeginChild("##visualizer-canvas-child",size);
        if(!m_detachedMonitor)drawCanvas(host);else if(ImGui::Button(uiText("Dock monitor")))m_detachedMonitor=false;
        ImGui::EndChild();
    }
    if(ImGui::TableNextColumn()){ImGui::BeginChild("##visualizer-inspector",size);drawInspector(host);ImGui::EndChild();}
    captureBasicLayoutColumns();ImGui::EndTable();
}
void VisualizerEditor::drawDetachedMonitor(VisualizerHost& host) {
    if(!m_detachedMonitor)return;
    ImGui::SetNextWindowSize({720,480},ImGuiCond_FirstUseEver);
    if(m_applyMonitorLayout) {
        const auto* vp=ImGui::GetMainViewport();
        const auto extent=vp->WorkSize;
        m_monitorLayoutSize.x=std::min(m_monitorLayoutSize.x,std::max(240.f,extent.x));m_monitorLayoutSize.y=std::min(m_monitorLayoutSize.y,std::max(180.f,extent.y));
        m_monitorLayoutPos.x=std::clamp(m_monitorLayoutPos.x,vp->WorkPos.x,vp->WorkPos.x+std::max(0.f,extent.x-m_monitorLayoutSize.x));
        m_monitorLayoutPos.y=std::clamp(m_monitorLayoutPos.y,vp->WorkPos.y,vp->WorkPos.y+std::max(0.f,extent.y-m_monitorLayoutSize.y));
        ImGui::SetNextWindowPos(m_monitorLayoutPos);ImGui::SetNextWindowSize(m_monitorLayoutSize);m_applyMonitorLayout=false;
    }
    if(ImGui::Begin("Monitor del visualizador###viz-detached-monitor",&m_detachedMonitor)) {
        m_monitorLayoutPos=ImGui::GetWindowPos();m_monitorLayoutSize=ImGui::GetWindowSize();drawCanvas(host);
    }
    ImGui::End();
}
} // namespace fml
