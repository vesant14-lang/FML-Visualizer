#pragma once
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_impl_opengl3.h"
namespace fml {
// A monitor can render during NewFrame, before EndFrame has published newly
// created font textures in PlatformIO.Textures. Upload the textures actually
// referenced by this staged list, without ending or mutating the UI frame.
inline void prepareStagedTextures(const ImDrawList& list) {
    for(const auto& command:list.CmdBuffer) {
        auto* texture=command.TexRef._TexData;
        if(texture && (texture->Status==ImTextureStatus_WantCreate || texture->Status==ImTextureStatus_WantUpdates))
            ImGui_ImplOpenGL3_UpdateTexture(texture);
    }
}
}
