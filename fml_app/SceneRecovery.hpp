#pragma once
#include "AuthoringState.hpp"
#include "../fml_adapters/CodenameAdapter.hpp"
#include "../fml_formats/CodenameXml.hpp"
#include "../fml_core/Hash.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>
#include <optional>
#include <algorithm>
#include <atomic>

namespace fml {
struct SceneRecoveryCopy {RecoveryArchive archive;ProjectIndex parsed;std::string error;DiagnosticSink diagnostics{DiagnosticScope::WorkspaceInventory};};
struct SceneRecoveryMerge {std::vector<std::pair<size_t,UniversalStage>> stages;std::vector<std::pair<size_t,UniversalCharacter>> characters;size_t externallyChanged=0;};
inline std::string sceneRecoveryObjectKey(const StageObject& o){return std::to_string(static_cast<int>(o.kind))+"|"+o.name+"|"+o.group+"|"+o.spritePath;}
inline Result<SceneRecoveryMerge> mergeSceneRecovery(const SceneRecoveryCopy& copy,const ProjectIndex& current) {
    if(!copy.error.empty())return Result<SceneRecoveryMerge>::fail(copy.error);
    SceneRecoveryMerge result;CodenameAdapter adapter;DiagnosticSink diagnostics;
    auto hashFor=[&](const std::string& path){for(const auto& d:copy.archive.documents)if(d.virtualPath==path)return d.baselineHash;return std::string();};
    for(const auto& recovered:copy.parsed.stages) {
        auto found=std::find_if(current.stages.begin(),current.stages.end(),[&](const auto& x){return x.sourcePath==recovered.sourcePath && x.id==recovered.id;});
        if(found==current.stages.end())return Result<SceneRecoveryMerge>::fail("A recovered stage is missing from the active project.");
        auto draft=*found;draft.zoom=recovered.zoom;draft.startCamPos=recovered.startCamPos;draft.hasStartCamPosX=recovered.hasStartCamPosX;draft.hasStartCamPosY=recovered.hasStartCamPosY;
        std::vector<bool> used(recovered.objects.size(),false);
        for(auto& object:draft.objects) {
            size_t match=0;while(match<recovered.objects.size() && (used[match] || sceneRecoveryObjectKey(object)!=sceneRecoveryObjectKey(recovered.objects[match])))++match;
            if(match==recovered.objects.size())return Result<SceneRecoveryMerge>::fail("Stage structure changed; the recovery copy was kept for manual review.");
            used[match]=true;const auto& saved=recovered.objects[match];
            object.position=saved.position;object.scroll=saved.scroll;object.scale=saved.scale;object.alpha=saved.alpha;object.zoomFactor=saved.zoomFactor;object.angle=saved.angle;object.flipX=saved.flipX;object.hasCamOffset=saved.hasCamOffset;object.camOffset=saved.camOffset;object.properties=saved.properties;
        }
        for(size_t i=0;i<used.size();++i)if(!used[i]) {
            auto added=recovered.objects[i];if(added.kind!=StageObject::Kind::Sprite || added.implicit)return Result<SceneRecoveryMerge>::fail("Recovered stage structure needs manual review.");
            added.propertyTagOffsets.clear();for(auto& animation:added.anims)animation.tagOffset=static_cast<size_t>(-1);
            draft.objects.push_back(std::move(added));draft.objectTagOffsets.push_back(static_cast<size_t>(-1));
        }
        auto valid=adapter.prepareStageText(*found,draft,diagnostics);if(!valid)return Result<SceneRecoveryMerge>::fail(valid.error());
        const auto baseline=hashFor(found->sourcePath);if(!baseline.empty() && baseline!=sha256Hex(found->sourceText))++result.externallyChanged;
        result.stages.emplace_back(static_cast<size_t>(found-current.stages.begin()),std::move(draft));
    }
    for(const auto& recovered:copy.parsed.characters) {
        auto found=std::find_if(current.characters.begin(),current.characters.end(),[&](const auto& x){return x.sourcePath==recovered.sourcePath && x.id==recovered.id;});
        if(found==current.characters.end())return Result<SceneRecoveryMerge>::fail("A recovered character is missing from the active project.");
        auto draft=*found;
        draft.position=recovered.position;draft.camOffset=recovered.camOffset;draft.scale=recovered.scale;draft.flipX=recovered.flipX;draft.icon=recovered.icon;draft.healthColor=recovered.healthColor;draft.holdTime=recovered.holdTime;
        if(draft.anims.size()!=recovered.anims.size())return Result<SceneRecoveryMerge>::fail("Character animations changed; the recovery copy was kept.");
        for(auto& animation:draft.anims){auto source=std::find_if(recovered.anims.begin(),recovered.anims.end(),[&](const auto& x){return x.name==animation.name && x.atlasPrefix==animation.atlasPrefix;});
            if(source==recovered.anims.end())return Result<SceneRecoveryMerge>::fail("Character animations changed; the recovery copy was kept.");
            animation.offset=source->offset;animation.fps=source->fps;animation.loop=source->loop;}
        auto valid=adapter.prepareCharacterText(*found,draft,diagnostics);if(!valid)return Result<SceneRecoveryMerge>::fail(valid.error());
        const auto baseline=hashFor(found->sourcePath);if(!baseline.empty() && baseline!=sha256Hex(found->sourceText))++result.externallyChanged;
        result.characters.emplace_back(static_cast<size_t>(found-current.characters.begin()),std::move(draft));
    }
    if(result.stages.empty() && result.characters.empty())return Result<SceneRecoveryMerge>::fail("This copy has no stage or character edits.");
    return Result<SceneRecoveryMerge>::ok(std::move(result));
}

// Disk reads, integrity verification, XML parsing and resource resolution run
// here. The live document is only merged/applied on its owner's UI thread.
class SceneRecoveryLoader {
public:
    ~SceneRecoveryLoader(){stop();}
    struct Request {std::filesystem::path path;std::string project,scope;Vfs vfs;EngineProfile profile;std::shared_ptr<std::atomic<bool>> cancel=std::make_shared<std::atomic<bool>>(false);};
    struct SaveRequest {std::filesystem::path root;std::string session,scope,project,signature;std::vector<RecoveryDocument> documents;};
    struct SaveResult {std::filesystem::path path;std::string scope,signature;DiagnosticSink diagnostics{DiagnosticScope::WorkspaceInventory};bool ok=false;};
    bool request(Request request) {
        std::lock_guard<std::mutex> lock(m_mutex);if(m_cancel)m_cancel->store(true);m_cancel=request.cancel;
        request.vfs.setScanControl(request.cancel,{});m_pending=std::move(request);++m_generation;m_ready.reset();m_busy=true;
        if(!m_thread.joinable())try{m_stop=false;m_thread=std::thread([this]{run();});}catch(...){m_pending.reset();m_busy=false;return false;}
        m_wake.notify_one();return true;
    }
    bool busy()const{return m_busy.load();}
    std::shared_ptr<SceneRecoveryCopy> drain(){std::lock_guard<std::mutex> lock(m_mutex);return std::move(m_ready);}
    std::optional<SaveResult> drainSaved(){std::lock_guard<std::mutex> lock(m_mutex);auto out=std::move(m_saved);m_saved.reset();return out;}
    bool save(SaveRequest request) {
        std::lock_guard<std::mutex> lock(m_mutex);m_pendingSave=std::move(request);
        if(!m_thread.joinable())try{m_stop=false;m_thread=std::thread([this]{run();});}catch(...){m_pendingSave.reset();return false;}
        m_wake.notify_one();return true;
    }
    void stop(){ {std::lock_guard<std::mutex> lock(m_mutex);m_stop=true;if(m_cancel)m_cancel->store(true);m_pending.reset();m_pendingSave.reset();++m_generation;}m_wake.notify_one();if(m_thread.joinable())m_thread.join();m_busy=false;}
    static std::shared_ptr<SceneRecoveryCopy> load(Request request) {
        auto out=std::make_shared<SceneRecoveryCopy>();auto archive=readRecoverySnapshot(request.path);
        if(!archive){out->error=archive.error();return out;}
        out->archive=std::move(archive.value());
        if(out->archive.projectRoot!=request.project || out->archive.logicalKey!=request.scope){out->error="Recovery belongs to another project or mod.";return out;}
        out->parsed.engineProfile=std::move(request.profile);auto& diagnostics=out->diagnostics;
        for(const auto& doc:out->archive.documents) {
            if(request.cancel && request.cancel->load()){out->error="Recovery loading cancelled.";return out;}
            const auto typePath=Vfs::toLower(doc.virtualPath);
            if(typePath.rfind("data/stages/",0)==0 && std::filesystem::u8path(typePath).extension()==".xml") {
                auto stage=codename::parseStage(doc.content,doc.virtualPath,diagnostics);if(!stage){out->error=stage.error();return out;}out->parsed.stages.push_back(std::move(stage.value()));
            } else if(typePath.rfind("data/characters/",0)==0 && std::filesystem::u8path(typePath).extension()==".xml") {
                auto character=codename::parseCharacter(doc.content,doc.virtualPath,diagnostics);if(!character){out->error=character.error();return out;}out->parsed.characters.push_back(std::move(character.value()));
            } else {out->error="This copy has no stage or character edits.";return out;}
        }
        CodenameAdapter adapter;adapter.validateAssets(request.vfs,out->parsed,diagnostics);return out;
    }
private:
    void run(){for(;;){Request request;std::uint64_t generation;std::optional<SaveRequest> save;
        {std::unique_lock<std::mutex> lock(m_mutex);m_wake.wait(lock,[&]{return m_stop||m_pending.has_value()||m_pendingSave.has_value();});if(m_stop)return;
         if(m_pending){request=std::move(*m_pending);m_pending.reset();generation=m_generation;}
         else {save=std::move(m_pendingSave);m_pendingSave.reset();}}
        if(save){
            SaveResult result;result.scope=save->scope;result.signature=save->signature;
            try{result.ok=writeRecoverySnapshot(save->root,save->session,save->scope,save->project,save->documents,result.diagnostics,&result.path);}catch(...){result.ok=false;}
            {std::lock_guard<std::mutex> lock(m_mutex);m_saved=std::move(result);}continue;
        }
        std::shared_ptr<SceneRecoveryCopy> copy;
        try{copy=load(std::move(request));}catch(const std::exception& e){copy=std::make_shared<SceneRecoveryCopy>();copy->error=e.what();}catch(...){copy=std::make_shared<SceneRecoveryCopy>();copy->error="Recovery loading failed.";}
        {std::lock_guard<std::mutex> lock(m_mutex);if(generation==m_generation && !m_stop){m_ready=std::move(copy);m_busy=false;}}
    }}
    std::mutex m_mutex;std::condition_variable m_wake;std::thread m_thread;bool m_stop=false;
    std::optional<Request> m_pending;std::shared_ptr<SceneRecoveryCopy> m_ready;std::uint64_t m_generation=0;std::atomic<bool> m_busy{false};
    std::optional<SaveRequest> m_pendingSave;std::optional<SaveResult> m_saved;
    std::shared_ptr<std::atomic<bool>> m_cancel;
};
struct SceneRecoveryState {
    SceneRecoveryLoader loader;
    std::vector<RecoveryArchive> copies;
    std::shared_ptr<SceneRecoveryCopy> ready;
    std::string listScope,snapshotScope,lastSignature,pendingSignature,status,previewError;
    size_t previewExternallyChanged=0;
    std::filesystem::path snapshotPath;
    double lastAttempt=0;
    bool open=false,refresh=true,applyRequested=false;
};
}
