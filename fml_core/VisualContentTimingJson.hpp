#pragma once
#include "VisualContentTiming.hpp"
#include "../../third_party/json.hpp"
#include <stdexcept>
namespace fml::viz {
inline nlohmann::json contentClockJson(const ContentClock& c){return {{"fixed",c.fixed},{"start",c.start},{"end",c.end},{"seed",c.seed},{"phaseBase",c.phaseBase}};}
inline ContentClock readContentClock(const nlohmann::json& j) {
    if(!j.is_object())throw std::runtime_error("Invalid content clock");
    ContentClock c;c.fixed=j.value("fixed",false);c.start=j.value("start",0.f);c.end=j.value("end",0.f);
    c.seed=j.value("seed",0);
    c.phaseBase=j.value("phaseBase",c.start);
    if(!c.valid())throw std::runtime_error("Invalid content clock range");return c;
}
}
