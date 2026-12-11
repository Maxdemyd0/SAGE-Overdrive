#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

static constexpr size_t kUnitAlphaPairBytes=96;
struct UnitAlphaClock {
    uint8_t endpointPair[kUnitAlphaPairBytes]{};
    uint32_t startClient=0,lastClient=0;
    float lastAlpha=0.0f;
    bool initialized=false;
};
struct UnitAlphaStepResult {float alpha=1.0f;bool reset=false,clamped=false;};

// Interpolation age belongs to the exact previous/current endpoint pair, not
// to the logical frame number. Repeated endpoint data retains its high-water
// alpha across logical-frame increments and held intervals. Only a change in
// endpoint bytes starts a new interpolation interval.
static inline UnitAlphaStepResult UnitAlphaStep(UnitAlphaClock& state,const uint8_t* endpointPair,
                                                 uint32_t clientFrame,float clientHz,
                                                 float logicHz=15.0f) {
    UnitAlphaStepResult out{};
    if(!endpointPair||!std::isfinite(clientHz)||!std::isfinite(logicHz)||clientHz<logicHz||logicHz<=0.0f) return out;
    bool reset=!state.initialized||std::memcmp(state.endpointPair,endpointPair,kUnitAlphaPairBytes)!=0;
    if(reset){std::memcpy(state.endpointPair,endpointPair,kUnitAlphaPairBytes);state.startClient=clientFrame-1;state.lastAlpha=0.0f;state.initialized=true;out.reset=true;}
    const uint32_t age=clientFrame-state.startClient;
    float alpha=static_cast<float>(age)*logicHz/clientHz;
    if(alpha<0.0f)alpha=0.0f;else if(alpha>1.0f)alpha=1.0f;
    if(alpha<state.lastAlpha){alpha=state.lastAlpha;out.clamped=true;}
    state.lastAlpha=alpha;state.lastClient=clientFrame;out.alpha=alpha;return out;
}
