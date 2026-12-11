#pragma once
#include <cmath>
#include <cstdint>

namespace uprising_presentation {
struct Anchor {
    uintptr_t logicOwner=0, clientOwner=0;
    uint32_t logical=0, client=0;
    bool valid=false;
};
inline double LogicalNow(Anchor& a,uintptr_t logicOwner,uintptr_t clientOwner,
                         uint32_t logical,uint32_t client,double hz) {
    if(!logicOwner || !clientOwner || !std::isfinite(hz) || hz<30 || hz>240) return NAN;
    if(!a.valid || a.logicOwner!=logicOwner || a.clientOwner!=clientOwner ||
       a.logical!=logical || client<a.client)
        a={logicOwner,clientOwner,logical,client,true};
    double fraction=(client-a.client)*15.0/hz;
    if(fraction>0.999999) fraction=0.999999;
    return logical+fraction;
}
inline float UnpackProgress(uint32_t start,uint32_t duration,double now,
                            uint32_t logical,bool paused,uint32_t pause) {
    if(!duration || !std::isfinite(now)) return NAN;
    const double elapsed=(paused?static_cast<double>(pause):now)-start;
    double result=elapsed/duration;
    if(result<0) result=0;
    if(result>1) result=1;
    float value=static_cast<float>(result);
    // Float rounding must not finish a duration before its logical deadline.
    const uint32_t authoritative=paused?pause:logical;
    if(value>=1 && static_cast<uint64_t>(authoritative)<static_cast<uint64_t>(start)+duration)
        value=std::nextafter(1.0f,0.0f);
    return value;
}
}
