#include "../uprising_timing_policy.h"
#include "../uprising_client_clock_math.h"
#include "../uprising_unpack_presentation_math.h"
#ifdef NDEBUG
#error Native policy tests require assertions enabled in Release builds
#endif

#include <cassert>
#include <cmath>
#include <cstdint>
#include <initializer_list>

int main() {
    using uprising_timing::FastModeAllowed;
    assert(uprising_timing::PhaseArgumentBucket(0) == 0);
    assert(uprising_timing::PhaseArgumentBucket(1) == 1);
    assert(uprising_timing::PhaseArgumentBucket(7) == 7);
    assert(uprising_timing::PhaseArgumentBucket(-1) == -1);
    assert(uprising_timing::PhaseArgumentBucket(8) == -1);
    assert(FastModeAllowed(true, 30, false));
    assert(!FastModeAllowed(true, 60, false));
    assert(!FastModeAllowed(true, 120, false));
    assert(FastModeAllowed(true, 60, true));
    assert(FastModeAllowed(false, 60, false)); // RA3/C&C profiles keep their existing policy.

    assert(uprising_timing::UnsignedFrameDelta(104, 100) == 4);
    assert(uprising_timing::UnsignedFrameDelta(2, 0xFFFFFFFEu) == 4); // uint32 wrap.

    double hz = 0.0;
    assert(uprising_timing::RateHz(120, 2'000'000, 1'000'000, &hz));
    assert(std::fabs(hz - 60.0) < 0.0001);
    assert(uprising_timing::RateHz(60, 2'000'000, 1'000'000, &hz));
    assert(std::fabs(hz - 30.0) < 0.0001);
    assert(!uprising_timing::RateHz(60, 0, 1'000'000, &hz)); // pause/zero interval is invalid, not zero-Hz evidence.
    assert(!uprising_timing::RateHz(60, 1'000'000, 0, &hz));
    assert(!uprising_timing::RateHz(60, 1'000'000, 1'000'000, nullptr));

    for (int outerMilli : {30000, 60000, 62500, 119880, 120000}) {
        uprising_timing::NativeCoreClock clock; bool reset=false;
        constexpr int64_t frequency=120000000;
        int groups=0, nextPhase=1, frame=0;
        for(int i=0;i<=outerMilli*120/1000;++i) {
            const int64_t now=static_cast<int64_t>(i)*frequency*1000/outerMilli;
            if(uprising_timing::CoreDue(clock,1,now,frequency,&reset)) {
                // A whole native group is consumed; a held callback cannot
                // alter the next group or drop its initialization tasks.
                assert(nextPhase==1 || nextPhase==4);
                if(nextPhase==1) ++frame;
                nextPhase=nextPhase==1?4:1; ++groups;
            }
        }
        assert(groups>=3599 && groups<=3601);
        assert(frame>=1799 && frame<=1801);
    }
    uprising_timing::NativeCoreClock clock; bool reset=false;
    assert(uprising_timing::CoreDue(clock,11,0,60000,&reset) && reset);
    assert(!uprising_timing::CoreDue(clock,11,1000,60000,&reset));
    assert(uprising_timing::CoreDue(clock,11,2000,60000,&reset));
    assert(uprising_timing::CoreDue(clock,11,602000,60000,&reset) && reset); // pause/load gap
    assert(!uprising_timing::CoreDue(clock,11,603000,60000,&reset)); // no catch-up burst
    assert(uprising_timing::CoreDue(clock,12,603001,60000,&reset) && reset); // object lifetime
    assert(uprising_timing::CoreDue(clock,12,600000,60000,&reset) && reset); // QPC reversal
    assert(!uprising_timing::CoreDue(clock,12,600001,0,&reset));

    // Irregular callbacks, not just fixed-rate sampling. Every callback stays
    // within a native 30-Hz period, so fractional debt must preserve wall time.
    clock={};
    constexpr int64_t irregularFrequency=1000000;
    const int64_t intervals[]={5000,12000,20000,30000,17000,9000};
    int64_t now=0;int steps=0;
    for(int i=0;now<120*irregularFrequency;++i) {
        if(uprising_timing::CoreDue(clock,33,now,irregularFrequency,&reset)) ++steps;
        now+=intervals[i%6];
    }
    assert(std::abs(steps-static_cast<int>(now*30/irregularFrequency))<=1);
    // A real stall intentionally discards missed debt; it must not produce a
    // burst of simulation groups on the following short callbacks.
    assert(uprising_timing::CoreDue(clock,33,now+irregularFrequency,irregularFrequency,&reset) && reset);
    assert(!uprising_timing::CoreDue(clock,33,now+irregularFrequency+5000,irregularFrequency,&reset));

    // A long frame-time spike still yields a bounded, honest average over its actual interval.
    assert(uprising_timing::RateHz(1, 250'000, 1'000'000, &hz));
    assert(std::fabs(hz - 4.0) < 0.0001);
    for(double rate:{30.0,60.0,62.5,120.0}) {
        uprising_presentation::Anchor anchor;
        float previous=0;
        for(int i=0;i<=static_cast<int>(rate*4);++i) {
            const uint32_t logical=100+static_cast<uint32_t>(i*15.0/rate);
            const double now=uprising_presentation::LogicalNow(anchor,1,2,logical,9000+i,rate);
            const float value=uprising_presentation::UnpackProgress(100,60,now,logical,false,0);
            assert(value>=previous && value>=0 && value<=1);previous=value;
            if(logical<160)assert(value<1);
        }
        assert(previous==1);
    }
    using uprising_presentation::UnpackProgress;
    assert(UnpackProgress(100,60,100,100,false,0)==0);
    assert(UnpackProgress(100,60,130,130,false,0)==0.5f);
    assert(UnpackProgress(100,60,160,160,false,0)==1);
    assert(UnpackProgress(100,60,190,190,true,130)==0.5f);
    assert(UnpackProgress(100,60,90,90,false,0)==0);
    assert(std::isnan(UnpackProgress(100,0,100,100,false,0)));
    uprising_presentation::Anchor anchor;
    assert(std::isnan(uprising_presentation::LogicalNow(anchor,1,2,100,400,NAN)));
    assert(std::isnan(uprising_presentation::LogicalNow(anchor,1,2,100,400,0)));
    assert(uprising_presentation::LogicalNow(anchor,1,2,100,400,60)==100);
    assert(uprising_presentation::LogicalNow(anchor,1,2,100,402,60)==100.5);
    assert(uprising_presentation::LogicalNow(anchor,1,2,100,9999,60)<101); // held logic cannot run ahead
    assert(uprising_presentation::LogicalNow(anchor,3,2,101,5,60)==101); // lifetime/epoch reset
    return 0;
}
