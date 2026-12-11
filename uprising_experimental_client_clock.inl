// Uprising 1.1 only. Addresses independently traced from the installed binary.
// 006583E0 (controller virtual +94) still executes on every outer update.
// The gate is after that callback and before any phase-index mutation. Holding
// it preserves the next entire 123/456 group, instead of dropping a phase.
static LONG g_uprisingCoreReady = 0, g_uprisingCoreActive = 0;
static LONG g_uprisingCoreCalls = 0, g_uprisingCoreRuns = 0, g_uprisingCoreHolds = 0;
static LONG g_uprisingCoreResets = 0, g_uprisingEnginePresents = 0, g_uprisingEnginePresentOk = 0;
static LARGE_INTEGER g_uprisingCoreFrequency{};
static uprising_timing::NativeCoreClock g_uprisingCoreClock;
static uintptr_t g_uprisingCoreContinue = 0, g_uprisingCoreBypass = 0;
static bool (__thiscall* g_uprisingOriginalEnginePresent)(void*, int) = nullptr;
static const uint8_t kUprisingCoreSignature[] = {0x8B,0x4E,0x58,0x83,0xF9,0x06};
static const uint8_t kUprisingPresentSignature[] = {0x8B,0x41,0x0C,0x8B,0x08,0x8B,0x51,0x44};
static const uint8_t kUprisingLimiterSignature[] = {0x8B,0x35,0x94,0xCE,0xCC,0x00};
#ifdef UPRISING_CLIENT_CLOCK_NATIVE_TEST
static int64_t g_uprisingCoreTestNow = 0;
#endif

static int __cdecl UprisingCoreDue(void* owner) {
    InterlockedIncrement(&g_uprisingCoreCalls);
    if (!InterlockedCompareExchange(&g_uprisingCoreActive,0,0)) {
        InterlockedIncrement(&g_uprisingCoreRuns); return 1;
    }
    LARGE_INTEGER now{};
#ifdef UPRISING_CLIENT_CLOCK_NATIVE_TEST
    now.QuadPart = g_uprisingCoreTestNow;
#else
    if (!QueryPerformanceCounter(&now)) {
        // Restore the native limiter before permitting ungated native work.
        WriteBytes(VA(0x0065B4D7), kUprisingLimiterSignature, 6, "Uprising clock failure native fallback");
        InterlockedExchange(&g_uprisingCoreActive,0);
        InterlockedExchange(&g_uprisingCoreReady,-1);
        Log("UPRISING CLIENT CLOCK ERROR: QPC failure; native limiter restored");
        InterlockedIncrement(&g_uprisingCoreRuns); return 1;
    }
#endif
    bool reset = false;
    bool due = uprising_timing::CoreDue(g_uprisingCoreClock,reinterpret_cast<uintptr_t>(owner),
        now.QuadPart,g_uprisingCoreFrequency.QuadPart,&reset);
    if (reset) InterlockedIncrement(&g_uprisingCoreResets);
    InterlockedIncrement(due ? &g_uprisingCoreRuns : &g_uprisingCoreHolds);
    return due ? 1 : 0;
}

#if defined(_MSC_VER) && defined(_M_IX86)
__declspec(naked) static void UprisingCoreGateThunk() {
    __asm {
        pushfd
        pushad
        mov ebp,esp
        sub esp,528
        and esp,-16
        fxsave [esp]
        cld
        push esi
        call UprisingCoreDue
        add esp,4
        test eax,eax
        jz hold_group
        fxrstor [esp]
        mov esp,ebp
        popad
        popfd
        mov ecx,[esi+58h]
        cmp ecx,6
        jmp dword ptr [g_uprisingCoreContinue]
    hold_group:
        fxrstor [esp]
        mov esp,ebp
        popad
        popfd
        // Native paths PUSH EDI at 00635328 before reaching the common tail.
        // The held path bypasses that instruction and must match its stack.
        push edi
        jmp dword ptr [g_uprisingCoreBypass]
    }
}
#endif

