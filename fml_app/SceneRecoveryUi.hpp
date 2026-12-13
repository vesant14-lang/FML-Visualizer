#pragma once
// App adapter only. Format/merge/worker contracts live in SceneRecovery.hpp.
static std::string activeSceneRecoveryScope(const App& app) {
    return "scene|"+app.projectRoot+"|"+app.preferredMod+"|"+app.externalBaseRoot;
}
static void refreshSceneRecoveryCopies(App& app) {
    auto& state=app.sceneRecovery;state.copies.clear();state.ready.reset();
    state.listScope=activeSceneRecoveryScope(app);state.refresh=false;
    std::error_code ec;const auto root=userDataRoot()/"recovery";
    if(!std::filesystem::is_directory(root,ec))return;
    std::vector<std::pair<std::filesystem::file_time_type,RecoveryArchive>> found;
    size_t visited=0;
    for(std::filesystem::recursive_directory_iterator it(root,ec),end;!ec && it!=end && ++visited<=4096;it.increment(ec)) {
        if(it.depth()>1){it.disable_recursion_pending();continue;}
        if(it->is_symlink(ec)){it.disable_recursion_pending();continue;}
#ifdef _WIN32
        const auto attributes=GetFileAttributesW(it->path().c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES || (attributes&FILE_ATTRIBUTE_REPARSE_POINT)){it.disable_recursion_pending();continue;}
#endif
        if(!it->is_regular_file(ec) || it->path().extension()!=".fml-recovery")continue;
        const auto copy=readRecoverySnapshot(it->path(),true);
        if(!copy || copy.value().projectRoot!=app.projectRoot || copy.value().logicalKey!=state.listScope)continue;
        auto stamp=it->last_write_time(ec);if(ec){ec.clear();continue;}found.emplace_back(stamp,copy.value());
    }
    std::sort(found.begin(),found.end(),[](const auto& a,const auto& b){return a.first>b.first;});
    for(size_t i=0;i<found.size() && i<64;++i)state.copies.push_back(std::move(found[i].second));
}
static void drawSceneRecovery(App& app) {
    auto& state=app.sceneRecovery;
    if(!state.open)return;
    if(state.listScope!=activeSceneRecoveryScope(app))state.refresh=true;
    if(state.refresh)refreshSceneRecoveryCopies(app);
    ImGui::SetNextWindowSize(ImVec2(670,480),ImGuiCond_FirstUseEver);
    if(ImGui::Begin(uiText("Recover stage and character edits"),&state.open)) {
        ImGui::TextWrapped("%s",uiText("Recovery loads editable copies. Files in the mod change only when you save."));
        if(ImGui::Button(uiText("Refresh copies")))state.refresh=true;
        ImGui::SameLine();if(ImGui::Button(uiText("Open recovery folder")))openFolder((userDataRoot()/"recovery").u8string());
        if(state.copies.empty())ImGui::TextWrapped("%s",uiText("No stage or character recovery copies were found for this workspace."));
        ImGui::BeginDisabled(state.loader.busy());
        if(ImGui::BeginChild("##scene-recovery-list",ImVec2(0,145),ImGuiChildFlags_Borders)) {
            for(size_t i=0;i<state.copies.size();++i) {
                const auto& copy=state.copies[i];ImGui::PushID(static_cast<int>(i));
                ImGui::Text("%s | %zu %s",copy.session.c_str(),copy.documentCount,uiText("documents"));
                ImGui::SameLine();if(ImGui::SmallButton(uiText("Load copy"))) {
                    state.ready.reset();state.status.clear();
                    if(!state.loader.request({copy.path,app.projectRoot,activeSceneRecoveryScope(app),app.vfs,app.px.engineProfile}))state.status=uiText("Recovery loading failed.");
                }
                ImGui::PopID();
            }
        }ImGui::EndChild();ImGui::EndDisabled();
        if(state.loader.busy())ImGui::TextDisabled("%s",uiText("Checking recovery copy..."));
        if(state.ready) {
            if(!state.previewError.empty())ImGui::TextWrapped("%s",uiText(state.previewError));
                ImGui::Separator();
                ImGui::Text("%zu %s | %zu %s",state.ready->parsed.stages.size(),uiText("stages"),state.ready->parsed.characters.size(),uiText("characters"));
                if(state.previewExternallyChanged)ImGui::TextWrapped("%s",uiText("Source files changed since this copy. Review the recovered draft before saving."));
                if(!state.ready->archive.integrityVerified)ImGui::TextWrapped("%s",uiText("Legacy recovery copy: no integrity checksum is available."));
                const bool pending=app.pendingDocumentChanges();ImGui::BeginDisabled(pending || !state.previewError.empty());
                if(ImGui::Button(uiText("Restore as unsaved edits")))state.applyRequested=true;
                ImGui::EndDisabled();if(pending)ImGui::TextWrapped("%s",uiText("Save or discard the current edits before restoring a recovery copy."));
        }
        if(!state.status.empty())ImGui::TextWrapped("%s",uiText(state.status));
    }ImGui::End();
}
static void pumpSceneRecovery(App& app) {
    auto& state=app.sceneRecovery;
    if(auto saved=state.loader.drainSaved()) {
        app.sink.append(saved->diagnostics);
        if(saved->scope==activeSceneRecoveryScope(app)) {
            if(state.pendingSignature==saved->signature)state.pendingSignature.clear();
            if(saved->ok) {
                if(app.sceneDocumentsModified()){state.lastSignature=saved->signature;state.snapshotPath=saved->path;state.refresh=true;}
                else removeRecoverySnapshot(userDataRoot()/"recovery",saved->path,app.sink);
            } else state.status=uiText("Recovery copy could not be saved. Your edits are still unsaved.");
        }
    }
    if(auto ready=state.loader.drain()) {
        app.sink.append(ready->diagnostics);
        if(!ready->error.empty())state.status=ready->error;
        else if(ready->archive.projectRoot!=app.projectRoot || ready->archive.logicalKey!=activeSceneRecoveryScope(app))state.status=uiText("Recovery belongs to another project or mod.");
        else {
            auto plan=mergeSceneRecovery(*ready,app.px);state.previewError=plan?std::string():plan.error();
            state.previewExternallyChanged=plan?plan.value().externallyChanged:0;state.ready=std::move(ready);
        }
    }
    if(state.applyRequested) {
        state.applyRequested=false;
        if(app.pendingDocumentChanges())state.status=uiText("Save or discard the current edits before restoring a recovery copy.");
        else if(state.ready && state.ready->archive.logicalKey==activeSceneRecoveryScope(app) && state.ready->archive.projectRoot==app.projectRoot) {
            auto plan=mergeSceneRecovery(*state.ready,app.px);
            if(!plan)state.status=plan.error();
            else {
                for(auto& change:plan.value().stages)app.px.stages[change.first]=std::move(change.second);
                for(auto& change:plan.value().characters)app.px.characters[change.first]=std::move(change.second);
                app.history=History{};app.frameStartValid=app.frameStartCharValid=false;
                app.restartScriptRuntimeFromAuthoringBase();app.dirty=true;
                state.status=uiText("Recovered as unsaved edits. The original recovery copy was kept.");
                state.lastAttempt=-1e30;state.ready.reset();
            }
        }
    }
    if(!app.hasProject)return;
    const auto scope=activeSceneRecoveryScope(app);
    if(state.snapshotScope!=scope){state.snapshotScope=scope;state.snapshotPath.clear();state.lastSignature.clear();state.pendingSignature.clear();state.lastAttempt=0;}
    if(!app.sceneDocumentsModified()) {
        if(!state.snapshotPath.empty() && removeRecoverySnapshot(userDataRoot()/"recovery",state.snapshotPath,app.sink)){state.snapshotPath.clear();state.lastSignature.clear();}
        return;
    }
    const double now=ImGui::GetTime();if(now-state.lastAttempt<15.0)return;state.lastAttempt=now;
    std::vector<RecoveryDocument> documents;size_t totalBytes=0;
    auto append=[&](RecoveryDocument doc){
        if(doc.content.size()>16u*1024u*1024u || totalBytes>64u*1024u*1024u-doc.content.size() || documents.size()>=4096){state.status=uiText("Recovery data exceeds its size limit. Save your edits manually.");app.saveStatus=state.status;return false;}
        totalBytes+=doc.content.size();documents.push_back(std::move(doc));return true;
    };
    bool valid=true;
    for(size_t i=0;i<app.px.stages.size();++i)if(app.stageModifiedAt(i)) {
        if(i>=app.pristine.size()){valid=false;break;}
        auto text=app.adapter.prepareStageText(app.pristine[i],app.px.stages[i],app.sink);
        if(!text){state.status=text.error();valid=false;break;}
        if(!append({text.value().virtualPath,std::move(text.value().text),sha256Hex(app.pristine[i].sourceText)})){valid=false;break;}
    }
    if(valid)for(size_t i=0;i<app.px.characters.size();++i)if(app.characterModifiedAt(i)) {
        if(i>=app.pristineChars.size()){valid=false;break;}
        auto text=app.adapter.prepareCharacterText(app.pristineChars[i],app.px.characters[i],app.sink);
        if(!text){state.status=text.error();valid=false;break;}
        if(!append({text.value().virtualPath,std::move(text.value().text),sha256Hex(app.pristineChars[i].sourceText)})){valid=false;break;}
    }
    if(!valid || documents.empty())return;
    std::string signature;for(const auto& doc:documents)signature+=doc.virtualPath+sha256Hex(doc.content);signature=sha256Hex(signature);
    if(signature==state.lastSignature || signature==state.pendingSignature)return;
    if(state.loader.save({userDataRoot()/"recovery",app.sessionStamp,scope,app.projectRoot,signature,std::move(documents)})) {
        state.pendingSignature=std::move(signature);
    } else state.status=uiText("Recovery copy could not be saved. Your edits are still unsaved.");
}
