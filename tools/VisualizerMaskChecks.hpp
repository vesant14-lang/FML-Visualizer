#pragma once
namespace fml {
int VisualizerEditor::maskSelfCheck(std::string* report) {
    int failures=0;std::string log;
    const auto check=[&](bool ok,const char* name){log+=(ok ? "PASS: " : "FAIL: ")+std::string(name)+"\n";failures+=!ok;};
    resetProject(10000,false);addText();addText();addText();addAudioTrack(0,"Audio");
    const int a=m_layers[0].id,b=m_layers[1].id,c=m_layers[2].id,audio=m_layers[3].id;
    const auto original=serializeDocumentText();resetHistory();
    check(assignMaskSource(a,b),"link sibling text as mask");
    const auto linked=serializeDocumentText();
    check(nlohmann::json::parse(linked)["version"]==6,"mask documents require format v6");
    undo();check(serializeDocumentText()==original,"link is one undo step");redo();check(serializeDocumentText()==linked,"redo restores mask identity");
    check(!assignMaskSource(a,a) && !assignMaskSource(a,99999) && !assignMaskSource(a,audio),"reject self, missing and audio mask sources");
    check(assignMaskSource(b,c) && !assignMaskSource(c,a),"reject a three-layer reference cycle");
    auto& mask=m_layers[layerIndexById(a)].mask;mask.mode=2;mask.feather=12;mask.amount=.7f;mask.inverted=true;
    m_layers[layerIndexById(b)].maskOnly=true;
    const auto document=serializeDocumentText();
    check(applyDocumentText(document) && serializeDocumentText()==document,"all mask parameters and mask-only flag survive roundtrip");
    m_layers[layerIndexById(a)].locked=true;const auto locked=serializeDocumentText();
    check(!assignMaskSource(a,c) && serializeDocumentText()==locked,"locked owner rejects mask edit atomically");m_layers[layerIndexById(a)].locked=false;
    check(applyGroupMove({a,b,c},-1,true,"Mask set",true),"linked mask set enters a compound together");
    const int group=m_layers[m_selected].id;check(maskLinkError(a,b)==nullptr,"mask links remain valid inside compound");
    duplicateGroup(group);const int copy=m_layers[m_selected].id;int copiedA=-1,copiedB=-1;
    for(const auto& l:m_layers)if(l.parentGroupId==copy){if(l.mask.mode==2)copiedA=l.id;else if(l.maskOnly)copiedB=l.id;}
    check(copiedA>=0 && copiedB>=0 && m_layers[layerIndexById(copiedA)].mask.sourceId==copiedB,"compound duplication remaps internal mask references");
    check(maskLinkError(copiedA,b)!=nullptr,"mask cannot silently cross parent coordinate spaces");
    selectLayer(layerIndexById(group));copySelected();pasteCopiedAt(0);const int pasted=m_layers[m_selected].id;
    bool validPaste=true;for(const auto& l:m_layers)if(l.parentGroupId==pasted && (l.mask.mode==1 || l.mask.mode==2))validPaste &= maskLinkError(l.id,l.mask.sourceId)==nullptr;
    check(validPaste && pasted!=group,"compound clipboard preserves its internal mask graph");
    selectLayer(layerIndexById(group));check(splitLayerAt(m_selected,2000),"split compound containing a mask graph");
    bool validSplit=true;for(const auto& l:m_layers)if(l.mask.mode==1 || l.mask.mode==2)validSplit &= maskLinkError(l.id,l.mask.sourceId)==nullptr;
    check(validSplit,"both split subtrees keep independent valid mask references");
    m_layers[layerIndexById(a)].mask.sourceId=99999;VisualizerHost host;
    check(!exportSourceWarning(host).empty(),"missing mask source blocks export preflight");
    resetProject(10000,false);for(int i=0;i<6;++i)addText();
    for(int i=1;i<5;++i){m_layers[i].mask.mode=1;m_layers[i].mask.sourceId=m_layers[i+1].id;}
    check(!assignMaskSource(m_layers[0].id,m_layers[1].id),"excessive mask chain depth is rejected");
    resetProject(10000,false);addText();m_layers[0].mask.mode=3;m_layers[0].mask.centerX=.25f;m_layers[0].mask.rotation=720;
    const auto shape=serializeDocumentText();check(applyDocumentText(shape) && serializeDocumentText()==shape,"shape geometry and free rotation persist");
    // RC9.6: direct mask channels use the same tracks/undo/clock as layers.
    auto& animated=m_layers[0];animated.startMs=0;animated.endMs=10000;
    animated.tracks[int(LayerProperty::MaskCenterX)].keys={{0,.2f,0},{10000,.8f,0}};
    animated.tracks[int(LayerProperty::MaskRotation)].keys={{0,0,0},{10000,720,0}};
    animated.tracks[int(LayerProperty::MaskAmount)].keys={{0,0,0},{10000,1,0}};
    check(std::abs(evaluatedMask(animated,5000).centerX-.5f)<.0001f &&
          std::abs(evaluatedMask(animated,5000).rotation-360)<.001f,"mask evaluates position and full-turn rotation at exact time");
    const auto animatedDoc=serializeDocumentText();
    check(nlohmann::json::parse(animatedDoc)["version"]==10,"mask animation requires v10 rather than being lost in an old reader");
    check(applyDocumentText(animatedDoc) && serializeDocumentText()==animatedDoc,"animated mask roundtrips all tracks");
    resetHistory();pushUndoSnapshot(uiText("Edit"));toggleProperty(m_layers[0],LayerProperty::MaskFeather,2500);
    // UI commits the dirty edit after the interaction; the low-level toggle
    // deliberately shares that transaction instead of creating another one.
    pushUndoSnapshot(uiText("Edit"));m_changedSinceSnapshot=false;
    const auto keyed=serializeDocumentText();undo();check(serializeDocumentText()==animatedDoc,"mask diamond is undoable");
    redo();check(serializeDocumentText()==keyed,"mask diamond redo restores track");
    auto& curved=m_layers[0].tracks[int(LayerProperty::MaskCenterX)].keys;
    curved[0].easing=2;
    const float beforeCut=evaluatedMask(m_layers[0],7500).centerX;
    check(splitLayerAt(0,4000),"split animated mask layer");
    check(std::abs(evaluatedMask(m_layers[1],7500).centerX-beforeCut)<.00001f,"split retains the full nonlinear mask curve instead of restarting it");
    const float beforeMove=evaluatedMask(m_layers[1],7500).centerX;
    shiftLayerContent(m_layers[1],1000,false);
    check(std::abs(evaluatedMask(m_layers[1],8500).centerX-beforeMove)<.00001f,"mask animation follows content movement");
    auto& feather=m_layers[0].tracks[int(LayerProperty::MaskFeather)].keys;feather={{0,-20,0},{1000,200,0}};
    check(evaluatedMask(m_layers[0],0).feather==0 && evaluatedMask(m_layers[0],1000).feather==64,"animated mask overshoot is clamped to render bounds");
    check(applyDocumentText(shape) && nlohmann::json::parse(serializeDocumentText())["version"]==6,"static masks retain their old format and defaults");
    m_curveHover.owner=m_layers[0].id;m_curveHover.effect=-1;m_curveHover.property=int(LayerProperty::MaskAmount);
    m_curveHover.from.value=m_curveHover.to.value=.25f;m_curvePreviewRendering=true;
    check(evaluatedMask(m_layers[0],500).amount==.25f,"curve hover previews the mask itself");
    m_curvePreviewRendering=false;
    check(evaluatedMask(m_layers[0],500).amount==1 && serializeDocumentText()==shape,"mask hover does not mutate the document or export state");
    resetProject(10000,false);addText();const int maskChild=m_layers[0].id;
    applyGroupMove({maskChild},-1,true,"Mask source group");const int sourceGroup=m_layers[m_selected].id;
    addText();assignMaskSource(m_layers[m_selected].id,sourceGroup);selectLayer(layerIndexById(sourceGroup));
    const auto referenced=serializeDocumentText();ungroupSelected();
    check(serializeDocumentText()==referenced,"ungroup preserves referenced mask-source group atomically");
    if(report)*report=log;return failures;
}

int VisualizerEditor::maskRenderCheck(VisualizerHost& host,GlRenderer& renderer,const std::filesystem::path& dir) {
    int failures=0;const auto check=[&](bool ok,const char* what){std::printf("%s: %s\n",ok ? "OK" : "FAIL",what);failures+=!ok;};
    const auto close=[](const auto& a,const auto& b){if(a.size()!=b.size() || a.empty())return false;for(size_t i=0;i<a.size();++i)if(std::abs(int(a[i])-int(b[i]))>2)return false;return true;};
    VisualizerEditor e;e.resetProject(10000,false);e.m_canvasWidth=e.m_canvasHeight=64;e.m_orderedEffects=true;
    e.addGradient();e.addGradient();e.addGradient();
    for(auto& l:e.m_layers){l.startMs=0;l.endMs=10000;l.x=l.y=32;l.gradientFog=0;l.gradientDriftHz=0;l.fadeInMs=l.fadeOutMs=0;}
    e.m_layers[0].color=e.m_layers[0].gradientColor={{0,0,1,1}};
    e.m_layers[1].color=e.m_layers[1].gradientColor={{1,0,0,1}};
    e.m_layers[2].color=e.m_layers[2].gradientColor={{0,0,0,1}};e.m_layers[2].maskOnly=true;
    const int target=e.m_layers[1].id,source=e.m_layers[2].id;
    std::vector<unsigned char> baseline,alpha,luma,shape,inv,soft,again;
    const auto red=[](const auto& pixels,int x,int y){return pixels[(y*64+x)*4];};
    check(e.renderFrameRgba(host,500,64,64,baseline),"mask baseline render");
    check(e.assignMaskSource(target,source),"GPU link alpha source");
    check(e.renderFrameRgba(host,500,64,64,alpha) && close(alpha,baseline),"opaque black alpha mask reveals target, source is not overlaid");
    e.m_layers[1].mask.mode=2;
    check(e.renderFrameRgba(host,500,64,64,luma) && red(luma,32,32)<3,"black luminance mask hides target");
    e.m_layers[1].mask.inverted=true;
    check(e.renderFrameRgba(host,500,64,64,again) && close(again,baseline),"inverted luminance reveals target");
    e.m_layers[1].mask.inverted=false;e.m_layers[1].mask.mode=1;
    e.m_layers[2].color=e.m_layers[2].gradientColor={{1,1,1,.5f}};
    check(e.renderFrameRgba(host,500,64,64,alpha) && red(alpha,32,32)>120 && red(alpha,32,32)<135,"half-alpha mask multiplies premultiplied RGB and coverage once");
    e.m_layers[1].mask.mode=2;
    check(e.renderFrameRgba(host,500,64,64,luma) && close(alpha,luma),"transparent white luminance retains its coverage");
    auto& m=e.m_layers[1].mask;m.mode=3;m.width=m.height=.5f;
    check(e.renderFrameRgba(host,500,64,64,shape) && red(shape,32,32)>250 && red(shape,3,3)<3,"ellipse reveals centre and hides corners");
    m.inverted=true;
    check(e.renderFrameRgba(host,500,64,64,inv) && red(inv,32,32)<3 && red(inv,3,3)>250,"ellipse inversion reveals the exterior");
    m.inverted=false;m.mode=4;
    check(e.renderFrameRgba(host,500,64,64,shape) && red(shape,20,20)>250 && red(shape,3,3)<3,"rectangle mask");
    // Tiny nonzero feather still uses the reference three passes, with no
    // neighbor taps. Compare directly against the fused zero-feather route.
    for(int mode=1;mode<=4;++mode)for(bool invert:{false,true}) {
        m.mode=mode;m.sourceId=source;m.inverted=invert;m.amount=.63f;m.rotation=27;m.feather=0;
        std::vector<unsigned char> direct,reference;
        bool ok=e.renderFrameRgba(host,500,64,64,direct);m.feather=.001f;
        ok=ok && e.renderFrameRgba(host,500,64,64,reference);
        check(ok && direct==reference,"single-pass mask is byte-identical to zero-tap reference (mode/inversion)");
    }
    m.mode=4;m.inverted=false;m.amount=1;m.rotation=0;m.feather=0;
    e.m_layers[1].tracks[int(LayerProperty::MaskCenterX)].keys={{0,.25f,0},{1000,.75f,0}};
    m.width=.25f;
    check(e.renderFrameRgba(host,0,64,64,alpha) && e.renderFrameRgba(host,1000,64,64,luma) &&
        red(alpha,16,32)>250 && red(luma,16,32)<3 && red(luma,48,32)>250,"direct mask keyframes move actual GPU coverage");
    check(e.renderFrameRgba(host,0,64,64,again) && again==alpha,"animated mask reverse seek is deterministic");
    const auto animatedGpu=e.serializeDocumentText();
    VisualizerEditor reopened;
    check(reopened.applyDocumentText(animatedGpu) && reopened.renderFrameRgba(host,1000,64,64,again) && again==luma,"animated mask GPU coverage survives v10 reload");
    reopened.releaseLayerResources(&renderer);
    // Restore only after these checks: reloading invalidates the local mask reference.
    e.m_layers[1].tracks[int(LayerProperty::MaskCenterX)].keys.clear();m.centerX=.5f;m.width=.5f;
    m.feather=8;
    check(e.renderFrameRgba(host,500,64,64,soft) && soft!=shape && red(soft,15,32)>0 && red(soft,15,32)<255,"mask feather produces partial edge coverage");
    m.amount=0;
    check(e.renderFrameRgba(host,500,64,64,again) && close(again,baseline),"zero mask strength preserves original composition");
    m.amount=1;m.feather=0;m.mode=1;m.sourceId=99999;m.inverted=true;
    check(e.renderFrameRgba(host,500,64,64,again) && red(again,32,32)<3,"missing inverted source fails closed");
    m.sourceId=source;m.inverted=false;e.m_layers[2].color=e.m_layers[2].gradientColor={{1,1,1,1}};
    e.m_layers[2].mask.mode=4;e.m_layers[2].mask.width=.5f;e.m_layers[2].mask.height=1;
    check(e.renderFrameRgba(host,500,64,64,shape) && red(shape,32,32)>250 && red(shape,3,3)<3,"source can itself have a shape mask");
    e.m_layers[2].tracks[int(LayerProperty::Opacity)].keys={{0,0,0},{1000,1,0}};
    check(e.renderFrameRgba(host,250,64,64,alpha) && e.renderFrameRgba(host,750,64,64,luma) && red(alpha,32,32)<red(luma,32,32),"animated source keyframes drive the mask");
    check(e.renderFrameRgba(host,250,64,64,again) && close(again,alpha),"mask seek is deterministic");
    const auto saved=e.serializeDocumentText();
    check(e.applyDocumentText(saved) && e.renderFrameRgba(host,250,64,64,again) && close(again,alpha),"mask GPU result survives save/reload");
    const auto childMask=e.m_layers[e.layerIndexById(target)].mask;
    e.m_layers[e.layerIndexById(target)].mask={};
    check(e.applyGroupMove({target},-1,true,"Masked compound",true),"GPU create masked compound");
    const int group=e.m_layers[e.m_selected].id;e.m_layers[e.m_selected].mask=childMask;
    check(e.renderFrameRgba(host,250,64,64,again) && close(again,alpha),"mask applies to isolated compound output");
    const auto clean=e.serializeDocumentText();e.openCompound(group);
    check(e.renderFrameRgba(host,250,64,64,again) && close(again,alpha) && e.serializeDocumentText()==clean,"editing scope and render do not mutate mask document");
    e.leaveCompound();
    auto& shapeMask=e.m_layers[e.layerIndexById(group)].mask;shapeMask={};shapeMask.mode=4;shapeMask.centerY=.25f;shapeMask.height=.25f;shapeMask.width=.5f;
    check(e.renderFrameRgba(host,500,64,64,again) && red(again,32,16)>250 && red(again,32,48)<3,"mask coordinates use top-left canvas orientation");
    shapeMask.rotation=90;shapeMask.centerY=.5f;shapeMask.width=.75f;shapeMask.height=.125f;
    check(e.renderFrameRgba(host,500,64,64,again) && red(again,32,16)>250 && red(again,16,32)<3,"shape rotation is applied in canvas pixels");
    e.m_layers[e.layerIndexById(group)].blend=BlendMode::Multiply;
    check(e.renderFrameRgba(host,500,64,64,again) && red(again,32,32)<3,"masked multiply blend is applied once against its actual parent");
    e.releaseLayerResources(&renderer);

    VisualizerEditor demo;demo.resetProject(10000,false);demo.m_canvasWidth=960;demo.m_canvasHeight=540;demo.m_orderedEffects=true;
    demo.m_defaultFont="C:/Windows/Fonts/segoeuib.ttf";demo.addGradient();demo.addGradient();demo.addText();
    const int fill=demo.m_layers[1].id,word=demo.m_layers[2].id;
    demo.m_layers[0].color={{.025f,.04f,.1f,1}};demo.m_layers[0].gradientColor={{.1f,.025f,.14f,1}};
    demo.m_layers[1].color={{1,.16f,.015f,1}};demo.m_layers[1].gradientColor={{1,.85f,.05f,1}};demo.m_layers[1].gradientAngle=90;
    demo.m_layers[1].name="Contenido / Warm gradient";
    auto& text=demo.m_layers[2];text.text="MASK";text.name="Fuente / Animated text";text.fontSize=150;text.x=480;text.y=245;
    text.color={{1,1,1,1}};text.textBorderStyle=0;text.maskOnly=true;
    text.tracks[int(LayerProperty::ScaleX)].keys={{0,.85f,0},{5000,1.1f,0}};text.tracks[int(LayerProperty::ScaleY)]=text.tracks[int(LayerProperty::ScaleX)];
    demo.assignMaskSource(fill,word);demo.m_layers[1].mask.feather=1.5f;
    demo.m_layers[1].tracks[int(LayerProperty::MaskFeather)].keys={{0,0,0},{5000,12,0}};
    demo.addText();auto& caption=demo.m_layers.back();caption.text="ALPHA / LUMINANCE / INVERT / FEATHER";caption.fontSize=22;caption.x=480;caption.y=380;caption.color={{.65f,.75f,.9f,1}};
    for(auto& l:demo.m_layers){l.startMs=0;l.endMs=10000;}
    std::ofstream(dir/"mask-text-example.fmlviz")<<demo.serializeDocumentText();
    std::vector<unsigned char> pixels;check(demo.renderFrameRgba(host,2500,960,540,pixels),"text mask example render");
    if(!pixels.empty())check(stbi_write_png((dir/"mask-text-render.png").u8string().c_str(),960,540,4,pixels.data(),960*4)!=0,"text mask image");
    auto ui=host;ui.positionMs=[]{return 2500.;};ui.durationMs=[]{return 10000.;};ui.playing=[]{return false;};
    demo.m_open=demo.m_loaded=demo.m_hasActiveDocument=true;demo.m_welcomeVisible=false;demo.m_resourceReviewOpen=false;
    demo.m_audioAttempted=true;demo.m_advancedIntroSeen=true;demo.m_transportRestart=false;demo.m_fitDurationToContent=false;
    demo.m_documentName="Masks / Mascaras";demo.m_playheadMs=2500;demo.selectLayer(demo.layerIndexById(fill));
    for(int frame=0;frame<4;++frame) {
        auto& io=ImGui::GetIO();io.DisplaySize={1600,1000};io.DeltaTime=1.f/60;io.AddMousePosEvent(-100,-100);
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();demo.draw(ui);
        ImGui::Render();
        renderer.beginFrame(1600,1000,.035f,.04f,.055f);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if(frame==3)check(renderer.screenshot((dir/"mask-inspector.png").u8string(),1600,1000),"mask inspector screenshot");
    }
    demo.m_export.format=ExportFormat::Mp4;demo.m_export.folder=dir.u8string();
    demo.m_export.baseName="mask-text-export";demo.m_export.fromMs=2500;demo.m_export.toMs=2900;
    demo.m_export.fps=60;demo.m_export.width=960;demo.m_export.height=540;demo.m_export.bitrateMbps=4;
    demo.beginExport(host);check(demo.m_export.running,"masked text MP4 export starts");
    for(int tick=0;tick<60 && demo.m_export.running;++tick)demo.stepExport(host);
    check(!demo.m_export.running && demo.m_exportResult.ok && demo.m_exportResult.bytes>0 &&
        std::filesystem::exists(demo.m_exportResult.path),"masked text MP4 finalizes at 60 fps");
    check(!demo.m_exportCompletion.pending,"masked export does not arm power actions");
    demo.releaseLayerResources(&renderer);return failures;
}
}
