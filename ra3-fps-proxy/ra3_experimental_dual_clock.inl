// RA3 1.13 architecture experiment. No alternate queue-only clock: +50 itself
// is the authoritative experimental clock; the independent client clock is untouched.
struct DualClockCadence {
    uint32_t owner = 0, frame = 0, expectedActual = 0, counterfactual = 0;
    int64_t lastQpc = 0, remainder = 0;
    bool initialized = false;
};
static DualClockCadence g_dualCadence;
static int64_t g_dualQpcFrequency = 0;
static volatile LONG g_dualInstalled = 0, g_dualMutate = 0;
static int g_dualLog = 1;
static DWORD g_dualLogTick = 0;
static const char* kDualBuildId = "dualclock15-rate-profiles-2026-10-07-v1";
static bool g_dualHaveSample = false;
static uint32_t g_dualSampleOwner = 0, g_dualSampleFrame = 0, g_dualSampleClient = 0;
static uint32_t g_dualSampleClientOwner = 0;
// Worker-side diagnostic only. Partial/load/pause/epoch windows cannot certify rate.
static int DualRateVerdict(bool stable, double outer, double phase,
                           double increments, double actualRate) {
    if (!stable || outer < 40.0 || phase < outer*2.5) return 0;
    return increments >= 12.0 && increments <= 18.0 &&
           actualRate >= 12.0 && actualRate <= 18.0 ? 1 : -1;
}
static volatile LONG g_dualActual = 0, g_dualSynthetic = 0, g_dualCounterfactual = 0;
enum DualMetric { DC_OUTER, DC_PHASE, DC_TASK, DC_SCHED_READ, DC_WAKE_READ,
    DC_WEAPON_READ, DC_CRYO_READ, DC_PROD_READ, DC_AI_READ, DC_CRYO_TASK,
    DC_PROD_TASK, DC_AI_TASK, DC_MOVEMENT_TASK, DC_INCREMENT, DC_RESET, DC_GAP, DC_METRICS };
static volatile LONG g_dualCounts[DC_METRICS]{};
enum DualSiteKind { DC_WRITER, DC_OUTER_ENTRY, DC_PHASE_ENTRY, DC_DISPATCH,
    DC_ELIGIBILITY, DC_NEXT_WAKE, DC_RELATIVE_WAKE, DC_WEAPON_DEADLINE, DC_PRODUCTION };
struct DualSite {
    uintptr_t address;
    const char* name;
    DualSiteKind kind;
    uint8_t size, absoluteOperand;
    uint8_t original[8];
};
// Every displaced instruction is complete, straight-line, and has no relative operand.
static const DualSite g_dualSites[] = {
    {0x00521F48,"authoritative logical clock",DC_WRITER,7,0,{0x01,0x6F,0x50,0x51,0xD9,0x1C,0x24}},
    {0x0063F3D0,"outer phase driver observation",DC_OUTER_ENTRY,7,0,{0x53,0x55,0x56,0x8B,0x74,0x24,0x10}},
    {0x00521E90,"phase entry observation",DC_PHASE_ENTRY,5,0,{0x83,0xEC,0x2C,0x53,0x55}},
    {0x0052246E,"task dispatch observation",DC_DISPATCH,6,0,{0x8B,0x16,0x8B,0x02,0x8B,0xCE}},
    {0x005223F1,"task eligibility clock read",DC_ELIGIBILITY,5,1,{0xA1,0xA4,0x21,0xCE,0}},
    {0x00522497,"task next wake clock read",DC_NEXT_WAKE,7,0,{0x8B,0x41,0x50,0x03,0x44,0x24,0x14}},
    {0x00704778,"relative wake clock read",DC_RELATIVE_WAKE,7,0,{0x8B,0x51,0x50,0x03,0x54,0x24,0x08}},
    {0x00704798,"virtual relative wake clock read",DC_RELATIVE_WAKE,7,0,{0x8B,0x51,0x50,0x03,0x54,0x24,0x04}},
    {0x0076CB89,"weapon firing deadline observation",DC_WEAPON_DEADLINE,6,2,{0x8B,0x0D,0xA4,0x21,0xCE,0}},
    {0x007E37A0,"production frame read observation",DC_PRODUCTION,5,1,{0xA1,0xA4,0x21,0xCE,0}}
};
static constexpr size_t kDualSiteCount = sizeof(g_dualSites)/sizeof(g_dualSites[0]);
static uint8_t* g_dualCaves = nullptr;
#ifdef RA3_DUAL_CLOCK_NATIVE_TEST
static int64_t g_dualTestNow = 0;
static int g_dualTestWriteFail = 0, g_dualTestWriteNumber = 0;
#endif

