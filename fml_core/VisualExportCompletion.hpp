#pragma once
#include <cmath>
namespace fml::viz {
enum class CompletionAction { None, CloseModule, Suspend, Shutdown };
inline bool powerAction(CompletionAction action) {
    return action==CompletionAction::Suspend || action==CompletionAction::Shutdown;
}
// Session-only policy. Never serialize power authorization into a project.
struct ExportCompletion {
    CompletionAction selected=CompletionAction::None, armed=CompletionAction::None;
    bool sound=false, confirmed=false, armedSound=false, pending=false;
    double deadline=0, lastTick=0;
    void cancel() { armed=CompletionAction::None;armedSound=false;pending=false; }
    void begin() {
        cancel();
        armed=(!powerAction(selected)||confirmed) ? selected : CompletionAction::None;
        armedSound=sound;
        confirmed=false; // one export, not one application session
    }
    bool finish(bool success,bool dirty,double now) {
        if(!success || !std::isfinite(now)) {cancel();return false;}
        const bool notify=armedSound;armedSound=false;
        if(dirty && powerAction(armed)) armed=CompletionAction::None;
        pending=armed!=CompletionAction::None;
        deadline=now+30.;lastTick=now;
        return notify;
    }
    CompletionAction tick(double now,bool dirty) {
        if(!pending) return CompletionAction::None;
        // A hidden/unresponsive module must not wake up and immediately power off.
        if(!std::isfinite(now)||now<lastTick||now-lastTick>2.||(dirty&&powerAction(armed))) {
            cancel();return CompletionAction::None;
        }
        lastTick=now;
        if(now<deadline) return CompletionAction::None;
        const auto action=armed;cancel();return action;
    }
};
}
