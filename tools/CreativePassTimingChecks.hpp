#pragma once
#include "../fml_core/CreativePassTiming.hpp"
#include <limits>
template<class Check>void runCreativePassTimingChecks(Check check) {
    using namespace fml::fx;
    for(const auto& spec:creativeCatalog()) {
        auto pass=creativeDefaults(spec);
        const bool dynamic=spec.type==CreativeType::Liquid || spec.type==CreativeType::TubeTV;
        check(creativePassReadsTime(pass)==dynamic,"shader timing policy matches catalog default");
    }
    CreativePass p;p.type=CreativeType::Shockwave;p.params[5]=.2f;
    check(creativePassReadsTime(p),"travelling Shockwave keeps its shader clock");
    p.params[5]=std::numeric_limits<float>::quiet_NaN();check(creativePassReadsTime(p),"invalid travel value cannot drop time from key");
    p.type=CreativeType::ClassicFinish;
    for(int variant=0;variant<20;++variant) {
        p.variant=float(variant);const bool fixed=variant==11 || variant==12 || variant==13 || variant==14 || variant==16 || variant==17;
        check(creativePassReadsTime(p)!=fixed,"classic shader time policy keeps grain, glitch and unknown variants live");
    }
    p.type=static_cast<CreativeType>(999);check(creativePassReadsTime(p),"future shader IDs retain time by default");
    p.type=CreativeType::Bloom;p.time=std::numeric_limits<float>::infinity();
    check(creativePassReadsTime(p),"nonfinite shader clock is never treated as a static key");
}
