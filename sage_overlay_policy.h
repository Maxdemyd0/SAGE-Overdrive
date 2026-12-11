#pragma once

namespace sage_overlay_policy {
enum class EngineProfile { Unknown, Ra3Retail113, Ra3Uprising11, Other };

inline bool IsSupportedFpsTarget(int fps) { return fps == 30 || fps == 60; }

inline bool CanChangeFps(EngineProfile profile, bool verifiedClockReady, bool clockActive) {
    return profile == EngineProfile::Ra3Uprising11 && verifiedClockReady && clockActive;
}

inline bool CanChangeGameSpeed(bool verifiedEngineSpeedAccessor) {
    return verifiedEngineSpeedAccessor;
}

inline int NormalizeFpsTarget(int requested, int fallback) {
    if (IsSupportedFpsTarget(requested)) return requested;
    return IsSupportedFpsTarget(fallback) ? fallback : 30;
}

struct HotReloadDecision {
    bool overlayEnabled;
    int fpsTarget;
    bool applyFpsTarget;
    bool restartRequired;
};

// Hot reload deliberately covers only UI visibility and the independently
// gated presentation target. Hook selection and timing patches remain startup-only.
inline HotReloadDecision DecideHotReload(bool overlayEnabled, int requestedFpsTarget,
        int requestedPreset, int selectedPreset, EngineProfile profile, bool verifiedClockReady,
        bool clockActive) {
    const int fallback = IsSupportedFpsTarget(selectedPreset) ? selectedPreset : 30;
    return {overlayEnabled, NormalizeFpsTarget(requestedFpsTarget, fallback),
        CanChangeFps(profile, verifiedClockReady, clockActive),
        requestedPreset != selectedPreset};
}

inline int SpeedStopIndex(float multiplier) {
    constexpr float stops[] = {0.50f,0.75f,1.00f,1.25f,1.50f,1.75f,2.00f};
    int best=0;
    float distance=multiplier-stops[0]; if(distance<0)distance=-distance;
    for(int i=1;i<7;++i) {
        float d=multiplier-stops[i]; if(d<0)d=-d;
        if(d<distance){distance=d;best=i;}
    }
    return best;
}
}