// Integer rational accumulator, evaluated only at the original logical boundary.
// Initial increment preserves the engine's first-frame convention. Epoch changes
// adopt the engine value (new game/load), never manufacture a rollback within an epoch.
static uint32_t DualAdvance(DualClockCadence& c, uint32_t owner, uint32_t actual,
                           uint32_t originalAdd, int64_t now, int64_t frequency,
                           bool mutate, bool* reset, bool* gap) {
    *reset = *gap = false;
    if (!c.initialized || c.owner != owner || actual != c.expectedActual) {
        c = DualClockCadence{}; c.initialized = true; c.owner = owner;
        c.frame = actual; c.counterfactual = actual; c.lastQpc = now;
        *reset = true;
        uint32_t room = c.frame < 0x3FFFFFFE ? 0x3FFFFFFE-c.frame : 0;
        c.frame += originalAdd < room ? originalAdd : room;
    } else {
        int64_t elapsed = now - c.lastQpc; c.lastQpc = now;
        // A pause/loading gap must not turn into a burst of gameplay catch-up.
        if (elapsed < 0 || elapsed > frequency/4) {
            c.remainder = 0; *gap = true;
        } else {
            c.remainder += elapsed * 15;
            uint32_t steps = static_cast<uint32_t>(c.remainder / frequency);
            c.remainder %= frequency;
            uint32_t room = c.frame < 0x3FFFFFFE ? 0x3FFFFFFE-c.frame : 0;
            c.frame += steps < room ? steps : room;
        }
    }
    uint32_t delta = mutate ? c.frame-actual : originalAdd;
    c.counterfactual += originalAdd;
    c.expectedActual = actual + delta;
    return delta;
}
static uint32_t DualRead32(uintptr_t p) {
    uint32_t value = 0;
    ReadBytesSafe(reinterpret_cast<uint8_t*>(p), reinterpret_cast<uint8_t*>(&value),4);
    return value;
}
static uint32_t DualTaskTarget(uint32_t receiver) {
    uint32_t vt = DualRead32(receiver);
    uint32_t target = DualRead32(vt);
    uintptr_t base = reinterpret_cast<uintptr_t>(g_gameBase);
    return target >= base && target-base < 0xD00000 ? target-base+GHIDRA_BASE : 0;
}
static void DualCreditTaskClock(uint32_t target) {
    if (target == 0x007FFC50) InterlockedIncrement(&g_dualCounts[DC_CRYO_READ]);
    if (target == 0x007E3770) InterlockedIncrement(&g_dualCounts[DC_PROD_READ]);
    if (target == 0x00803080) InterlockedIncrement(&g_dualCounts[DC_AI_READ]);
}
// PUSHAD layout: EDI,ESI,EBP,ignored ESP,EBX,EDX,ECX,EAX; EFLAGS follows.
// Return delta lives in PUSHAD's ignored ESP slot, never in a global scratch register.
static uint32_t __cdecl DualObserve(uint32_t* r, uint32_t index) {
    const DualSite& site = g_dualSites[index];
    uint32_t task = 0;
    switch (site.kind) {
    case DC_WRITER: {
        uint32_t actual = DualRead32(r[0]+0x50), originalAdd = r[2];
        LARGE_INTEGER qpc{}; QueryPerformanceCounter(&qpc);
#ifdef RA3_DUAL_CLOCK_NATIVE_TEST
        qpc.QuadPart = g_dualTestNow;
#endif
        uint32_t before = g_dualCadence.frame;
        bool reset = false, gap = false;
        bool mutate = InterlockedCompareExchange(&g_dualMutate,0,0) != 0;
        uint32_t delta = DualAdvance(g_dualCadence,r[0],actual,originalAdd,qpc.QuadPart,
                                    g_dualQpcFrequency,mutate,&reset,&gap);
        if (reset) { InterlockedIncrement(&g_dualCounts[DC_RESET]); before = actual; }
        if (gap) InterlockedIncrement(&g_dualCounts[DC_GAP]);
        InterlockedExchangeAdd(&g_dualCounts[DC_INCREMENT],g_dualCadence.frame-before);
        InterlockedExchange(&g_dualActual,actual+delta);
        InterlockedExchange(&g_dualSynthetic,g_dualCadence.frame);
        InterlockedExchange(&g_dualCounterfactual,g_dualCadence.counterfactual);
        PresentationClockOnLogicalSample(r[0],actual+delta,reset,gap);
        return delta;
    }
    case DC_OUTER_ENTRY: InterlockedIncrement(&g_dualCounts[DC_OUTER]); break;
    case DC_PHASE_ENTRY: InterlockedIncrement(&g_dualCounts[DC_PHASE]); break;
    case DC_DISPATCH:
        task = DualTaskTarget(r[1]); InterlockedIncrement(&g_dualCounts[DC_TASK]);
        if (task == 0x007FFC50) InterlockedIncrement(&g_dualCounts[DC_CRYO_TASK]);
        if (task == 0x007E3770) InterlockedIncrement(&g_dualCounts[DC_PROD_TASK]);
        if (task == 0x00803080) InterlockedIncrement(&g_dualCounts[DC_AI_TASK]);
        if (task == 0x0090C130) InterlockedIncrement(&g_dualCounts[DC_MOVEMENT_TASK]);
        break;
    case DC_ELIGIBILITY: case DC_NEXT_WAKE:
        InterlockedIncrement(&g_dualCounts[DC_SCHED_READ]);
        DualCreditTaskClock(DualTaskTarget(r[1])); break;
    case DC_RELATIVE_WAKE: {
        InterlockedIncrement(&g_dualCounts[DC_WAKE_READ]);
        // The return address at original ESP is exactly 007FFE03 for the
        // verified positive SecondaryDamageTracker -> 00704770 call.
        uint32_t caller = DualRead32(reinterpret_cast<uintptr_t>(r)+36);
        if (caller == reinterpret_cast<uintptr_t>(VA(0x007FFE03)))
            InterlockedIncrement(&g_dualCounts[DC_CRYO_READ]);
        break;
    }
    case DC_WEAPON_DEADLINE: InterlockedIncrement(&g_dualCounts[DC_WEAPON_READ]); break;
    case DC_PRODUCTION: InterlockedIncrement(&g_dualCounts[DC_PROD_READ]); break;
    }
    return 0;
}
static void DualExpected(const DualSite& site, uint8_t* bytes) {
    memcpy(bytes,site.original,site.size);
    if (site.absoluteOperand)
        *reinterpret_cast<uint32_t*>(bytes+site.absoluteOperand) = reinterpret_cast<uint32_t>(VA(0x00CE21A4));
}
static uint8_t* DualEmitCave(uint8_t* cave, size_t index) {
    const DualSite& site = g_dualSites[index]; uint8_t* p = cave;
    const uint8_t save[] = {0x9C,0x60,0x8B,0xDC,0x81,0xEC,0x10,0x02,0,0,
        0x83,0xE4,0xF0,0x0F,0xAE,0x04,0x24,0xDB,0xE3,0xFC,0x68};
    // Save x87/SSE before FNINIT; CLD is undone by POPFD, including incoming DF.
    memcpy(p,save,sizeof(save)); p+=sizeof(save);
    *reinterpret_cast<uint32_t*>(p)=static_cast<uint32_t>(index); p+=4;
    *p++=0x53; *p++=0xB8;
    *reinterpret_cast<uint32_t*>(p)=reinterpret_cast<uint32_t>(&DualObserve); p+=4;
    *p++=0xFF; *p++=0xD0;
    if (site.kind==DC_WRITER) { const uint8_t delta[]={0x89,0x43,0x0C}; memcpy(p,delta,3);p+=3; }
    const uint8_t restore[]={0x83,0xC4,0x08,0x0F,0xAE,0x0C,0x24,0x8B,0xE3,0x61,0x9D};
    memcpy(p,restore,sizeof(restore)); p+=sizeof(restore);
    if (site.kind==DC_WRITER) {
        // Ignored saved-ESP slot = original ESP-24. PUSH EAX shifts it to -20.
        // ADD computes the genuine replacement flags; POP EAX preserves them.
        const uint8_t clock[]={0x50,0x8B,0x44,0x24,0xEC,0x01,0x47,0x50,0x58,
            0x51,0xD9,0x1C,0x24};
        memcpy(p,clock,sizeof(clock)); p+=sizeof(clock);
    } else { uint8_t bytes[8];DualExpected(site,bytes);memcpy(p,bytes,site.size);p+=site.size; }
    *p++=0xE9; *reinterpret_cast<int32_t*>(p)=static_cast<int32_t>(VA(site.address+site.size)-(p+4));p+=4;
    return p;
}
static bool DualPreflight() {
    const uint8_t fld1[]={0xD9,0xE8}, ebp1[]={0xBD,1,0,0,0};
    const uint8_t call[]={0xFF,0xD0,0x83,0xF8,1};
    if (!BytesEqual(VA(0x00521F46),fld1,2) || !BytesEqual(VA(0x00521EA5),ebp1,5) ||
        !BytesEqual(VA(0x00522474),call,5)) return false;
    for (const auto& site:g_dualSites) {
        uint8_t bytes[8];DualExpected(site,bytes);
        if (!BytesEqual(VA(site.address),bytes,site.size)) return false;
    }
    return true;
}
// Patch installation uses a bounded, fail-closed suspension of peer threads.
// No logging/CRT allocation while suspended; reject a peer stopped inside any prefix.
static bool DualFreezePeers(HANDLE* peers, size_t* count) {
    *count=0;HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    if(snapshot==INVALID_HANDLE_VALUE)return false;
    THREADENTRY32 t{};t.dwSize=sizeof(t);bool ok=Thread32First(snapshot,&t)!=0;
    while(ok) {
        if(t.th32OwnerProcessID==GetCurrentProcessId() && t.th32ThreadID!=GetCurrentThreadId()) {
            if(*count==128){ok=false;break;}
            HANDLE h=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,t.th32ThreadID);
            if(!h || SuspendThread(h)==static_cast<DWORD>(-1)){if(h)CloseHandle(h);ok=false;break;}
            peers[(*count)++]=h; CONTEXT c{};c.ContextFlags=CONTEXT_CONTROL;
            if(!GetThreadContext(h,&c)){ok=false;break;}
            for(const auto& site:g_dualSites) {
                uintptr_t at=reinterpret_cast<uintptr_t>(VA(site.address));
                if(c.Eip>=at && c.Eip<at+site.size){ok=false;break;}
            }
            if(!ok)break;
        }
        if(!Thread32Next(snapshot,&t)) { ok=GetLastError()==ERROR_NO_MORE_FILES;break; }
    }
    CloseHandle(snapshot);return ok;
}
static void DualResumePeers(HANDLE* peers,size_t count) {
    while(count){HANDLE h=peers[--count];ResumeThread(h);CloseHandle(h);}
}
static bool DualSilentWrite(uint8_t* at,const uint8_t* bytes,size_t size) {
#ifdef RA3_DUAL_CLOCK_NATIVE_TEST
    if (++g_dualTestWriteNumber == g_dualTestWriteFail) return false;
#endif
    DWORD old=0;if(!VirtualProtect(at,size,PAGE_EXECUTE_READWRITE,&old))return false;
    for(size_t i=0;i<size;++i) reinterpret_cast<volatile uint8_t*>(at)[i]=bytes[i];
    DWORD unused=0;bool ok=VirtualProtect(at,size,old,&unused)!=0;
    return FlushInstructionCache(GetCurrentProcess(),at,size)!=0 && ok;
}
static bool InstallDualClock(bool mutate) {
    if(g_dualInstalled)return true;
    if(g_addr.gameLogicUpdateFunc!=0x00521E90 || !IsRa3FastClientPreset(g_selectedFpsPreset) || !DualPreflight()) {
        Log("dualclock15 REFUSED: profile/preset/signature mismatch; no experimental hooks written");return false;
    }
    LARGE_INTEGER f{};if(!QueryPerformanceFrequency(&f) || f.QuadPart<=0) {
        Log("dualclock15 REFUSED: QPC frequency unavailable");return false;
    }
    g_dualQpcFrequency=f.QuadPart;
    auto* caves=static_cast<uint8_t*>(VirtualAlloc(nullptr,kDualSiteCount*128,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    if(!caves){Log("dualclock15 REFUSED: cave allocation failed");return false;}
    for(size_t i=0;i<kDualSiteCount;++i) DualEmitCave(caves+i*128,i);
    DWORD old=0;
    if(!VirtualProtect(caves,kDualSiteCount*128,PAGE_EXECUTE_READ,&old) ||
       !FlushInstructionCache(GetCurrentProcess(),caves,kDualSiteCount*128)) {
        VirtualFree(caves,0,MEM_RELEASE);Log("dualclock15 REFUSED: cave protection/cache preparation failed");return false;
    }
    HANDLE peers[128];size_t count=0;
    bool ok=DualFreezePeers(peers,&count);
    size_t attempted=0;
    if(ok) ok=DualPreflight();
    if(ok)for(size_t i=0;i<kDualSiteCount;++i) {
        const auto& site=g_dualSites[i];uint8_t patch[8]={0xE9};
        *reinterpret_cast<int32_t*>(patch+1)=static_cast<int32_t>((caves+i*128)-(VA(site.address)+5));
        for(size_t k=5;k<site.size;++k)patch[k]=0x90;
        attempted=i+1;
        if(!DualSilentWrite(VA(site.address),patch,site.size)){ok=false;break;}
    }
    bool restored=true;
    if(!ok)for(size_t i=0;i<attempted;++i) {
        uint8_t original[8];DualExpected(g_dualSites[i],original);
        if(!DualSilentWrite(VA(g_dualSites[i].address),original,g_dualSites[i].size))restored=false;
    }
    if(ok) {g_dualCaves=caves;g_dualLogTick=GetTickCount();InterlockedExchange(&g_dualMutate,mutate?1:0);InterlockedExchange(&g_dualInstalled,1);}
    DualResumePeers(peers,count);
    if(!ok) {
        // Keep caves valid if rollback could not restore every observer. Mutation
        // remains OFF; its writer still replays the original increment.
        if(restored)VirtualFree(caves,0,MEM_RELEASE);
        Log("dualclock15 REFUSED: commit/freeze failure; rollback=%s; mutation OFF",restored?"complete":"INCOMPLETE (baseline caves retained)");return false;
    }
    Log("dualclock15 installed mode=%s sites=%zu target=15Hz QPC=%lld; authoritative GameLogic+50; client identity unchanged; no phase suppression",
        mutate?"EXPERIMENT":"OBSERVE_ONLY_CONTROL",kDualSiteCount,g_dualQpcFrequency);
    return true;
}
static void ConfigureDualClockOnce() {
    int requestedFlag=IniInt("ra3_experimental_dual_clock_15hz",0);
    int observeFlag=IniInt("ra3_experimental_dual_clock_observe_only",0);
    bool requested=requestedFlag!=0, observe=observeFlag!=0;
    g_dualLog=IniInt("ra3_experimental_dual_clock_log",1);
    Log("==================================================");
    Log("DUALCLOCK15 BUILD=%s INI=%s feature=%d observeOnly=%d log=%d",kDualBuildId,g_iniPath,requestedFlag,observeFlag,g_dualLog);
    char dllPath[MAX_PATH]{};GetModuleFileNameA(g_thisDll,dllPath,MAX_PATH);
    Log("DUALCLOCK15 LOADED DLL=%s",dllPath[0]?dllPath:"<unavailable>");
    Log("DUALCLOCK15 HOOK TARGET=00521F48 runtime=%p LOGIC TARGET: 15 HZ",VA(0x00521F48));
    if(!requested && !observe) {
        Log("DUALCLOCK15 EXPERIMENT INACTIVE / CONTROL MODE; hook install=NOT REQUESTED");
        Log("==================================================");return;
    } // OFF: install absolutely no new hooks.
    // Dedicated observation prefixes cannot coexist with the old classifiers.
    if(g_hookRa3SchedulerFrame || g_hookRa3PhaseUpdate || g_hookRa3VirtualTaskProbe ||
       g_hookRa3InnerTiming || g_hookRa3Scheduler50RwProbe || g_hookRa3PendingTimedAction ||
       g_patch60GameLogicCadence || g_patch60Phase1ClockGate || g_patch60Phase1TimestepScale ||
       IniInt("patch_ra3_scheduler_50_rollback",0) || IniInt("patch_scheduler_frame_arg_scale",0) ||
       IniInt("patch_local_scheduler_ratio",0) || IniInt("patch_60_gameplay_conversion_constants",0) ||
       IniInt("patch_60_virtual_task_frame",0) || IniInt("patch_60_phase1_late_tick_gate",0) ||
       IniInt("patch_120_engine_upgrade",1) || IniInt("patch_runtime_construction_experiments",0)) {
        Log("dualclock15 REFUSED: conflicting legacy gates/hooks/configuration; use staged INI");
        Log("DUALCLOCK15 EXPERIMENT INACTIVE / INSTALL FAILED");
        Log("==================================================");return;
    }
    bool installed=InstallDualClock(requested && !observe);
    if(!installed) Log("DUALCLOCK15 EXPERIMENT INACTIVE / INSTALL FAILED");
    else if(g_dualMutate) Log("DUALCLOCK15 EXPERIMENT ACTIVE | LOGIC TARGET: 15 HZ | MODE: EXPERIMENT | hook install=SUCCESS");
    else Log("DUALCLOCK15 EXPERIMENT INACTIVE / CONTROL MODE | hook install=SUCCESS | observation only (observeOnly overrides feature)");
    Log("==================================================");
}
static void LogDualClockIfDue() {
    // Active B always emits its bounded verification, even if optional logging is off.
    if(!g_dualInstalled || (!g_dualLog && !g_dualMutate))return;
    DWORD now=GetTickCount(), elapsed=now-g_dualLogTick;if(elapsed<2000)return;g_dualLogTick=now;
    LONG c[DC_METRICS];for(int i=0;i<DC_METRICS;++i)c[i]=InterlockedExchange(&g_dualCounts[i],0);
    uint32_t actual=g_dualActual,synthetic=g_dualSynthetic,counterfactual=g_dualCounterfactual;
    uint32_t logic=DualRead32(reinterpret_cast<uintptr_t>(VA(0x00CE21A4)));
    uint32_t liveActual=logic?DualRead32(logic+0x50):0;
    uint32_t clientOwner=DualRead32(reinterpret_cast<uintptr_t>(VA(0x00CE4C10)));
    uint32_t client=clientOwner?DualRead32(clientOwner+0x48):0;
    double seconds=elapsed/1000.0;
    bool comparable=g_dualHaveSample && logic && logic==g_dualSampleOwner &&
        liveActual>=g_dualSampleFrame && !c[DC_RESET] && !c[DC_GAP] && elapsed<=4000;
    bool clientComparable=comparable && clientOwner && clientOwner==g_dualSampleClientOwner && client>=g_dualSampleClient;
    uint32_t frameDelta=comparable?liveActual-g_dualSampleFrame:0;
    uint32_t clientDelta=clientComparable?client-g_dualSampleClient:0;
    PresentationClockRateSample(clientComparable && c[DC_OUTER]/seconds > 40.0, clientDelta/seconds);
    int verdict=DualRateVerdict(comparable,c[DC_OUTER]/seconds,c[DC_PHASE]/seconds,c[DC_INCREMENT]/seconds,frameDelta/seconds);
    Log("DUALCLOCK15 SELFVERIFY mode=%s status=%s outer/sec=%.2f phase/sec=%.2f logicalIncrements/sec=%.2f GameLogic50Delta=%u GameLogic50/sec=%.2f clientDelta=%u clientDeltaValid=%d windowMs=%lu",
        g_dualMutate?"EXPERIMENT":"CONTROL",!g_dualMutate?"CONTROL":verdict>0?"PASS":verdict<0?"ERROR":"DEFERRED_NOT_STEADY",
        c[DC_OUTER]/seconds,c[DC_PHASE]/seconds,c[DC_INCREMENT]/seconds,frameDelta,frameDelta/seconds,clientDelta,clientComparable?1:0,elapsed);
    if(g_dualMutate && verdict<0) Log("DUALCLOCK15 ERROR: ACTIVE BUT LOGIC RATE != 15 HZ; inspect installation/clock before interpreting gameplay");
    g_dualHaveSample=true;g_dualSampleOwner=logic;g_dualSampleFrame=liveActual;
    g_dualSampleClientOwner=clientOwner;g_dualSampleClient=client;
    Log("dualclock15 mode=%s windowMs=%lu outer/sec=%.2f phase/sec=%.2f tasks/sec=%.2f realGameLogic50=%u liveGameLogic50=%u experimentalFrame=%u experimentalIncrements/sec=%.2f clientFrame=%u realMinusExperimental=%lld counterfactualFastFrame=%u counterfactualMinusExperimental=%lld epochs=%ld gapsDropped=%ld",
        g_dualMutate?"EXPERIMENT":"CONTROL",elapsed,c[DC_OUTER]/seconds,c[DC_PHASE]/seconds,c[DC_TASK]/seconds,
        actual,liveActual,synthetic,c[DC_INCREMENT]/seconds,client,static_cast<int64_t>(actual)-synthetic,
        counterfactual,static_cast<int64_t>(counterfactual)-synthetic,c[DC_RESET],c[DC_GAP]);
    Log("dualclock15 consumers/window schedulerClockReads=%ld explicitWakeClockReads=%ld weaponDeadlineClockReads=%ld cryoClockReads=%ld productionClockReads=%ld aiClockReads=%ld taskCallsCryo=%ld taskCallsProduction=%ld taskCallsAI=%ld taskCallsMovement=%ld (reads count selected sites, including scheduler reads attributed to target; not exhaustive)",
        c[DC_SCHED_READ],c[DC_WAKE_READ],c[DC_WEAPON_READ],c[DC_CRYO_READ],c[DC_PROD_READ],c[DC_AI_READ],
        c[DC_CRYO_TASK],c[DC_PROD_TASK],c[DC_AI_TASK],c[DC_MOVEMENT_TASK]);
}
