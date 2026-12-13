#pragma once
#include "PsychSource.hpp"
#include "LuaAst.hpp"
#include "PsychHaxeSource.hpp"
#include <map>
#include <optional>
#include <set>

namespace fml::psych {
struct ScriptDependency {
    std::string caller, call, key, status, resolved;
    int line = 0;
    int column = 0;
};
// Fold only immutable lexical string bindings. A duplicate declaration,
// parameter or write anywhere makes the name dynamic rather than guessing a
// scope or an execution order. No source code is executed during discovery.
struct ScriptLiteralBinding {std::string value;int line=0,column=0;};
using ScriptLiteralBindings=std::map<std::string,ScriptLiteralBinding>;
inline std::optional<std::string> scriptLiteralKey(const lua::Node* node,
        const ScriptLiteralBindings& bindings,int depth=0) {
    if(!node || depth>32)return std::nullopt;
    if(node->kind==lua::NodeKind::String)
        return node->text.size()<=4096?std::optional<std::string>(node->text):std::nullopt;
    if(node->kind==lua::NodeKind::Name) {
        auto found=bindings.find(node->text);if(found==bindings.end())return std::nullopt;
        if(node->line<found->second.line || (node->line==found->second.line && node->column<=found->second.column))return std::nullopt;
        return found->second.value;
    }
    if(node->kind==lua::NodeKind::Binary && node->text=="..") {
        auto left=scriptLiteralKey(node->child(0),bindings,depth+1),right=scriptLiteralKey(node->child(1),bindings,depth+1);
        if(left && right && left->size()+right->size()<=4096)return *left+*right;
    }
    return std::nullopt;
}
inline ScriptLiteralBindings scriptLiteralBindings(const lua::Chunk& chunk) {
    ScriptLiteralBindings values;if(!chunk.complete)return values;
    std::map<std::string,size_t> declarations;std::set<std::string> assigned;
    auto declare=[&](const lua::Node* names) {if(names)for(const auto& name:names->children)++declarations[name.text];};
    lua::walk(chunk.root,[&](const lua::Node& node) {
        using K=lua::NodeKind;
        if(node.kind==K::Local || node.kind==K::GenericFor || node.kind==K::Function)declare(node.child(0));
        if(node.kind==K::NumericFor && node.child(0))++declarations[node.child(0)->text];
        if(node.kind==K::FunctionDecl)assigned.insert(node.text);
        if(node.kind==K::Assign && node.child(0))for(const auto& target:node.child(0)->children)
            if(target.kind==K::Name)assigned.insert(target.text);
        return true;
    });
    for(const auto& node:chunk.root.children)if(node.kind==lua::NodeKind::Local && node.child(0) && node.child(1)) {
        const auto& names=node.child(0)->children;const auto& initial=node.child(1)->children;
        for(size_t i=0;i<names.size() && i<initial.size();++i) {
            const auto& name=names[i];if(declarations[name.text]!=1 || assigned.count(name.text))continue;
            auto literal=scriptLiteralKey(&initial[i],values);
            if(literal)values[name.text]={*literal,name.line,name.column};
        }
    }
    return values;
}
// Discover references, not execution paths. Literal calls in callbacks count
// even if the callback is not reached during initial stage creation.
inline std::vector<ScriptDependency> scriptDependencies(const std::string& source, const std::string& path) {
    std::vector<ScriptDependency> out;
    const auto scriptCall=[](const std::string& s) {
        return s=="addLuaScript" || s=="addHScript" || s=="callScript" || s=="dofile" || s=="require" ||
            s=="loadSongScript" || s=="Paths.lua" || s=="Paths.script";
    };
    const auto callback=[](const std::string& s) {
        return s=="callOnLuas" || s=="callOnHScript" || s=="callOnHScripts" || s=="callOnScripts";
    };
    const auto external=[](const std::string& s) {
        return s=="os.execute" || s=="io.popen" || s=="Sys.command" || s=="Sys.exit" ||
            s=="changeWallpaper" || s=="setWallpaper" || s=="SystemParametersInfo" ||
            s.find("window.")!=std::string::npos || s.find("Window.")!=std::string::npos;
    };
    if (extensionLower(fs::u8path(path))==".lua") {
        const auto parsed=lua::parseLua(source,path);
        if (!parsed) return out;
        const auto bindings=scriptLiteralBindings(parsed.value());
        std::set<std::string> localFunctions;
        for(const auto& node:parsed.value().root.children)
            if(node.kind==lua::NodeKind::FunctionDecl)localFunctions.insert(node.text);
        lua::walk(parsed.value().root,[&](const lua::Node& n) {
            if (n.kind!=lua::NodeKind::Call) return true;
            const auto name=lua::calleeName(n);
            if(localFunctions.count(name))return true;
            if (!scriptCall(name) && !external(name) && !callback(name) && name!="callMethod") return true;
            const auto* arg=n.child(1);
            auto literal=scriptLiteralKey(arg,bindings);
            out.push_back({path,name,literal?*literal:"",
                external(name) ? "external-isolated" : callback(name) ? "callback-reference" :
                name=="callMethod" ? "engine-method-pending" : "", "",n.line,n.column});
            return true;
        });
    } else {
        const hx::Document d(source);
        for (size_t i=0;i+1<d.tokens.size();++i) {
            if (d.tokens[i].quoted) continue;
            std::string name=d.tokens[i].text;
            size_t end=i+1;
            while (end+1<d.tokens.size() && d.is(end,".") && !d.tokens[end+1].quoted) {
                name+='.'+d.tokens[end+1].text; end+=2;
            }
            if (!d.is(end,"(") || (!scriptCall(name) && !external(name))) continue;
            const auto args=d.split({end+1,d.close(end)});
            std::string key;
            if (!args.empty() && args[0].end==args[0].begin+1 && d.tokens[args[0].begin].quoted)
                key=d.tokens[args[0].begin].text;
            out.push_back({path,name,key,external(name) ? "external-isolated" : "","",d.tokens[i].line});
            i=end;
        }
    }
    return out;
}
inline bool providesScriptFunction(const std::string& source, const std::string& path, const std::string& name) {
    if (extensionLower(fs::u8path(path))==".lua") {
        const auto parsed=lua::parseLua(source,path);
        if (!parsed) return false;
        // Top-level declarations only: a function hidden in a runtime branch
        // is not proof that the broadcast has a provider.
        for (const auto& n : parsed.value().root.children)
            if (n.kind==lua::NodeKind::FunctionDecl && n.text==name) return true;
        return false;
    }
    return !hx::Document(source).function(name).empty();
}
inline nlohmann::json dependencyReport(const std::vector<ScriptDependency>& dependencies) {
    auto out=nlohmann::json::array();
    for (const auto& ref : dependencies) out.push_back({{"caller",ref.caller},{"line",ref.line},
        {"call",ref.call},{"requested",ref.key},{"status",ref.status},{"resolved",ref.resolved}});
    return out;
}
}