static bool __fastcall UprisingEnginePresent(void* self, void*, int argument) {
    // This is the verified engine-owned wrapper, independent of mutable COM
    // vtables. Its return is the engine's signed HRESULT>=0 result, unchanged.
    __declspec(align(16)) uint8_t beforeFx[512], afterFx[512];
    _fxsave(beforeFx);
    if (InterlockedCompareExchange(&g_uprisingCoreActive,0,0)) PresentFrameGate();
    _fxrstor(beforeFx);
    uint32_t deviceAddress=0;
    if(ReadU32Safe(reinterpret_cast<uint8_t*>(self)+0x0C,&deviceAddress) && deviceAddress)
        SageOverlayDraw(reinterpret_cast<IDirect3DDevice9*>(deviceAddress));
    bool result = g_uprisingOriginalEnginePresent(self,argument);
    SageOverlayMeasurePresent(result);
    _fxsave(afterFx);
    InterlockedIncrement(&g_uprisingEnginePresents);
    if (result) InterlockedIncrement(&g_uprisingEnginePresentOk);
    static LONGLONG previous = 0;
    LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
    if (!previous) previous = now.QuadPart;
    const LONGLONG elapsed = now.QuadPart - previous;
    if (g_uprisingCoreFrequency.QuadPart > 0 && elapsed >= g_uprisingCoreFrequency.QuadPart * 2) {
        previous = now.QuadPart;
        const double seconds = static_cast<double>(elapsed) / g_uprisingCoreFrequency.QuadPart;
        const LONG calls=InterlockedExchange(&g_uprisingCoreCalls,0);
        const LONG runs=InterlockedExchange(&g_uprisingCoreRuns,0);
        const LONG holds=InterlockedExchange(&g_uprisingCoreHolds,0);
        const LONG presents=InterlockedExchange(&g_uprisingEnginePresents,0);
        const LONG success=InterlockedExchange(&g_uprisingEnginePresentOk,0);
        uint32_t device=0,table=0,target=0;
        const bool readable=ReadU32Safe(reinterpret_cast<uint8_t*>(self)+0x0C,&device) && device &&
            ReadU32Safe(reinterpret_cast<uint8_t*>(device),&table) && table &&
            ReadU32Safe(reinterpret_cast<uint8_t*>(table+17*4),&target);
        Log("UPRISING ENGINE FRAME build=native-core-render-2026-10-15-v1 seconds=%.4f mode=%s presents=%.3f/s engineSuccess=%.3f/s coreAttempts=%.3f/s coreRuns=%.3f/s coreHolds=%.3f/s resets=%ld renderer=%p deviceValid=%d device=%08X vtable=%08X presentTarget=%08X thread=%lu",
            seconds,InterlockedCompareExchange(&g_uprisingCoreActive,0,0)?"EXPERIMENT":"NATIVE_OBSERVER",
            presents/seconds,success/seconds,calls/seconds,runs/seconds,holds/seconds,
            InterlockedExchange(&g_uprisingCoreResets,0),self,readable?1:0,device,table,target,GetCurrentThreadId());
    }
    _fxrstor(afterFx);
    return result;
}

struct UprisingInstallSite {
    uint8_t* target; const uint8_t* expected; uint8_t patch[8]; size_t size; DWORD protection;
};
static bool UprisingCommitSites(UprisingInstallSite* sites,size_t count,bool experiment) {
    // Allocate/prepare everything before suspending peers. No logging, heap
    // allocation or CRT locking is permitted while another thread is stopped.
    DWORD ids[256]{}; HANDLE peers[256]{}; size_t n=0, suspended=0, protectedCount=0;
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    if (snapshot==INVALID_HANDLE_VALUE) return false;
    THREADENTRY32 entry{}; entry.dwSize=sizeof(entry); bool ok=true;
    if (Thread32First(snapshot,&entry)) do {
        if (entry.th32OwnerProcessID==GetCurrentProcessId() && entry.th32ThreadID!=GetCurrentThreadId()) {
            if (n==256) {ok=false;break;} ids[n++]=entry.th32ThreadID;
        }
    } while(Thread32Next(snapshot,&entry));
    CloseHandle(snapshot);
    for(size_t i=0;ok && i<count;++i) {
        ok=VirtualProtect(sites[i].target,sites[i].size,PAGE_EXECUTE_READWRITE,&sites[i].protection)!=0;
        if(ok) ++protectedCount;
    }
    for(size_t i=0;ok && i<n;++i) {
        HANDLE h=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,ids[i]);
        if(!h) {ok=false;break;}
        if(SuspendThread(h)==static_cast<DWORD>(-1)){CloseHandle(h);ok=false;break;}
        peers[suspended++]=h;
        CONTEXT context{};context.ContextFlags=CONTEXT_CONTROL;
        if(!GetThreadContext(h,&context)){ok=false;break;}
#ifdef _M_IX86
        for(size_t j=0;j<count;++j) {
            const uintptr_t start=reinterpret_cast<uintptr_t>(sites[j].target);
            if(context.Eip>=start && context.Eip<start+sites[j].size) {ok=false;break;}
        }
#endif
    }
    for(size_t i=0;ok && i<count;++i)
        ok=memcmp(sites[i].target,sites[i].expected,sites[i].size)==0;
    if(ok) {
        for(size_t i=0;i<count;++i) memcpy(sites[i].target,sites[i].patch,sites[i].size);
        ok=FlushInstructionCache(GetCurrentProcess(),nullptr,0)!=0;
        if(!ok) {
            for(size_t i=0;i<count;++i) memcpy(sites[i].target,sites[i].expected,sites[i].size);
            FlushInstructionCache(GetCurrentProcess(),nullptr,0);
        } else if(experiment) {
            InterlockedExchange(&g_uprisingCoreReady,1);
            InterlockedExchange(&g_uprisingCoreActive,1);
        }
    }
    for(size_t i=0;i<protectedCount;++i) {
        DWORD ignored=0;VirtualProtect(sites[i].target,sites[i].size,sites[i].protection,&ignored);
    }
    while(suspended) {HANDLE h=peers[--suspended];ResumeThread(h);CloseHandle(h);}
    return ok;
}

