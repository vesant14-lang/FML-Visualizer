#pragma once

// Exercises the actual App entry points before logs/audio/window initialization.
// Synthetic in-memory documents only: no engine, mod, APPDATA or writes.
static int runAuthoringGuardCheck() {
    int count = 0;
    const auto check = [&](bool ok, const char* name) {
        if (!ok) throw std::runtime_error(name);
        ++count;
    };
    ImGuiContext* context = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2(960, 640);
    io.DeltaTime = 1.0f / 60.0f;
    unsigned char* pixels = nullptr; int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    try {
        {
            auto app = std::make_unique<App>();
            app->hasProject = true;
            app->projectRoot = "in-memory-fixture";
            UniversalStage stage;
            stage.id = "stage"; stage.sourcePath = "data/stages/stage.xml";
            stage.objects.push_back(StageObject{});
            stage.objects[0].hasCamOffset = true;
            app->px.stages = {stage}; app->pristine = {stage};
            UniversalCharacter character;
            character.id = "bf"; character.sourcePath = "data/characters/bf.xml";
            character.anims.push_back(AnimationDef{});
            app->px.characters = {character}; app->pristineChars = {character};
            check(!app->pendingDocumentChanges(), "pristine scene reported pending work");
            app->px.characters[0].anims[0].offset.x = 42;
            check(!app->reloadCharacterFile(character.sourcePath), "character reload accepted a dirty draft");
            check(app->px.characters[0].anims[0].offset.x == 42 &&
                  app->pristineChars[0].anims[0].offset.x == 0, "character draft/baseline was replaced");
            check(!app->reloadStatus.empty(), "blocked character reload has no explanation");
            check(!app->openProject("unused-next-project", "next"), "open adopted a project over a dirty character");
            check(app->pendingContextChange.kind == App::PendingContextChange::Kind::OpenProject &&
                  app->pendingContextChange.mod == "next", "open review lost the requested destination");
            const std::string requestedRoot = app->pendingContextChange.root;
            app->pendingContextChange.root = std::string(2000, 'x');
            for (const auto language : {UiLanguage::English, UiLanguage::Spanish}) {
                setUiLanguage(language);
                for (int frame = 0; frame < 2; ++frame) {
                    ImGui::NewFrame();
                    drawWorkspaceTransition(*app, nullptr);
                    ImGui::Render();
                }
                check(ImGui::GetDrawData() && ImGui::GetDrawData()->TotalVtxCount > 0,
                      "context review did not draw in EN/ES");
                const auto name = uiWindowTitle("Unsaved changes", "workspace-transition");
                const auto popup = ImGui::FindWindowByName(name.c_str());
                check(popup && popup->Size.x <= io.DisplaySize.x && popup->Size.y <= io.DisplaySize.y,
                      "long destination pushed the review outside the viewport");
            }
            setUiLanguage(UiLanguage::English);
            app->pendingContextChange.root = requestedRoot;
            app->reindexProject();
            check(app->pendingContextChange.kind == App::PendingContextChange::Kind::OpenProject,
                  "background reindex overwrote the pending user destination");
            check(app->projectRoot == "in-memory-fixture" && app->px.characters[0].anims[0].offset.x == 42,
                  "context review changed the current project");
            app->pendingContextChange.clear();
            app->reindexProject();
            check(app->pendingContextChange.kind == App::PendingContextChange::Kind::Reindex,
                  "reindex did not request review");
            app->pendingContextChange.clear(); app->px.characters = app->pristineChars;
            app->px.stages[0].objects[0].camOffset.y = 87;
            check(app->stageDirtyOnDisk(0), "camera-only stage edit bypasses the reload guard");
            check(!app->reloadStageFile(stage.sourcePath) && app->px.stages[0].objects[0].camOffset.y == 87,
                  "camera-only stage draft was overwritten");
            app->px.stages = app->pristine;
            check(!app->stageDirtyOnDisk(-1) && !app->stageDirtyOnDisk(10), "invalid stage index was accepted");
            app->songPanel.onFileDropped(app->songHost, "in-memory-chart.json");
            check(app->songPanel.dirty(), "song tray fixture was not pending");
            check(!app->openProject("another-unused-project", ""), "song tray was ignored when changing project");
            check(!app->savePendingDocuments() && app->songPanel.dirty(),
                  "unfinished song tray was silently saved/discarded");
            app->songPanel.discardPendingChanges(app->songHost);
            app->pendingContextChange.clear();
            check(!app->pendingDocumentChanges(), "explicit resolution did not clear pending work");
            check(app->savePendingDocuments(), "clean workspace cannot pass the save gate");
            app->px.characters[0].position.x = 84;
            app->px.stages[0].objects[0].position.y = 12;
            app->discardPendingDocuments();
            check(!app->pendingDocumentChanges() && app->px.characters[0].position.x == 0 &&
                  app->px.stages[0].objects[0].position.y == 0, "explicit discard did not restore all authoring snapshots");
            app->songLoaded=true;app->modRuntimeAvailable=true;
            app->engineCam.x=345;app->engineCam.y=678;app->engineCam.zoom=1.75f;
            app->takeManualCamera();app->lastTimelineMs=500;
            app->requestedRuntimeKey="old-realm";app->scriptEventCursor=3;
            app->resyncSongTimeline(100);
            check(app->requestedRuntimeKey.empty() && app->pendingScriptEventReplay && app->scriptReplayForSeek,
                  "backwards seek retained an advanced script realm");
            check(app->engineCam.x==345 && app->engineCam.y==678 && app->engineCam.zoom==1.75f,
                  "timeline reconstruction overwrote manual camera");
            app->setIsolatedAnimationPreview(true);
            check(app->isolatedAnimationPreview && app->animator.playing() && !app->runtimeWorldEffectsCurrent(),
                  "isolated animation did not take clock ownership");
            app->setIsolatedAnimationPreview(false);
            check(!app->isolatedAnimationPreview,"cannot return animation ownership to song");
            app->songTransportResume={true,true,1234,0};app->chartPreviewOffsetMs=50;
            check(app->chartPositionMs()==1284 && app->transportPlaying(),"pending reload hid transport position/play state");
            app->setTransportPlaying(false);
            check(!app->songTransportResume.playing && !app->transportPlaying(),"pause during reload was overwritten by old intent");
            app->seekSong(2345,"headless-regression");
            check(app->songTransportResume.position==2345 && app->chartPositionMs()==2395,"seek during reload was lost");
            app->setTransportPlaying(true);check(app->transportPlaying(),"play during reload was lost");
            app->songTransportResume={};app->chartPreviewOffsetMs=0;
            const auto language=uiLanguage();app->sceneRecovery.open=true;app->sceneRecovery.refresh=false;
            app->sceneRecovery.listScope=activeSceneRecoveryScope(*app);
            for(auto selected:{UiLanguage::Spanish,UiLanguage::English}) {
                setUiLanguage(selected);ImGui::NewFrame();drawSceneRecovery(*app);ImGui::Render();
                check(app->sceneRecovery.open && !app->sceneRecovery.applyRequested,"recovery UI modified documents by drawing");
            }
            setUiLanguage(language);app->sceneRecovery.open=false;
            app->showUnfinishedTools=false;
            check(!app->prepareExactRuntime("test",false) && !app->launchPreparedExactRuntime("test") &&
                  !app->createStageDocument("should-never-exist"),"hidden tool bypassed its execution gate");
            app->songLoaded=false;app->modRuntimeAvailable=false;
            app->pristineChars.clear();
            check(app->pendingDocumentChanges(), "missing character baseline is treated as clean");
            app->discardPendingDocuments();
            check(!app->pendingDocumentChanges() && app->px.characters.empty(),
                  "explicit discard cannot resolve an unbaselined document");
        }
        count+=ChartEditor::selfCheckEventInspection();
        ImGui::DestroyContext(context);
        std::printf("PASS: %d App authoring-guard checks; no files/audio/window created\n", count);
        return 0;
    } catch (const std::exception& error) {
        ImGui::DestroyContext(context);
        std::printf("FAIL: App authoring guard: %s\n", error.what());
        return 1;
    }
}
