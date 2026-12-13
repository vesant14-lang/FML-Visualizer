#include "../fml_app/Visualizer.hpp"
#include "../fml_app/VisualizerExportAudioJob.hpp"
#include "../fml_app/VisualizerBakeJob.hpp"
#include "../fml_app/UiText.hpp"
#include "../../third_party/json.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../../third_party/imgui/imgui_impl_opengl3.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../../third_party/stb_image_write.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
// Windows GL headers expose legacy macros that collide with numeric test helpers.
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif
#include <thread>
#include "../fml_core/FrameReadbackPixels.hpp"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <chrono>
#include "VisualizerParticleIntegrationChecks.hpp"
#include "VisualizerMotionChecks.hpp"
#include "VisualizerEffectPhaseChecks.hpp"
#include "VisualizerHoverChecks.hpp"
#include "VisualizerEffectAnimationChecks.hpp"
#include "VisualizerCompoundChecks.hpp"
#include "VisualizerCompoundCacheChecks.hpp"
#include "VisualizerCompoundEditingChecks.hpp"
#include "VisualizerSpectrumRoutingChecks.hpp"
#include "VisualizerMaskChecks.hpp"
#include "VisualizerControlChecks.hpp"
#include "VisualizerClipMotionChecks.hpp"
#include "VisualizerCreative50Checks.hpp"
#include "VisualizerRejectedAdvanced.hpp"
#include "VisualizerPreciseEditingChecks.hpp"

