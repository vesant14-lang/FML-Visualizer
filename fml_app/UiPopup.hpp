// fml_app — Colocar un dialogo modal donde se vea.
//
// POR QUE EXISTE. FML corre con multi-viewport activo (`main.cpp`,
// `ImGuiConfigFlags_ViewportsEnable`). Con eso, ImGui puede sacar una ventana
// —un modal incluido— a una VENTANA DEL SISTEMA propia, y la coloca donde
// estuviera la ultima vez. Si eso cae fuera de la pantalla, el modal existe,
// se lleva el foco y se traga los clics, pero no se ve.
//
// El sintoma no se parece en nada a la causa: el boton que abrio el dialogo
// «no hace nada», y el resto de la ventana tampoco responde. Costo una noche
// entera diagnosticarlo en el lanzador -el overlay de NVIDIA detectaba la
// ventana nueva y el usuario no la veia por ningun lado-.
//
// COMO SE USA. Justo antes de CADA `BeginPopupModal`:
//
//     centerNextModal();
//     if (ImGui::BeginPopupModal(...)) { ... }
//
// Ancla al viewport DEL EMISOR y centra. Forzar el principal deja los avisos
// detras del visualizador cuando este vive en otra ventana nativa.
#pragma once

#include "../../third_party/imgui/imgui.h"

namespace fml {

// `width` en pixeles logicos; 0 = que ImGui la mida sola.
inline void centerNextModal(float width = 0.0f) {
    const ImGuiViewport* viewport = ImGui::GetWindowViewport();
    ImGui::SetNextWindowPos(
        ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f,
               viewport->WorkPos.y + viewport->WorkSize.y * 0.5f),
        ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    // Lo que de verdad importa: que NO salga a una ventana del sistema propia.
    ImGui::SetNextWindowViewport(viewport->ID);
    if (width > 0.0f)
        ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Appearing);
}

// Y lo mismo para un popup NORMAL -menu contextual, desplegable de boton-.
//
// Un modal se centra; un menu contextual NO: tiene que salir donde esta el
// raton, o deja de ser contextual. Asi que esto solo hace la mitad que de
// verdad importa: impedir que ImGui lo saque a una ventana del sistema propia
// y lo deje fuera de la pantalla.
//
// Se llama justo antes de CADA `BeginPopup`, igual que `centerNextModal` va
// antes de cada `BeginPopupModal`.
inline void anchorNextPopup() {
    ImGui::SetNextWindowViewport(ImGui::GetWindowViewport()->ID);
}

}  // namespace fml
