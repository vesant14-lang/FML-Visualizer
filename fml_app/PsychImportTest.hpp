// Included after App: exercise the exact production callbacks, without SDL
// windows, rendering, audio playback, script execution or a second writer.
#pragma once
inline int runPsychImportTest(App& app, const nlohmann::json& job) {
    using json=nlohmann::json;
    json result={{"format","fml-psych-install-test-1"},{"job",job},{"mod",app.preferredMod},
        {"imports",json::array()},{"checks",json::array()},{"behavior",json::array()},{"visual",json::array()},
        {"failures",json::array()}};
    const auto songs=job.at("songs").get<std::vector<std::string>>();
    size_t writes=0;
    const auto writer=app.psychHost.writeProjectFile;
    app.psychHost.writeProjectFile=[&](const auto& path,const auto& bytes,const auto& detail,auto& error) {
        const bool ok=writer(path,bytes,detail,error);
        if(ok) ++writes;
        return ok;
    };
    const auto install=app.psychHost.installSong;
    app.psychHost.installSong=[&](const PsychSongPlan& plan,auto& report) {
        std::printf("Importing %s (%zu charts)...\n",plan.id.c_str(),plan.charts.size());
        const bool ok=install(plan,report);
        json audio=json::array();
        for(const auto& a : plan.audioByDifficulty) audio.push_back({{"difficulty",a.difficulty},
            {"inst",a.instPath},{"voices",a.voicesPath},{"player",a.playerVoicesPath},{"opponent",a.opponentVoicesPath}});
        result["imports"].push_back({{"song",plan.id},{"ok",ok},{"report",report},{"sourceAudio",audio}});
        std::printf("%s: %s\n",plan.id.c_str(),ok ? "written" : "FAILED");
        return ok;
    };
    auto fail=[&](const std::string& message) { result["failures"].push_back(message); };
    try {
        if(job.value("readbackOnly",false)) {
            const auto previous=json::parse(psych::read(std::filesystem::u8path(app.projectRoot)/"mods"/
                app.preferredMod/".fml/import-test.json"));
            result["imports"]=previous.at("imports");
            result["summary"]=previous.at("summary");
            result["askedBeforeWriting"]=previous.at("askedBeforeWriting");
            result["cancelWroteNothing"]=previous.at("cancelWroteNothing");
            result["confirmed"]=previous.at("confirmed");
        } else {
        // `sourceConfig`: de donde leer las asociaciones de fuente Haxe. Una
        // carpeta vacia importa como quien no tiene el fuente, que es la
        // prueba de lo que el mod da por si solo (los stages compilados salen
        // entonces del ejecutable del motor, CORPUS §38). Va antes de leer el
        // mod, que es cuando se busca la asociacion.
        if(job.contains("sourceConfig") && job["sourceConfig"].is_string())
            app.psychImport.setSourceConfigDirectory(job["sourceConfig"].get<std::string>());
        app.psychImport.scanMod(job.at("source").get<std::string>());
        if(job.contains("engineAssets")) app.psychImport.setEngineAssets(job.at("engineAssets").get<std::string>());
        if(job.contains("haxeSource")) app.psychImport.setHaxeSource(job.at("haxeSource").get<std::string>());
        app.psychImport.setIncludeGlobalScripts(job.value("globalScripts",true));
        app.psychImport.setCustomNoteMode(job.value("customNotes",0));
        // La activacion sobre la capa (DESIGN §58): encendida salvo que el
        // plan diga lo contrario; ventana real y trazas, apagadas salvo que lo pida.
        app.psychImport.setActivateScripts(job.value("activate",true));
        if (job.value("behavior",std::string()) == "cosmetic") app.psychImport.setSongBehaviorMode(SongBehaviorMode::Cosmetic);
        if (job.value("behavior",std::string()) == "store") app.psychImport.setSongBehaviorMode(SongBehaviorMode::Store);
        app.psychImport.setWindowReal(job.value("window",false));
        app.psychImport.setCompatVerbose(job.value("verbose",false));
        app.psychImport.setAskSongScripts(true);
        app.psychImport.setSongHudMode(SongHudMode::Ask);
        app.psychImport.requestSongImport(app.psychHost,songs);
        result["askedBeforeWriting"]=app.psychImport.songImportNeedsDecision() && writes==0;
        if(!result["askedBeforeWriting"].get<bool>()) fail("did not ask before writing");
        app.psychImport.cancelSongImport();
        result["cancelWroteNothing"]=writes==0;
        if(writes) fail("cancel wrote project files");
        app.psychImport.requestSongImport(app.psychHost,songs);
        result["scriptReview"]=app.psychImport.songScriptReview();
        app.psychImport.setConnectLibrary(job.value("connectLibrary",false));
        app.psychImport.setNativeCutscenes(job.value("nativeCutscenes",false));
        const auto mode=job.value("hud",std::string("data"));
        app.psychImport.setSongHudChoice(mode=="general" ? SongHudMode::General :
            mode=="song" ? SongHudMode::PerSong : SongHudMode::DataOnly);
        result["confirmed"]=app.psychImport.confirmSongImport(app.psychHost);
        result["summary"]=app.psychImport.tabReport(1);
        // Donde se va el tiempo de la importacion (DESIGN §60): la prueba lo
        // imprime para poder comparar antes y despues de cada optimizacion.
        json timings=json::array();
        auto entries=app.psychImport.importTimings().entries;
        std::sort(entries.begin(),entries.end(),[](const auto& a,const auto& b) { return a.ms>b.ms; });
        std::printf("timings:");
        for(const auto& entry : entries) {
            timings.push_back({{"phase",entry.phase},{"ms",entry.ms},{"count",entry.count}});
            std::printf(" %s=%.0fms%s",entry.phase.c_str(),entry.ms,
                entry.count>1 ? (" x"+std::to_string(entry.count)).c_str() : "");
        }
        std::printf("\n");
        result["timings"]=timings;
        }
        if(!result["confirmed"].get<bool>()) fail("confirmation did not run the import");
        for(const auto& imported : result["imports"])
            if(!imported.at("ok").get<bool>()) fail(imported.at("song").get<std::string>()+": production writer failed");
        for(const auto& id : songs) {
            bool installed=false;
            for(const auto& imported : result["imports"]) if(imported.at("song")==id) installed=true;
            if(!installed) fail(id+": production writer was never called");
        }

        // Read back from disk, not the in-memory project that performed writes.
        Vfs fresh; DiagnosticSink diagnostics;
        const auto indexed=app.adapter.index(std::filesystem::u8path(app.projectRoot),fresh,diagnostics,app.preferredMod);
        if(!indexed) throw std::runtime_error(indexed.error());
        auto project=indexed.value();
        app.adapter.validateAssets(fresh,project,diagnostics);
        const auto freeplay=readFreeplayList(fresh);
        for(const auto& id : songs) {
            // Never count an old song from assets/ as a successful new import.
            bool written=false;
            for(const auto& imported : result["imports"])
                if(imported.at("song")==id && imported.at("ok").get<bool>()) written=true;
            if(!written) continue;
            const auto song=std::find_if(project.songs.begin(),project.songs.end(),[&](const auto& s) {return s.id==id;});
            if(song==project.songs.end()) { fail(id+": absent after reindex"); continue; }
            if(!isInFreeplay(freeplay,id)) fail(id+": absent from Freeplay");
            for(const auto& difficulty : song->difficulties) {
                auto resolved=app.adapter.resolveSong(fresh,project,{id,"",difficulty},diagnostics);
                if(!resolved) {fail(id+"/"+difficulty+": "+resolved.error());continue;}
                const auto& chart=resolved.value().chart;
                json check={{"song",id},{"difficulty",difficulty},{"notes",chart.notes.size()},
                    {"stage",chart.stage},{"audio",json::array()},{"characters",json::array()},
                    {"customNotes",json::array()},{"inFreeplay",isInFreeplay(freeplay,id)}};
                if(chart.notes.empty()) fail(id+"/"+difficulty+": no notes");
                const auto stage=std::find_if(project.stages.begin(),project.stages.end(),[&](const auto& s) {return Vfs::toLower(s.id)==Vfs::toLower(chart.stage);});
                if(stage==project.stages.end()) fail(id+": declared stage absent (fallback is not accepted)");
                else {
                    int count=0; bool hiddenGF=false;
                    for(const auto& o : stage->objects) {
                        if(o.kind==StageObject::Kind::Girlfriend) hiddenGF=o.alpha==0;
                        if(o.kind!=StageObject::Kind::Sprite) continue;
                        ++count;
                        if(o.resolvedImage.empty())
                            fail(id+": stage image absent: "+o.spritePath);
                        for(const auto& animation : o.anims) if(animation.resolvedFrames==0)
                            fail(id+": stage animation has no frames: "+o.name+"/"+animation.name);
                    }
                    check["stageSprites"]=count; check["hiddenGF"]=hiddenGF;
                    if(!count) fail(id+": empty stage");
                }
                for(const auto& line : chart.strumLines) for(const auto& name : line.characters) {
                    const auto ch=std::find_if(project.characters.begin(),project.characters.end(),[&](const auto& c) {return Vfs::toLower(c.id)==Vfs::toLower(name);});
                    const bool found=ch!=project.characters.end();
                    check["characters"].push_back({{"id",name},{"found",found}});
                    if(!found && !name.empty()) fail(id+": character absent: "+name);
                    if(found && ch->resolvedImage.empty()) fail(id+": character image absent: "+name);
                }
                for(const auto& stem : resolved.value().audio.stems) {
                    check["audio"].push_back({{"role",toString(stem.role)},{"state",toString(stem.state)},
                        {"path",stem.selectedRealPath},{"virtual",stem.selectedVirtualPath}});
                    if(stem.state==AudioStemState::MissingRequired) fail(id+"/"+difficulty+": missing required audio");
                }
                for(const auto& type : chart.noteTypes) {
                    if(type.empty()) continue;
                    check["customNotes"].push_back({{"type",type},{"script",fresh.exists("data/notes/"+type+".hx")},
                        {"image",fresh.exists("images/game/notes/"+type+".png")}});
                }
                result["checks"].push_back(std::move(check));
            }
            // LO ACTIVO: cada script que compatibility.json dice activo existe
            // en su destino, declara la marca de la capa y ningun .lua quedo
            // bajo songs/ ni data/ (Codename lo registraria como error,
            // Script.hx:243-245). La capa esta instalada una vez, con nuestra
            // cabecera, y los originales siguen enteros en psych-scripts/.
            const auto behaviorText=fresh.readText("psych-scripts/songs/"+id+"/compatibility.json");
            if(!behaviorText) { fail(id+": compatibility.json absent"); continue; }
            const auto behavior=json::parse(*behaviorText,nullptr,false,true);
            if(!behavior.is_object()) { fail(id+": compatibility.json unreadable"); continue; }
            json active=json::array();
            int activeCount=0, pendingCalls=0;
            if(behavior.contains("resources")) for(const auto& resource : behavior["resources"]) {
                if(!resource.is_object()) continue;
                if(resource.contains("pending") && resource["pending"].is_array()) pendingCalls+=static_cast<int>(resource["pending"].size());
                if(!resource.value("active",false)) continue;
                ++activeCount;
                const std::string destination=resource.value("destination",std::string());
                const auto installed=fresh.readText(destination);
                active.push_back({{"source",resource.value("source",std::string())},{"destination",destination},{"exists",static_cast<bool>(installed)}});
                if(!installed) { fail(id+": active script absent: "+destination); continue; }
                if(installed->find("var fmlPsychScript = true;")==std::string::npos) fail(id+": active script without the layer mark: "+destination);
                if(destination.size()<4 || destination.compare(destination.size()-3,3,".hx")!=0) fail(id+": active script is not .hx: "+destination);
                const std::string original=resource.value("path",std::string());
                if(!original.empty() && !fresh.exists(original)) fail(id+": original not preserved: "+original);
            }
            // LO VISUAL (DESIGN §63): todo lo que el manifiesto da por conectado
            // existe al releer el disco; lo parcial o pendiente queda en el informe.
            if (const auto manifestText=fresh.readText("psych-scripts/songs/"+id+"/manifest.json")) {
                const auto manifest=json::parse(*manifestText,nullptr,false,true);
                json visual={{"song",id}};
                const auto connected=[](const json& item) {
                    return item.is_object() && item.value("status",std::string())=="connected";
                };
                if (manifest.is_object()) for (const auto* key : {"songSkins","songSplashes","songPresentation","nativeCutscenes"}) {
                    if (!manifest.contains(key) || !manifest[key].is_array()) continue;
                    visual[key]=manifest[key];
                    for (const auto& item : manifest[key]) {
                        const std::string destination=item.is_object() ? item.value("destination",std::string()) : std::string();
                        const std::string difficulty=item.is_object() ? item.value("difficulty",std::string()) : std::string();
                        std::vector<std::string> expected;
                        if (std::string(key)=="songSkins" && connected(item))
                            expected={"images/"+destination+".png","images/"+destination+".xml"};
                        else if (std::string(key)=="songSplashes" && connected(item))
                            expected={"data/splashes/"+destination+".xml"};
                        else if (std::string(key)=="nativeCutscenes" && connected(item))
                            expected={destination};
                        else if (std::string(key)=="songPresentation" && item.is_object() &&
                                 item.value("ratings",std::string())=="connected")
                            expected={"songs/"+id+"/scripts/"+(difficulty.empty() ? "" : difficulty+"/")+"fml-psych-score.hx"};
                        for (const auto& path : expected)
                            if (path.empty() || !fresh.exists(path)) fail(id+": "+key+" says connected but is absent: "+path);
                    }
                }
                result["visual"].push_back(std::move(visual));
            }
            json summary={{"song",id},{"active",activeCount},{"pendingCalls",pendingCalls},
                {"compatVersion",behavior.value("compatVersion",0)},{"hooks",behavior.value("hooks",json::array())},
                {"pendingNames",behavior.value("pendingNames",json::array())},{"scripts",active}};
            if(behavior.value("activate",false)) {
                if (!fresh.exists("songs/"+id+"/scripts/fml-psych-enabled.hx")) fail(id+": explicit event bridge absent");
                const auto compat=fresh.readText(psychcompat::installPath());
                if(!compat) fail(id+": compatibility layer absent");
                else {
                    const auto installed=psychcompat::inspect(*compat);
                    if(!installed.ours) fail(id+": compatibility layer is not ours");
                    summary["compatOurs"]=installed.ours; summary["compatEdited"]=installed.edited;
                }
                if(!fresh.exists("songs/"+id+"/fml-psych-scripts.json")) fail(id+": script map absent");
            }
            for(const auto& folder : {std::string("songs/"),std::string("data/")})
                for(const auto& entry : fresh.allEntries())
                    if(entry.virtualPath.rfind(folder,0)==0 && entry.virtualPath.size()>4 &&
                       entry.virtualPath.compare(entry.virtualPath.size()-4,4,".lua")==0)
                        fail(id+": a .lua ended up where Codename loads scripts: "+entry.virtualPath);
            result["behavior"].push_back(std::move(summary));
        }
        result["diagnostics"]=json::array();
        for(const auto& d : diagnostics.all()) result["diagnostics"].push_back({{"severity",toString(d.severity)},
            {"code",d.code},{"path",d.path},{"message",d.message}});
    } catch(const std::exception& error) {fail(std::string("exception: ")+error.what());}
    result["writes"]=writes;
    result["ok"]=result["failures"].empty();
    std::string error;
    const bool saved=writer(job.value("readbackOnly",false) ? ".fml/import-test-readback.json" : ".fml/import-test.json",
        result.dump(2),"headless production import test",error);
    // Restore callbacks before local captures disappear.
    app.psychHost.installSong=install; app.psychHost.writeProjectFile=writer;
    std::printf("%zu checks; %zu failures; %zu writes. Full details: mods/%s/.fml/import-test%s.json\n",
        result["checks"].size(),result["failures"].size(),writes,app.preferredMod.c_str(),job.value("readbackOnly",false) ? "-readback" : "");
    if(!saved) std::printf("test report could not be saved: %s\n",error.c_str());
    return saved && result["ok"].get<bool>() ? 0 : 10;
}
