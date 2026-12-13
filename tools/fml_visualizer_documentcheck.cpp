#include "../fml_app/Visualizer.hpp"
#include "../../third_party/imgui/imgui.h"
#include <cstdio>
#include <fstream>
#include <iterator>

namespace fml {
// This test-only friend is linked without the executable adapter. It exercises
// the real editor methods; the product does not include this test entry point.
class VisualizerStandaloneBridge {
public:
    static int run(const std::filesystem::path& root) {
        namespace fs=std::filesystem;
        int failed=0,checks=0;
        const auto check=[&](bool ok,const char* label){++checks;std::printf("%s: %s\n",ok?"PASS":"FAIL",label);if(!ok)++failed;};
        const auto read=[](const fs::path& p){std::ifstream f(p,std::ios::binary);return std::string(std::istreambuf_iterator<char>(f),{});};
        VisualizerEditor editor;VisualizerHost host;host.storageRoot=root;host.contextKey="document-regression";
        editor.m_storageRoot=root;editor.m_loaded=true;
        editor.newDocument(host);
        editor.m_documentName="first revision";
        const auto path=root/fs::path(L"José_資料_\U0001F600.fmlviz");
        check(editor.saveProjectAs(path),"Real editor Save as supports Unicode");
        check(editor.saveProject(),"Real editor second save creates backup");
        check(fs::is_regular_file(editor.backupPath(1)),"Backup exists after successful second save");
        const auto saved=read(path);
        {std::ofstream f(path,std::ios::binary|std::ios::app);f<<"\n ";}
        const auto external=read(path);
        editor.m_documentName="local unsaved revision";editor.m_dirty=true;
        check(!editor.saveProject(),"Real editor rejects external revision");
        check(read(path)==external && editor.m_dirty,"Conflict preserves file and local dirty state");
        const auto copy=root/"separate.fmlviz";
        check(editor.saveProjectAs(copy),"Save as rescues conflicting local work to another file");
        editor.m_documentName="recovery one";editor.m_dirty=true;
        check(editor.writeAutosave(),"Real editor preserves unsaved work");
        const auto recovery=editor.autosavePath();const auto previousRecovery=read(recovery);
        editor.m_documentName="recovery two";editor.m_dirty=true;
        const auto lock=viz::persist::suffix(recovery,".fml-save-lock");
        {std::ofstream f(lock);f<<"test-owned obstacle";}
        const auto before=editor.serializeDocumentText();const auto beforePath=editor.m_projectPath;
        check(!editor.writeAutosave(),"Real autosave reports destination failure");
        check(read(recovery)==previousRecovery,"Failed autosave keeps older valid recovery");
        editor.newDocument(host);
        check(editor.m_projectPath==beforePath && editor.serializeDocumentText()==before,"New document aborts when work cannot be preserved");
        check(!editor.openDocument(path) && editor.m_projectPath==beforePath && editor.serializeDocumentText()==before,"Open document aborts without losing current work");
        std::error_code ec;fs::remove(lock,ec);
        check(editor.writeAutosave(),"Autosave can retry after failure");
        const auto badParent=root/"not-a-directory";{std::ofstream f(badParent);f<<"fixture";}
        check(!editor.saveProjectAs(badParent/"bad.fmlviz") && editor.m_projectPath==beforePath,"Failed Save as restores original location");
        VisualizerEditor restored;
        check(restored.openDocument(copy),"Saved project reopens through real loader");
        check(restored.restoreFrom(recovery) && restored.m_documentName=="recovery two" && restored.m_dirty,"Recovery restores latest work and remains dirty");
        check(restored.saveProject(),"Recovered work can be committed with its original baseline");
        check(!fs::exists(recovery),"Only matching own recovery is removed after save");
        const auto invalid=root/"corrupt-recovery.autosave";{std::ofstream f(invalid);f<<"{invalid";}
        const auto state=restored.serializeDocumentText();
        check(!restored.restoreFrom(invalid) && restored.serializeDocumentText()==state,"Corrupt recovery leaves active document intact");
        std::printf("SUMMARY: %d checks, %d failures\n",checks,failed);return failed?1:0;
    }
};
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2)return 2;const std::filesystem::path root=argv[1];
    if(std::filesystem::exists(root))return 2;std::filesystem::create_directories(root);
    ImGui::CreateContext();const int result=fml::VisualizerStandaloneBridge::run(root);
    ImGui::DestroyContext();return result;
}