namespace fml {
int VisualizerEditor::workspaceCaptureSelfCheck(const std::filesystem::path& outputDirectory) {
    GlRenderer renderer;
    std::string error;
    if(!renderer.init([](const std::string& source){return source;},&error)) {
        std::fprintf(stderr,"Renderer: %s\n",error.c_str()); return 1;
    }
    VisualizerHost host;
    host.renderer=&renderer;
    host.durationMs=[] {return 16000.0;};
    host.positionMs=[&] {return static_cast<double>(m_playheadMs);};
    host.seek=[&](double atMs) {m_playheadMs=static_cast<float>(atMs);};
    host.playing=[] {return false;};
    host.spectrumBands=[](double atMs,size_t count) {
        std::vector<float> bands(count);
        for(size_t index=0;index<count;++index)
            bands[index]=static_cast<float>(.05+.18*std::pow(.5+.5*std::sin(index*.37+atMs*.0008),3));
        return bands;
    };
    if(std::getenv("FML_RC95_CACHE_ONLY")) {
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::EndFrame();
        const int failed=compoundCacheCheck(host,renderer,outputDirectory);renderer.shutdown();return failed;
    }
    if(std::getenv("FML_RC9_ART_ONLY")) {
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();ImGui::EndFrame();
        const int failed=rejectedAdvancedCheck(host,renderer,outputDirectory);renderer.shutdown();return failed;
    }
    resetProject(16000,false);
    m_durationMs=16000; m_fitDurationToContent=false; m_canvasWidth=1280; m_canvasHeight=720;
    m_documentName="DEMO / Orbit - escena de prueba";
    m_tempo={{0,120}};
    m_defaultFont="C:/Windows/Fonts/segoeui.ttf";
    addGradient(); m_layers[0].name="Fondo / degradado";
    m_layers[0].color={{.05f,.14f,.2f,1}}; m_layers[0].gradientColor={{.035f,.02f,.085f,1}};
    addSpectrum(1); m_layers[1].name="Orbit / anillo reactivo";
    m_layers[1].color={{.3f,.85f,1,1}};
    setCanvasAnchor(m_layers[1],5);
    addText(); m_layers[2].text="ORBIT"; m_layers[2].name="Titulo / ORBIT";
    m_layers[2].x=640; m_layers[2].y=330; m_layers[2].fontSize=80;
    m_layers[2].color={{.95f,.97f,1,1}};
    m_layers[2].tracks[static_cast<int>(LayerProperty::Opacity)].keys={{0,0,8,{{.2f,0,.6f,1}}},{1200,1,1},{14000,1,1},{16000,0,1}};
    m_layers[2].tracks[static_cast<int>(LayerProperty::X)].keys={{0,340,1},{2000,520,8,{{.2f,-.3f,.7f,1.3f}}},{6000,740,1},{9000,500,8,{{.3f,0,.7f,1}}},{14000,720,1},{16000,640,1}};
    addText(); m_layers[3].text="FML  /  VISUALIZADOR"; m_layers[3].name="Subtitulo";
    m_layers[3].x=640; m_layers[3].y=400; m_layers[3].fontSize=24; m_layers[3].color={{.4f,.65f,.85f,1}};
    for(auto& layer:m_layers) {layer.startMs=0; layer.endMs=16000;}
    const int rhythm=m_patterns.addPattern("Kick + Snare",2000);
    m_patterns.pattern(rhythm)->lanes={"Kick","Snare","Pulse","Flash"};
    for(int beat=0;beat<4;++beat) {
        m_patterns.addEvent(rhythm,beat*500,beat%2 ? .7f : 1.0f,120,0);
        if(beat%2) m_patterns.addEvent(rhythm,beat*500,.75f,160,1);
    }
    const int rhythmTrack=m_patterns.addTrack(); m_patterns.track(rhythmTrack)->name="Ritmo";
    for(int section=0;section<4;++section) {
        const int clip=m_patterns.place(rhythm,rhythmTrack,section*4000);
        m_patterns.clip(clip)->lengthMs=4000;
    }
    const int accents=m_patterns.addPattern("Acentos / flash",4000);
    m_patterns.addEvent(accents,0,.6f,200,3); m_patterns.addEvent(accents,3000,.35f,150,3);
    const int accentsTrack=m_patterns.addTrack(); m_patterns.track(accentsTrack)->name="Luz";
    m_patterns.place(accents,accentsTrack,4000); m_patterns.place(accents,accentsTrack,12000);
    m_selectedPattern=rhythm; m_selectedPatternTrack=rhythmTrack;
    Effect pulse=makeEffect(EffectType::Pulse,0,16000);
    pulse.name="Pulse / Kick"; pulse.amount=.03f; pulse.patternId=rhythm; pulse.patternLane=0;
    m_layers[2].effects.push_back(pulse);
    m_masterEffects={makeEffect(EffectType::Glow,0,16000)};
    m_masterEffects[0].name="Glow suave";
    m_patterns.pattern(accents)->color={{1,.7f,.25f,1}};
    m_playheadMs=2500; m_selected=1; m_selectedEffectId=-1;
    m_open=true; m_loaded=true; m_hasActiveDocument=true; m_welcomeVisible=false;
    m_resourceReviewOpen=false; m_advancedIntroSeen=true; m_audioAttempted=true; m_transportRestart=false;
    m_dirty=false; m_changedSinceSnapshot=false; m_status="Escena de prueba; espectro sintetico, sin cancion de mod.";
    resetHistory();
    constexpr int width=1600,height=1000;
    int failures=0;
    // La misma escena, como documento: se abre en la app con Archivo >
    // Abrir archivo .fmlviz... y es lo que ensenan las capturas.
    {
        const auto demo=outputDirectory/"demo-orbit.fmlviz";
        std::ofstream output(demo,std::ios::binary|std::ios::trunc);
        if(output) output<<serializeDocumentText()<<'\n';
        std::printf("%s: %s\n",output ? "OK" : "FAIL",demo.u8string().c_str());
        if(!output) ++failures;
    }
    std::string beforeGroupCapture;
    for(int mode=0;mode<13;++mode) {
        if(mode==8 || mode==9) {m_presetWizardOpen=true;m_presetWizardStep=mode==8 ? 0 : 1;}
        if(mode==9) setUiLanguage(UiLanguage::English);
        if(mode==10) m_presetWizardOpen=false;
        if(mode==7) {requestEffectBrowser(true);setUiLanguage(UiLanguage::Spanish);}
        if(mode==11) {
            setUiLanguage(UiLanguage::Spanish);
            beforeGroupCapture=serializeDocumentText();
            const int title=m_layers[2].id;
            applyGroupMove({m_layers[1].id,title},-1,true,"Orbit / composición");
            const int outer=m_layers[m_selected].id;
            applyGroupMove({title},outer,true,"Título / animación");
            selectLayer(layerIndexById(outer));m_inspectorOwner=-2;m_keyframeEditorOpen=false;
            m_leftTabInitialized=false;m_effectTabRequested=false;
            m_basicWorkspaceSplit=.52f;m_timelineZoom=.9f;
        }
        if(mode==12) {
            auto& parent=m_layers[m_selected];parent.scaleX=.72f;parent.scaleY=.53f;parent.rotation=18;parent.x+=55;
            for(auto& l:m_layers) if(l.type==LayerType::Group && l.parentGroupId==parent.id) {l.rotation=-12;l.scaleX=1.1f;l.scaleY=.85f;}
            for(int i=0;i<int(m_layers.size());++i) if(m_layers[i].type==LayerType::Text && m_layers[i].parentGroupId>=0) {
                m_layers[i].textShapeEnabled=false;selectLayer(i);break;
            }
            m_inspectorOwner=-2;m_keyframeEditorOpen=false;
        }
        m_advancedView=mode==1 || mode==2 || mode==6;
        if(mode==6) {
            setUiLanguage(UiLanguage::Spanish);
            m_selected=2; m_multiLayers.clear(); m_selectedKeys.clear(); m_inspectorOwner=-2;
            m_selectedEffectId=m_layers[2].effects.front().id;
            m_advancedPane=3; m_advancedWorkspaceSplit=.30f; m_playheadMs=2500;
        }
        if(mode==2) {
            m_selected=2; m_keyframeProperty=static_cast<int>(LayerProperty::X);
            m_selectedKeys={{m_layers[2].id,-1,m_keyframeProperty,2000}};
            m_advancedPane=2; m_advancedWorkspaceSplit=.30f;
        }
        if(mode==3) {
            m_multiLayers={m_layers[1].id,m_layers[2].id};m_selected=2;
            m_selectedKeys={{m_layers[2].id,-1,static_cast<int>(LayerProperty::X),2000}};
            m_basicWorkspaceSplit=.52f;m_timelineZoom=.55f;
        }
        if(mode==4 || mode==5) {
            m_selected=2;m_multiLayers.clear();m_selectedKeys.clear();m_inspectorOwner=-2;m_keyframeEditorOpen=false;
            m_layers[2].textShapeEnabled=true;m_layers[2].textShape={{.5f,0,1,.1f,0,.15f,0,14}};
            m_layers[2].textGradientSet=true;m_layers[2].textGradientColor={{.1f,.6f,1,1}};
            m_playheadMs=6000;m_timelineZoom=.18f;
            if(mode==5) setUiLanguage(UiLanguage::English);
        }
        for(int frame=0;frame<6;++frame) {
            ImGui_ImplOpenGL3_NewFrame();
            ImGui::GetIO().DisplaySize={static_cast<float>(width),static_cast<float>(height)};
            ImGui::GetIO().DeltaTime=1.0f/60;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0,0},ImGuiCond_Always);
            ImGui::SetNextWindowSize({static_cast<float>(width),static_cast<float>(height)},ImGuiCond_Always);
            draw(host);
            if(mode==10) {ImGui::SetNextWindowPos({520,160});drawEffectHoverPreview(host,EffectType::Bloom);}
            ImGui::SetWindowPos("###fml-visualizer",{0,0},ImGuiCond_Always);
            ImGui::SetWindowSize("###fml-visualizer",{static_cast<float>(width),static_cast<float>(height)},ImGuiCond_Always);
            ImGui::Render();
            renderer.beginFrame(width,height,.035f,.04f,.055f);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            if(frame==5) {
                const auto destination=outputDirectory/(mode==12 ? "hijo-grupo-transformado.png" : mode==11 ? "capas-grupos-timeline.png" : mode==10 ? "effect-hover-preview.png" : mode==9 ? "preset-wizard-english.png" : mode==8 ? "asistente-presets.png" : mode==7 ? "visualizador-efectos.png" : mode==6 ? "visualizador-mixer.png" : mode==5 ? "visualizer-text-english.png" : mode==4 ? "visualizador-texto.png" : mode==3 ? "visualizador-bloques.png" : mode==2 ? "visualizador-curvas.png" : mode ? "visualizador-avanzado.png" : "visualizador-basico.png");
                const bool saved=renderer.screenshot(destination.u8string(),width,height);
                std::printf("%s: %s\n",saved ? "OK" : "FAIL",destination.u8string().c_str());
                if(!saved || m_postprocessFailed) ++failures;
            }
        }
    }
    if(!beforeGroupCapture.empty() && !applyDocumentText(beforeGroupCapture)) ++failures;
    // EL EFECTO PERSPECTIVA, RENDERIZADO. Una foto del plano inclinado con
    // los valores por defecto y otra mas fuerte: es lo que se ve al aplicarlo.
    {
        const auto saved=m_masterEffects;
        for(int variant=0;variant<2;++variant) {
            Effect perspective=makeEffect(EffectType::Perspective,0,16000);
            if(variant==1) { perspective.params[0]=55; perspective.params[1]=0; perspective.params[2]=0; perspective.params[3]=1.0f; }
            m_masterEffects={perspective};
            std::vector<unsigned char> rgba;
            const auto destination=outputDirectory/(variant==0 ? "efecto-perspectiva.png" : "efecto-perspectiva-fuerte.png");
            const bool ok=renderFrameRgba(host,2500,640,360,rgba) && stbi_write_png(destination.u8string().c_str(),640,360,4,rgba.data(),640*4)!=0;
            std::printf("%s: %s\n",ok ? "OK" : "FAIL",destination.u8string().c_str());
            if(!ok) ++failures;
        }
        // Y EL 2.5D: el titulo inclinado como una tarjeta, el anillo al fondo
        // y el subtitulo delante, con la camara en orbita. Es lo que se
        // entiende por 3D: cosas a distinta distancia que se ven en
        // perspectiva y se mueven a distinto ritmo.
        {
            const auto savedLayers=m_layers;
            m_layers[1].depth=700; m_layers[2].tiltX=35; m_layers[2].tiltY=-25; m_layers[3].depth=-250;
            Effect camera=makeEffect(EffectType::Camera3D,0,16000);
            camera.params[0]=22; camera.params[1]=-10; camera.params[2]=0; camera.params[3]=0; camera.params[4]=0;
            m_masterEffects={camera};
            std::vector<unsigned char> rgba;
            const auto destination=outputDirectory/"escena-3d.png";
            const bool ok=renderFrameRgba(host,2500,640,360,rgba) && stbi_write_png(destination.u8string().c_str(),640,360,4,rgba.data(),640*4)!=0;
            std::printf("%s: %s\n",ok ? "OK" : "FAIL",destination.u8string().c_str());
            if(!ok) ++failures;
            m_layers=savedLayers;
        }
        m_masterEffects=saved;
    }
    PropertyKey firstCurve; firstCurve.atMs=0; firstCurve.value=100; firstCurve.easing=8;
    firstCurve.curve={{.25f,-.5f,.75f,1.5f}};
    PropertyKey secondCurve=firstCurve;
    PropertyKey endpoint; endpoint.atMs=1000; endpoint.value=-50;
    const auto originalCurve=firstCurve.curve;
    ImVec2 handlePosition;
    for(int frame=0;frame<7;++frame) {
        auto& input=ImGui::GetIO();
        if(frame==2) input.AddMousePosEvent(handlePosition.x,handlePosition.y);
        if(frame==3) input.AddMouseButtonEvent(ImGuiMouseButton_Left,true);
        if(frame==4) input.AddMousePosEvent(handlePosition.x+25,handlePosition.y+15);
        if(frame==5) input.AddMouseButtonEvent(ImGuiMouseButton_Left,false);
        ImGui_ImplOpenGL3_NewFrame(); ImGui::NewFrame();
        ImGui::SetNextWindowPos({0,0}); ImGui::SetNextWindowSize({640,850});
        ImGui::Begin("Curve gesture regression");
        ImGui::PushID("first"); drawCurveEditor(firstCurve,&endpoint);
        if(frame==1) {
            const auto start=ImGui::GetItemRectMin(),size=ImGui::GetItemRectSize();
            handlePosition={start.x+54+.25f*(size.x-68),
                start.y+size.y-28-(1.5f+1.05f)/3.1f*(size.y-46)};
        }
        ImGui::PopID();
        ImGui::PushID("second"); drawCurveEditor(secondCurve,&endpoint); ImGui::PopID();
        ImGui::End(); ImGui::Render();
    }
    if(firstCurve.curve==originalCurve || secondCurve.curve!=originalCurve) {
        std::fprintf(stderr,"FAIL: Bezier drag did not stay with its active curve.\n"); ++failures;
    } else std::printf("OK: descending/overshoot Bezier handle edits only its own curve.\n");
    const auto verify=[&](bool condition,const char* name) {
        std::printf("%s: %s\n",condition ? "OK" : "FAIL",name);if(!condition) ++failures;
    };
    m_selected=2;m_selectedEffectId=-1;m_keyframeProperty=static_cast<int>(LayerProperty::X);m_advancedView=true;
    auto& graphKeys=m_layers[2].tracks[m_keyframeProperty].keys;
    graphKeys={{1000,100,0},{4000,350,0},{8000,200,0},{12000,600,0}};
    const auto originalGraph=graphKeys;m_curveGraph={};
    m_selectedKeys={{m_layers[2].id,-1,m_keyframeProperty,1000},{m_layers[2].id,-1,m_keyframeProperty,4000}};
    ImVec2 pickedKey;
    for(int frame=0;frame<7;++frame) {
        auto& input=ImGui::GetIO();
        if(frame==2) input.AddMousePosEvent(pickedKey.x,pickedKey.y);
        if(frame==3) input.AddMouseButtonEvent(ImGuiMouseButton_Left,true);
        if(frame==4) input.AddMousePosEvent(pickedKey.x+30,pickedKey.y-20);
        if(frame==5) input.AddMouseButtonEvent(ImGuiMouseButton_Left,false);
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();
        ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({900,680});
        ImGui::Begin("Full track gesture regression");
        drawAutomationGraph(host);
        if(frame==1) {
            pickedKey={m_curveGraph.screenMin.x+(1000-m_curveGraph.start)/m_curveGraph.span*(m_curveGraph.screenMax.x-m_curveGraph.screenMin.x),
                m_curveGraph.screenMax.y-(100-m_curveGraph.low)/(m_curveGraph.high-m_curveGraph.low)*(m_curveGraph.screenMax.y-m_curveGraph.screenMin.y)};
        }
        ImGui::End();ImGui::Render();
    }
    verify(graphKeys[0].atMs>1000 && graphKeys[0].value>100 &&
        std::abs(graphKeys[1].atMs-graphKeys[0].atMs-3000)<.01f && std::abs(graphKeys[1].value-graphKeys[0].value-250)<.001f &&
        graphKeys[2].atMs==8000 && graphKeys[2].value==200,"full-track mouse drag moves only selected keys in time and value");
    // El espectro de la escena SUAVIZA por llamada y sostiene crestas: dos
    // renders del mismo instante no son iguales hasta que esa memoria
    // converge, y eso no es lo que esta prueba mide. Sin memoria, la escena
    // es una funcion del instante y la prueba mide solo el orden de la pila.
    for(auto& layer:m_layers) if(layer.type==LayerType::Spectrum) {layer.spectrumSmoothing=0;layer.spectrumPeakHold=false;}
    Effect grade=makeEffect(EffectType::ColorFilter,0,16000),bloom=makeEffect(EffectType::Bloom,0,16000);
    grade.amount=1;grade.params[0]=.2f;grade.params[1]=1.6f;grade.color={{.7f,.3f,1,1}};
    for(auto* effect:{&grade,&bloom}) {effect->beatSync=false;effect->audioBand=EffectAudioBand::Off;effect->patternId=-1;effect->triggerLaneId=-1;}
    m_orderedEffects=true;m_masterEffects={grade,bloom};
    std::vector<unsigned char> forward,backward,replayed;
    const auto contexts=m_layerPostContexts.size();
    const bool first=renderFrameRgba(host,2500,320,180,forward);
    std::reverse(m_masterEffects.begin(),m_masterEffects.end());
    const bool second=renderFrameRgba(host,2500,320,180,backward);
    std::reverse(m_masterEffects.begin(),m_masterEffects.end());
    const bool third=renderFrameRgba(host,2500,320,180,replayed);
    verify(first && second && third && forward!=backward && forward==replayed,"editor output obeys mixed effect stack order and replay");
    verify(m_layerPostContexts.size()==contexts,"export releases only its own callback contexts");
    const auto document=serializeDocumentText();
    {
        VisualizerEditor roundtrip;
        verify(roundtrip.applyDocumentText(document) && roundtrip.m_orderedEffects,"ordered mode persists");
        auto legacy=nlohmann::json::parse(document);legacy.erase("orderedEffects");
        verify(roundtrip.applyDocumentText(legacy.dump()) && !roundtrip.m_orderedEffects,"old document keeps classic rendering");
        auto oldBloom=makeEffect(EffectType::Bloom,0,5000);
        roundtrip.m_masterEffects={oldBloom};
        auto bloomDocument=nlohmann::json::parse(roundtrip.serializeDocumentText());
        bloomDocument["masterEffects"][0].erase("bloomMultipass");
        verify(roundtrip.applyDocumentText(bloomDocument.dump()) &&
            !roundtrip.m_masterEffects[0].bloomMultipass &&
            roundtrip.creativePassFor(host,roundtrip.m_masterEffects[0],1000).variant<0,
            "legacy Bloom does not silently adopt multipass or reinterpret unused parameters");
    }
    const auto originalLayers=m_layers.size(),originalEffects=m_masterEffects.size();
    m_multiLayers={m_layers[1].id,m_layers[2].id};m_multiEffects={{-1,m_masterEffects[0].id}};
    const auto firstId=m_layers[1].id,secondId=m_layers[2].id;
    const auto firstKeys=m_layers[2].tracks[m_keyframeProperty].keys;
    resetHistory();editTimelineBlock(PatternEdit::Copy,0);editTimelineBlock(PatternEdit::Paste,17000);
    verify(m_layers.size()==originalLayers+2 && m_masterEffects.size()==originalEffects+1 &&
        m_layers[originalLayers].id!=firstId && m_layers[originalLayers+1].id!=secondId &&
        m_layers[originalLayers+1].tracks[m_keyframeProperty].keys[0].atMs==firstKeys[0].atMs+17000,
        "timeline block paste preserves relative offsets, keys and independent identities");
    pushUndoSnapshot("Pegar bloque");undo();
    verify(m_layers.size()==originalLayers && m_masterEffects.size()==originalEffects,"timeline block paste undo");
    m_layers[2].locked=true;
    const auto lockedEffects=m_layers[2].effects;
    if(!lockedEffects.empty()) {
        m_multiLayers.clear();m_multiEffects={{m_layers[2].id,lockedEffects.front().id}};
        moveMultiSelectionBy(100,-1,-1);deleteMultiSelection();
        verify(m_layers[2].effects.size()==lockedEffects.size() && m_layers[2].effects.front().startMs==lockedEffects.front().startMs,
            "group edit respects a locked effect owner");
    }
    // Group regression: identity composition, nesting, animated transform,
    // roundtrip, deep clipboard copies and cascade deletion.
    m_layers[2].locked=false;m_masterEffects.clear();m_layers[2].effects.clear();
    for(auto& layer:m_layers) if(layer.type==LayerType::Spectrum) {
        layer.spectrumTimelineResponse=true;layer.spectrumSmoothing=.85f;
    }
    std::vector<unsigned char> ungrouped,grouped,nested,moved;
    verify(renderFrameRgba(host,2500,320,180,ungrouped),"group baseline render");
    m_multiLayers={m_layers[1].id,m_layers[2].id};groupSelection();
    const int inner=m_layers[m_selected].id;
    verify(m_layers[m_selected].type==LayerType::Group && renderFrameRgba(host,2500,320,180,grouped),"group composition render");
    int groupDifference=0;
    if(grouped.size()==ungrouped.size()) for(size_t i=0;i<grouped.size();++i)
        groupDifference=std::max(groupDifference,std::abs(int(grouped[i])-int(ungrouped[i])));
    else groupDifference=255;
    verify(groupDifference<=2,"identity grouping preserves composition (8-bit rounding tolerance)");
    groupSelection();const int outer=m_layers[m_selected].id;
    verify(renderFrameRgba(host,2500,320,180,nested),"nested group render");
    m_layers[m_selected].tracks[int(LayerProperty::X)].keys={{0,640,1},{5000,1040,1}};
    verify(renderFrameRgba(host,2500,320,180,moved) && moved!=nested,"group keyframes transform its children");
    const auto groupDocument=serializeDocumentText();
    VisualizerEditor groupedCopy;
    verify(groupedCopy.applyDocumentText(groupDocument) && groupedCopy.descendantOf(m_layers[1].id,outer),"group parent and keyframes roundtrip");
    const size_t countBefore=m_layers.size();
    m_multiLayers={outer};editTimelineBlock(PatternEdit::Copy,0);editTimelineBlock(PatternEdit::Paste,20000);
    verify(m_layers.size()==countBefore+4,"clipboard copies nested group and every child once");
    VisualizerEditor pasted;
    verify(pasted.applyDocumentText(serializeDocumentText()),"pasted group has valid remapped identities");
    m_multiLayers={outer,inner};deleteMultiSelection();
    verify(layerIndexById(outer)<0 && layerIndexById(inner)<0 && m_layers.size()==countBefore,
        "multi-delete removes group subtree without orphaning its copy");
    auto malformed=nlohmann::json::parse(serializeDocumentText());
    malformed["layers"][0]["parentGroupId"]=999999;
    const auto stable=serializeDocumentText();
    verify(!applyDocumentText(malformed.dump()) && serializeDocumentText()==stable,"invalid hierarchy rejected without replacing document");
    // Same spectrum instant after a distant sample must be stable, not a
    // memory of how many times the UI happened to draw.
    const int spectrum=std::find_if(m_layers.begin(),m_layers.end(),[](const auto& l){return l.type==LayerType::Spectrum;})-m_layers.begin();
    if(spectrum<int(m_layers.size())) {
        measureSpectrum(host,m_layers[spectrum],2500);const auto bands=m_spectrum;
        measureSpectrum(host,m_layers[spectrum],7000);measureSpectrum(host,m_layers[spectrum],2500);
        verify(bands==m_spectrum,"editor spectrum seek/replay independent of previous frames");
    }
    for(int style=0;style<6;++style) {
        const auto previous=serializeDocumentText();
        const auto previousCount=m_layers.size();const auto previousAudio=m_audioImported;
        const bool previousMode=m_advancedView;
        m_presetWizardStyle=style;m_presetWizardSeconds=12;m_playheadMs=500;
        resetHistory();
        verify(applyVideoPreset() && m_layers.size()>previousCount && m_layers.back().type==LayerType::Group,
            "wizard builds editable layers inside a group");
        verify(m_audioImported==previousAudio && m_advancedView==previousMode,"wizard preserves audio and Basic/Advanced mode");
        const auto created=serializeDocumentText();VisualizerEditor roundtrip;
        verify(roundtrip.applyDocumentText(created),"wizard preset serializes with valid identities");
        std::vector<unsigned char> output;
        syncTextLayers(host);
        verify(renderFrameRgba(host,2500,320,180,output),"wizard preset renders through real effect pipeline");
        const auto file=outputDirectory/("preset-"+std::to_string(style)+".png");
        if(!output.empty()) stbi_write_png(file.u8string().c_str(),320,180,4,output.data(),320*4);
        undo();verify(m_layers.size()==previousCount,"one undo removes the full preset");
        // Clear transient presentation fields before comparing the document.
        verify(applyDocumentText(previous),"restore baseline between preset checks");
    }
    {
        VisualizerEditor guarded;guarded.resetProject(10000,false);guarded.addGameplay();
        guarded.m_export.fromMs=0;guarded.m_export.toMs=5000;
        VisualizerHost source;
        verify(!guarded.exportSourceWarning(source).empty(),"live gameplay cannot masquerade as synchronized offline video");
        int requests=0;double requested=-1;
        source.prepareGameplayExportFrame=[&](double at,std::string&){++requests;requested=at;return true;};
        source.gameplayTexture=[] {return 1u;};source.gameplayTextureWidth=[] {return 320;};source.gameplayTextureHeight=[] {return 180;};
        std::string error;
        verify(guarded.prepareGameplayExport(source,1250,error) && requests==1 && requested==1250,"offline gameplay asks for exact document time");
        source.gameplayTexture=[] {return 0u;};
        verify(!guarded.prepareGameplayExport(source,1500,error),"offline gameplay rejects an absent texture");
        guarded.m_layers[0].visible=false;
        verify(guarded.exportSourceWarning(VisualizerHost{}).empty(),"hidden gameplay does not block unrelated exports");
    }
    for(auto format:{ExportFormat::Mp4,ExportFormat::PngSequence}) {
        VisualizerEditor exporting;exporting.resetProject(10000,false);exporting.addGradient();
        exporting.m_export.format=format;exporting.m_export.folder=outputDirectory;
        exporting.m_export.baseName=format==ExportFormat::Mp4 ? "native-export" : "png-export";
        exporting.m_export.fromMs=0;exporting.m_export.toMs=400;exporting.m_export.fps=10;
        exporting.m_export.width=320;exporting.m_export.height=180;exporting.m_export.bitrateMbps=2;
        exporting.beginExport(host);
        verify(exporting.m_export.running,"editor export starts with independent fixture");
        for(int tick=0;tick<20 && exporting.m_export.running;++tick) exporting.stepExport(host);
        verify(!exporting.m_export.running && exporting.m_exportResult.ok &&
            exporting.m_exportResult.bytes>0 &&
            std::filesystem::exists(exporting.m_exportResult.path),
            format==ExportFormat::Mp4 ? "editor MP4 finalizes and publishes" : "editor PNG sequence finalizes");
        verify(!exporting.m_exportCompletion.pending,"export never arms power actions by default");
        if(!exporting.m_exportResult.ok) std::fprintf(stderr,"Export fixture: %s\n",exporting.m_export.error.c_str());
    }
    #include "VisualizerGroupBakeRenderChecks.inl"
    #include "VisualizerExportAudioChecks.inl"
    #include "VisualizerAudioPreparationChecks.inl"
    #include "VisualizerExportPumpChecks.inl"
    #include "VisualizerReadbackChecks.inl"
    #include "VisualizerEditorHighPriorityChecks.inl"
    failures+=effectPhaseGalleryCheck(host,renderer,outputDirectory);
    failures+=effectAnimationRenderCheck(host,renderer,outputDirectory);
    failures+=compoundRenderCheck(host,renderer,outputDirectory);
    failures+=compoundCacheCheck(host,renderer,outputDirectory);
    failures+=maskRenderCheck(host,renderer,outputDirectory);
    failures+=controlRenderCheck(host,renderer,outputDirectory);
    failures+=clipMotionRenderCheck(host,renderer,outputDirectory);
    failures+=creative50RenderCheck(host,renderer,outputDirectory);
    failures+=rejectedAdvancedCheck(host,renderer,outputDirectory);
    failures+=modernizationRenderCheck(host,renderer,outputDirectory);
    failures+=preciseEditingRenderCheck(host,renderer,outputDirectory);
    releaseLayerResources(&renderer);
    renderer.shutdown();
    return failures;
}
}

