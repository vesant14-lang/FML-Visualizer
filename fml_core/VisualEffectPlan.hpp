#pragma once
#include "CreativeFx.hpp"
#include <vector>

namespace fml::fx {
// A user-visible effect expands to explicit GPU passes. IDs in .fmlviz stay
// unchanged. Sources and destinations always differ; original remains readable.
enum class PassOperation { Creative, ExtractLight, GaussianX, GaussianY, CompositeLight, BlurX, BlurY, CompositeBlur };
struct PlannedPass {
    PassOperation operation;
    int input;   // 0 original, 1/2 intermediate targets
    int output;  // 1/2 intermediate, 3 destination
};
inline std::vector<PlannedPass> planEffect(const CreativePass& effect) {
    if (!effect.active()) return {};
    if(effect.type==CreativeType::Blur2D)
        return {{PassOperation::BlurX,0,1},{PassOperation::BlurY,1,2},{PassOperation::CompositeBlur,2,3}};
    if (effect.type==CreativeType::Bloom && effect.variant>=0)
        return {{PassOperation::ExtractLight,0,1},
                {PassOperation::GaussianX,1,2},
                {PassOperation::GaussianY,2,1},
                {PassOperation::CompositeLight,1,3}};
    return {{PassOperation::Creative,0,3}};
}
}