static void ConfigureUprisingClientClock() {
    if (!IsUprisingProfile() || (!IniInt("uprising_engine_frame_observer",0) &&
        !IniInt("uprising_experimental_native_core_30hz",0) &&
        !IniInt("sage_overlay",0))) return;
    static bool attempted=false;
    if (attempted) return;
    attempted=true;
    const bool experiment=IniInt("uprising_experimental_native_core_30hz",0)!=0;
    if ((experiment && g_selectedFpsPreset!=60) ||
        !(g_uprisingEngineIdentityVerified || VerifyUprising11EngineIdentity()) ||
        !QueryPerformanceFrequency(&g_uprisingCoreFrequency) || g_uprisingCoreFrequency.QuadPart<=0) {
        Log("UPRISING CLIENT CLOCK REFUSED: identity, preset, or QPC prerequisite failed");return;
    }
    struct Check { uintptr_t address; const uint8_t* expected; size_t size; };
    const Check checks[]={{0x006352CF,kUprisingCoreSignature,6},
        {0x00B7E6F0,kUprisingPresentSignature,8},{0x0065B4D7,kUprisingLimiterSignature,6}};
    for (const auto& check:checks) {
        uint8_t actual[8]{};
        if (!ReadBytesSafe(VA(check.address),actual,check.size) || memcmp(actual,check.expected,check.size)) {
            Log("UPRISING CLIENT CLOCK SIGNATURE FAILURE address=%08X expected=%02X%02X%02X%02X%02X%02X actual=%02X%02X%02X%02X%02X%02X; native timing retained",
                static_cast<unsigned>(check.address),check.expected[0],check.expected[1],check.expected[2],
                check.expected[3],check.expected[4],check.expected[5],actual[0],actual[1],actual[2],actual[3],actual[4],actual[5]);return;
        }
    }
#if defined(_MSC_VER) && defined(_M_IX86)
    uint8_t* trampoline=static_cast<uint8_t*>(VirtualAlloc(nullptr,13,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    if(!trampoline) return;
    memcpy(trampoline,kUprisingPresentSignature,8);
    trampoline[8]=0xE9;
    *reinterpret_cast<int32_t*>(trampoline+9)=static_cast<int32_t>(VA(0x00B7E6F8)-(trampoline+13));
    FlushInstructionCache(GetCurrentProcess(),trampoline,13);
    g_uprisingOriginalEnginePresent=reinterpret_cast<decltype(g_uprisingOriginalEnginePresent)>(trampoline);
    UprisingInstallSite sites[3]{};
    sites[0]={VA(0x00B7E6F0),kUprisingPresentSignature,{0xE9,0,0,0,0,0x90,0x90,0x90},8,0};
    *reinterpret_cast<int32_t*>(sites[0].patch+1)=static_cast<int32_t>(reinterpret_cast<uint8_t*>(&UprisingEnginePresent)-(sites[0].target+5));
    if (experiment) {
        g_uprisingCoreContinue=reinterpret_cast<uintptr_t>(VA(0x006352D5));
        g_uprisingCoreBypass=reinterpret_cast<uintptr_t>(VA(0x006353EF));
        sites[1]={VA(0x006352CF),kUprisingCoreSignature,{0xE9,0,0,0,0,0x90},6,0};
        *reinterpret_cast<int32_t*>(sites[1].patch+1)=static_cast<int32_t>(reinterpret_cast<uint8_t*>(&UprisingCoreGateThunk)-(sites[1].target+5));
        sites[2]={VA(0x0065B4D7),kUprisingLimiterSignature,{0xBE,60,0,0,0,0x90},6,0};
    }
    if(!UprisingCommitSites(sites,experiment?3:1,experiment)) {
        g_uprisingOriginalEnginePresent=nullptr;VirtualFree(trampoline,0,MEM_RELEASE);
        Log("UPRISING CLIENT CLOCK REFUSED: transactional peer/signature check failed; no dependent patch committed");return;
    }
    Log("UPRISING CLIENT CLOCK %s build=native-core-render-2026-10-15-v1 coreSite=006352CF continuation=006352D5 holdTarget=006353EF enginePresent=00B7E6F0 nativeDriverHz=30 sharedFrameTarget=15 presentTarget=%d; gameplay validation pending",
        experiment?"EXPERIMENT ACTIVE":"NATIVE OBSERVER INSTALLED",experiment?60:30);
#endif
}