int main(int argc,char** argv) {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    if(argc<2 || argc>3 || (argc==3 && std::string(argv[2])!="--models")) {std::fprintf(stderr,"Usage: fml_visualizeruicheck output-directory [--models]\n");return 2;}
    std::error_code error;
    const auto outputDirectory=std::filesystem::u8path(argv[1]);
    if(!std::filesystem::is_directory(outputDirectory,error)) return 2;
    for(const auto* name:{"visualizador-basico.png","visualizador-avanzado.png","visualizador-curvas.png","visualizador-bloques.png","visualizador-texto.png","visualizer-text-english.png","visualizador-mixer.png","efecto-perspectiva.png","efecto-perspectiva-fuerte.png","escena-3d.png","demo-orbit.fmlviz"})
        if(std::filesystem::exists(outputDirectory/name,error)) {
            std::fprintf(stderr,"Refusing to overwrite a previous capture. Choose an empty output directory.\n");return 2;
        }
    if(!SDL_Init(SDL_INIT_VIDEO)) return 1;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);
    SDL_Window* window=SDL_CreateWindow("Visualizer UI regression",1600,1000,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
    if(!window) {SDL_Quit();return 1;}
    SDL_GLContext context=SDL_GL_CreateContext(window);
    if(!context) {SDL_DestroyWindow(window);SDL_Quit();return 1;}
    SDL_GL_MakeCurrent(window,context); SDL_GL_SetSwapInterval(0);
    ImGui::CreateContext(); ImGui::GetIO().IniFilename=nullptr; ImGui::GetIO().LogFilename=nullptr;
    fml::setUiLanguage(fml::UiLanguage::Spanish);
    ImGui::GetIO().Fonts->AddFontFromFileTTF("C:/Windows/Fonts/segoeui.ttf",16);
    if(!ImGui_ImplOpenGL3_Init("#version 330 core")) {
        ImGui::DestroyContext();SDL_GL_DestroyContext(context);SDL_DestroyWindow(window);SDL_Quit();return 1;
    }
    int result=0;
    struct ModelCheck {const char* name;int (fml::VisualizerEditor::*run)(std::string*);};
    const ModelCheck checks[]={
        {"editing phase",&fml::VisualizerEditor::editingPhaseSelfCheck},
        {"modernization",&fml::VisualizerEditor::modernizationSelfCheck},
        {"precise editing",&fml::VisualizerEditor::preciseEditingSelfCheck},
        {"group editing",&fml::VisualizerEditor::groupEditingSelfCheck},
        {"particle editing",&fml::VisualizerEditor::particleEditingSelfCheck},
        {"motion editing",&fml::VisualizerEditor::motionEditingSelfCheck},
        {"hover previews",&fml::VisualizerEditor::hoverPreviewSelfCheck},
        {"effect animation",&fml::VisualizerEditor::effectAnimationSelfCheck},
        {"compound clips",&fml::VisualizerEditor::compoundSelfCheck},
        {"compound editing",&fml::VisualizerEditor::compoundEditingSelfCheck},
        {"spectrum sources",&fml::VisualizerEditor::spectrumRoutingSelfCheck},
        {"layer masks",&fml::VisualizerEditor::maskSelfCheck},
        {"audio parameters and video time",&fml::VisualizerEditor::controlSelfCheck},
        {"clip motion and transitions",&fml::VisualizerEditor::clipMotionSelfCheck},
        {"time edits",&fml::VisualizerEditor::timeEditSelfCheck},
        {"undo",&fml::VisualizerEditor::undoSelfCheck},
        {"triggers",&fml::VisualizerEditor::triggerSelfCheck},
        {"tempo",&fml::VisualizerEditor::tempoSelfCheck},
        {"pattern links",&fml::VisualizerEditor::linkSelfCheck},
        {"sprite sheets",&fml::VisualizerEditor::sheetSelfCheck},
        {"camera 3D",&fml::VisualizerEditor::camera3dSelfCheck},
        {"automation",&fml::VisualizerEditor::automationSelfCheck},
        {"video sync",&fml::VisualizerEditor::videoSelfCheck},
        {"group edits",&fml::VisualizerEditor::groupSelfCheck},
        {"keyframes",&fml::VisualizerEditor::keySelfCheck}
    };
    for(const auto& check:checks) {
        std::printf("RUN: model %s\n",check.name);
        fml::VisualizerEditor isolated;std::string report;
        const int failures=(isolated.*check.run)(&report);
        std::printf("%s: model %s\n%s\n",failures ? "FAIL" : "OK",check.name,report.c_str());
        result+=failures;
    }
    if(argc==2) {
        fml::VisualizerEditor editor;
        result+=editor.workspaceCaptureSelfCheck(outputDirectory);
    }
    ImGui_ImplOpenGL3_Shutdown(); ImGui::DestroyContext();
    SDL_GL_DestroyContext(context); SDL_DestroyWindow(window); SDL_Quit();
    return result ? 1 : 0;
}
