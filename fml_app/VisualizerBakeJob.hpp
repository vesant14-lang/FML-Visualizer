#pragma once
#include "VisualizerBakeStore.hpp"

namespace fml::viz {
enum class BakeState { Idle, Pending, Complete, Canceled, Failed };
// Cooperative frame writer used by the editor's segmented preview bake. Render and identity
// callbacks run on the owner thread. One frame per step, never a whole-song loop.
class BakeJob {
    BakeWriter writer;
    BakePlan layout{};
    std::vector<unsigned char> pixels;
    std::string identity,problem;
    BakeState state=BakeState::Idle;
    BakeState fail(const std::string& error) {
        problem=error;writer.cancel();std::vector<unsigned char>().swap(pixels);
        return state=BakeState::Failed;
    }
public:
    BakeState status()const{return state;}
    const std::string& error()const{return problem;}
    std::uint64_t completedFrames()const{return layout.frames ? writer.writtenFrames() : 0;}
    std::uint64_t totalFrames()const{return layout.frames;}
    void cancel() {
        writer.cancel();std::vector<unsigned char>().swap(pixels);
        if(state==BakeState::Pending)state=BakeState::Canceled;
    }
    bool begin(const std::filesystem::path& root,const std::string& id,const BakeSpec& spec,
               const std::string& fingerprint,std::uint64_t budgetBytes=8ull*1024*1024*1024) {
        cancel();problem.clear();layout={};identity=fingerprint;
        const auto plan=planBake(spec,fingerprint.size(),budgetBytes);
        if(!plan){fail("Invalid bake plan.");return false;}
        if(!writer.begin(root,id,spec,fingerprint,budgetBytes)){fail(writer.error());return false;}
        layout=*plan;state=BakeState::Pending;return true;
    }
    template<class Identity,class Render> BakeState step(Identity currentIdentity,Render render) {
        if(state!=BakeState::Pending)return state;
        try {
            if(currentIdentity()!=identity)return fail("Bake sources changed. Regenerate from the editable layers.");
            const auto frame=writer.writtenFrames();pixels.clear();
            if(!render(layout.timeMs(frame),layout.spec.width,layout.spec.height,pixels))
                return fail("Could not render the bake frame.");
            // Includes the final frame: never publish a mixture of revisions.
            if(currentIdentity()!=identity)return fail("Bake sources changed. Regenerate from the editable layers.");
            if(!writer.append(frame,pixels))return fail(writer.error());
            if(writer.writtenFrames()==layout.frames) {
                if(!writer.publish())return fail(writer.error());
                std::vector<unsigned char>().swap(pixels);state=BakeState::Complete;
            }
        }catch(...){return fail("Could not prepare the bake frame.");}
        return state;
    }
};
} // namespace fml::viz
