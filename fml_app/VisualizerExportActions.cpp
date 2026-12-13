#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
#include <cmath>
#define NOMINMAX
#include <windows.h>
#include <powrprof.h>
#pragma comment(lib, "PowrProf.lib")
#pragma comment(lib, "Advapi32.lib")
#pragma comment(lib, "User32.lib")
namespace fml {
namespace {
const char* completionLabel(viz::CompletionAction action) {
    switch(action) {
    case viz::CompletionAction::CloseModule:return uiText("Close visualizer");
    case viz::CompletionAction::Suspend:return uiText("Suspend PC");
    case viz::CompletionAction::Shutdown:return uiText("Shut down PC");
    default:return uiText("Do nothing");
    }
}
// Called only after a successful export and a visible, cancelable countdown.
DWORD requestPower(viz::CompletionAction action) {
    HANDLE token=nullptr;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_ADJUST_PRIVILEGES|TOKEN_QUERY,&token))
        return GetLastError();
    TOKEN_PRIVILEGES requested{},previous{};DWORD size=sizeof(previous);
    requested.PrivilegeCount=1;
    if(!LookupPrivilegeValueW(nullptr,L"SeShutdownPrivilege",&requested.Privileges[0].Luid)) {
        DWORD error=GetLastError();CloseHandle(token);return error;
    }
    requested.Privileges[0].Attributes=SE_PRIVILEGE_ENABLED;
    SetLastError(ERROR_SUCCESS);
    BOOL adjusted=AdjustTokenPrivileges(token,FALSE,&requested,sizeof(previous),&previous,&size);
    DWORD error=GetLastError();
    if(adjusted && error==ERROR_SUCCESS) {
        // Never force-close another application's unsaved work.
        BOOL ok=action==viz::CompletionAction::Suspend
            ? SetSuspendState(FALSE,FALSE,FALSE)
            : ExitWindowsEx(EWX_SHUTDOWN,SHTDN_REASON_MAJOR_APPLICATION|SHTDN_REASON_FLAG_PLANNED);
        error=ok ? ERROR_SUCCESS : GetLastError();
        AdjustTokenPrivileges(token,FALSE,&previous,0,nullptr,nullptr);
    }
    CloseHandle(token);
    return error;
}
}
void VisualizerEditor::drawExportCompletionOptions() {
    if(!ImGui::CollapsingHeader(uiText("After export"))) return;
    ImGui::Checkbox(uiText("Play a sound when finished"),&m_exportCompletion.sound);
    int selected=int(m_exportCompletion.selected);
    const char* names[]={completionLabel(viz::CompletionAction::None),
        completionLabel(viz::CompletionAction::CloseModule),
        completionLabel(viz::CompletionAction::Suspend),
        completionLabel(viz::CompletionAction::Shutdown)};
    if(ImGui::Combo(uiText("Completion action"),&selected,names,4)) {
        m_exportCompletion.selected=viz::CompletionAction(selected);
        m_exportCompletion.confirmed=false;
    }
    if(viz::powerAction(m_exportCompletion.selected)) {
        ImGui::TextWrapped("%s",uiText("Affects the entire PC. Save work in all applications. A 30-second countdown can be cancelled."));
        ImGui::Checkbox(uiText("Authorize this power action for this export only"),&m_exportCompletion.confirmed);
        if(m_dirty) ImGui::TextWrapped("%s",uiText("Save this project first. Power actions are blocked while it has unsaved changes."));
    }
    ImGui::TextWrapped("%s",uiText("Only after success. These options are not stored in the project."));
}
void VisualizerEditor::onExportCompleted() {
    const bool blocked=m_dirty && viz::powerAction(m_exportCompletion.armed);
    if(m_exportCompletion.finish(m_exportResult.ok,m_dirty,ImGui::GetTime()))
        MessageBeep(MB_OK);
    if(blocked) m_status+="  "+std::string(uiText("Power action cancelled: unsaved project."));
}
void VisualizerEditor::drawExportCompletionCountdown() {
    if(!m_exportCompletion.pending) return;
    ImGui::Separator();
    ImGui::Text("%s: %d s",completionLabel(m_exportCompletion.armed),
        std::max(0,int(std::ceil(m_exportCompletion.deadline-ImGui::GetTime()))));
    if(ImGui::Button(uiText("Cancel completion action"))) {
        m_exportCompletion.cancel();return;
    }
    const auto action=m_exportCompletion.tick(ImGui::GetTime(),m_dirty);
    if(action==viz::CompletionAction::None) return;
    m_exportResultOpen=false;
    ImGui::CloseCurrentPopup();
    if(action==viz::CompletionAction::CloseModule) {
        // Reuse Save / Discard / Cancel; never silently discard edits.
        if(m_dirty) m_closeRequested=true;
        else m_open=false;
    } else {
        const DWORD error=requestPower(action);
        if(error) m_status=std::string(uiText("Windows refused the power action"))+" ("+std::to_string(error)+")";
    }
}
}
