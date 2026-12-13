#pragma once

#include "SparrowAtlas.hpp"
#include "../../third_party/pugixml.hpp"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <sstream>

namespace fml {

// One shared interpretation for picker thumbnails and the gameplay HUD.
// Atlas rectangles take precedence over the horizontal-strip heuristic.
struct HealthIconSequence {
    std::vector<AtlasFrame> frames;
    float fps = 24.0f;
    bool loop = true;
    float offsetX = 0, offsetY = 0;
    std::string name;
    const AtlasFrame* sample(double seconds, const bool* loopOverride = nullptr) const {
        if(frames.empty())return nullptr;
        const double tick=std::isfinite(seconds) && seconds>0 && std::isfinite(fps) && fps>0?std::floor(seconds*fps):0;
        if(!std::isfinite(tick))return &frames.back();
        const size_t at=(loopOverride?*loopOverride:loop)?static_cast<size_t>(std::fmod(tick,double(frames.size()))):static_cast<size_t>(std::min(tick,double(frames.size()-1)));
        return &frames[at];
    }
};
struct HealthIconFrames {
    std::map<int, HealthIconSequence> steps;
    std::map<std::string, HealthIconSequence> animations;
    bool facingLeft = false, antialiasing = true;
    float offsetX = 0, offsetY = 0;

    const HealthIconSequence* sequence(float health) const {
        if (steps.empty()) return nullptr;
        auto at = steps.upper_bound(static_cast<int>(std::clamp(health, 0.0f, 1.0f) * 100));
        return &(at == steps.begin() ? at : std::prev(at))->second;
    }
    const AtlasFrame* sample(float health, double seconds = 0) const {
        const auto* seq = sequence(health);
        return seq?seq->sample(seconds):nullptr;
    }
    const HealthIconSequence* animation(const std::string& name) const {
        auto hit=animations.find(name);return hit==animations.end()?nullptr:&hit->second;
    }
};

inline HealthIconFrames healthIconFrames(const SparrowAtlas* atlas, int width, int height,
                                         const std::string& dataXml = {}) {
    HealthIconFrames result;
    if (width <= 0 || height <= 0) return result;
    std::map<std::string, HealthIconSequence> animations;
    auto lower = [](std::string name) {
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return name;
    };
    auto sequence = [&](const std::string& prefix) {
        HealthIconSequence seq;
        if (atlas) for (size_t at : atlas->framesFor(prefix)) {
            const auto& f = atlas->frames[at];
            if (frameInsideSheet(f,width,height)) seq.frames.push_back(f);
        }
        return seq;
    };
    if (atlas && !atlas->frames.empty()) {
        for (const auto& prefix : atlas->byPrefix)
            animations[lower(prefix.first)] = sequence(prefix.first);
        if (!animations.count("neutral")) {
            if (animations.count("idle")) animations["neutral"] = animations["idle"];
            else if (animations.count("normal")) animations["neutral"] = animations["normal"];
            else animations["neutral"] = sequence(SparrowAtlas::stripFrameNumber(atlas->frames.front().name));
        }
    } else {
        const int count = std::max(1, static_cast<int>(std::floor(double(width) / height + .5)));
        const int cell = std::max(1, width / count);
        for (int i = 0; i < count; ++i) {
            AtlasFrame f;
            f.x = i * cell; f.w = cell; f.h = std::min(cell, height);
            f.frameW = f.w; f.frameH = f.h;
            HealthIconSequence seq; seq.fps = 0; seq.frames.push_back(f);
            animations[std::to_string(i)] = seq;
        }
        animations["neutral"] = animations["0"];
        if (count > 1) animations["losing"] = animations["1"];
        if (count > 2) animations["winning"] = animations["2"];
    }
    pugi::xml_document doc;
    const bool parsed = !dataXml.empty() && doc.load_string(dataXml.c_str());
    const auto root = parsed ? doc.document_element() : pugi::xml_node{};
    if (root) {
        result.facingLeft = lower(root.attribute("facing").as_string("right")) == "left";
        result.antialiasing = root.attribute("antialiasing").as_bool(true);
        result.offsetX = root.attribute("offsetX").as_float();
        result.offsetY = root.attribute("offsetY").as_float();
        for (const auto node : root.children("anim")) {
            if (!atlas || !node.attribute("name") || !node.attribute("anim")) continue;
            auto seq = sequence(node.attribute("anim").as_string());
            seq.fps = std::max(0.0f, node.attribute("fps").as_float(24));
            seq.loop = node.attribute("looped").as_bool(node.attribute("loop").as_bool(false));
            seq.offsetX = node.attribute("offsetX").as_float(node.attribute("offsetx").as_float());
            seq.offsetY = node.attribute("offsetY").as_float(node.attribute("offsety").as_float());
            if (!seq.frames.empty()) animations[lower(node.attribute("name").as_string())] = std::move(seq);
        }
        for (const auto node : root.children("step")) {
            if (!node.attribute("percent") || !node.attribute("name")) continue;
            const auto found = animations.find(lower(node.attribute("name").as_string()));
            if (found != animations.end() && !found->second.frames.empty()) {
                auto seq=found->second;seq.name=found->first;
                result.steps[node.attribute("percent").as_int()] = std::move(seq);
            }
        }
    }
    for(auto& named:animations)named.second.name=named.first;
    // Explicit health steps keep their metadata names; arbitrary atlas states
    // remain available to inspection without inventing a health threshold.
    result.animations=animations;
    if (result.steps.empty()) {
        result.steps[0] = animations["neutral"];
        if (animations.count("losing") && !animations["losing"].frames.empty()) {
            result.steps[0] = animations["losing"];
            result.steps[20] = animations["neutral"];
        }
        if (animations.count("winning") && !animations["winning"].frames.empty())
            result.steps[80] = animations["winning"];
    }
    return result;
}
inline std::string emitHealthIconData(const HealthIconFrames& frames) {
    pugi::xml_document doc;auto root=doc.append_child("icon");
    root.append_attribute("facing")=frames.facingLeft?"left":"right";
    root.append_attribute("antialiasing")=frames.antialiasing;
    root.append_attribute("offsetX")=frames.offsetX;root.append_attribute("offsetY")=frames.offsetY;
    for(const auto& entry:frames.animations) {
        const auto& seq=entry.second;if(seq.frames.empty())continue;
        auto node=root.append_child("anim");node.append_attribute("name")=entry.first.c_str();
        node.append_attribute("anim")=SparrowAtlas::stripFrameNumber(seq.frames.front().name).c_str();
        node.append_attribute("fps")=seq.fps;node.append_attribute("loop")=seq.loop;
        node.append_attribute("offsetX")=seq.offsetX;node.append_attribute("offsetY")=seq.offsetY;
    }
    for(const auto& step:frames.steps)if(!step.second.frames.empty()) {
        auto node=root.append_child("step");node.append_attribute("percent")=step.first;node.append_attribute("name")=step.second.name.c_str();
    }
    std::ostringstream out;doc.save(out,"\t");return out.str();
}
} // namespace fml
