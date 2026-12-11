#include "../sage_overlay_policy.h"
#include <cassert>
#include <cstdio>

int main() {
    using namespace sage_overlay_policy;
    assert(IsSupportedFpsTarget(30));
    assert(IsSupportedFpsTarget(60));
    assert(!IsSupportedFpsTarget(120));
    assert(!IsSupportedFpsTarget(144));
    assert(NormalizeFpsTarget(30,60)==30);
    assert(NormalizeFpsTarget(120,60)==60);
    assert(NormalizeFpsTarget(120,144)==30);
    assert(!CanChangeFps(EngineProfile::Ra3Uprising11,false,false));
    assert(!CanChangeFps(EngineProfile::Ra3Uprising11,true,false));
    assert(CanChangeFps(EngineProfile::Ra3Uprising11,true,true));
    assert(!CanChangeFps(EngineProfile::Ra3Retail113,true,true));
    assert(!CanChangeFps(EngineProfile::Unknown,true,true));
    assert(!CanChangeGameSpeed(false));
    assert(CanChangeGameSpeed(true));
    const auto live=DecideHotReload(true,60,30,30,EngineProfile::Ra3Uprising11,true,true);
    assert(live.overlayEnabled && live.fpsTarget==60 && live.applyFpsTarget && !live.restartRequired);
    const auto restart=DecideHotReload(true,60,60,30,EngineProfile::Ra3Uprising11,true,true);
    assert(restart.fpsTarget==60 && restart.applyFpsTarget && restart.restartRequired);
    const auto locked=DecideHotReload(false,60,30,30,EngineProfile::Ra3Uprising11,true,false);
    assert(!locked.overlayEnabled && locked.fpsTarget==60 && !locked.applyFpsTarget && !locked.restartRequired);
    const auto invalid=DecideHotReload(true,120,30,30,EngineProfile::Ra3Retail113,true,true);
    assert(invalid.fpsTarget==30 && !invalid.applyFpsTarget && !invalid.restartRequired);
    assert(SpeedStopIndex(1.00f)==2); // one-third along seven labeled stops
    assert(SpeedStopIndex(1.50f)==4);
    puts("PASS: hot reload applies only overlay visibility and capability-gated 30/60 presentation target; timing-profile changes remain restart-only");
}
