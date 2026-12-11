// Uprising 1.1 GenericUnpackUpdate accessor, independently traced. The
// animation correction and the world-space unpack progress bar use separate,
// explicitly allowlisted returns through the same bridge. Production, AI/status
// callers and mode-1 logical queries retain the original helper output.
static LONG g_upUnpackEnabled=0, g_upUnpackBarEnabled=0;
static LONG g_upUnpackCalls=0, g_upUnpackBarCalls=0, g_upUnpackFallback=0;
static float g_upUnpackHz=60.0f;
static thread_local uprising_presentation::Anchor g_upUnpackAnchor;
static void* g_upUnpackOriginal=nullptr;
static const uint8_t kUpUnpackCall[]={0xE8,0x05,0x46,0xFF,0xFF}; // 735D16 -> 72A320
static const uint8_t kUpUnpackBarCall[]={0xE8,0x6A,0x6A,0x1E,0x00}; // 54F291 -> 735D00
#ifdef UPRISING_CLIENT_CLOCK_NATIVE_TEST
static bool g_upUnpackTestInputs=false;
static uint32_t g_upUnpackTestL=0,g_upUnpackTestC=0;
#endif
static bool UprisingUnpackFrames(uint32_t* logical,uint32_t* client,
                                uint32_t* logicOwner,uint32_t* clientOwner) {
#ifdef UPRISING_CLIENT_CLOCK_NATIVE_TEST
    if(g_upUnpackTestInputs) {*logical=g_upUnpackTestL;*client=g_upUnpackTestC;*logicOwner=1;*clientOwner=2;return true;}
#endif
    uint32_t table=0,getter=0;
    if(!ReadU32Safe(VA(0x00CF5C18),logicOwner) || !*logicOwner ||
       !ReadU32Safe(VA(0x00CF86A8),clientOwner) || !*clientOwner ||
       !ReadU32Safe(reinterpret_cast<uint8_t*>(*clientOwner),&table) || !table ||
       !ReadU32Safe(reinterpret_cast<uint8_t*>(table+0x74),&getter) ||
       getter!=reinterpret_cast<uintptr_t>(VA(0x00502D20))) return false;
    return ReadU32Safe(reinterpret_cast<uint8_t*>(*logicOwner+0x50),logical) &&
           ReadU32Safe(reinterpret_cast<uint8_t*>(*clientOwner+0x48),client);
}
static void __cdecl UprisingAdjustUnpack(uint32_t* regs) {
    auto* stack=reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(regs)+36);
    const uintptr_t caller=stack[4];
    const bool animationCaller=caller==reinterpret_cast<uintptr_t>(VA(0x008D934A));
    const bool barCaller=g_upUnpackBarEnabled &&
        caller==reinterpret_cast<uintptr_t>(VA(0x0054F296));
    if(!g_upUnpackEnabled || !InterlockedCompareExchange(&g_uprisingCoreActive,0,0) ||
       (!animationCaller && !barCaller) || stack[3] || !(regs[7]&0xFF)) return;
    const uint32_t module=stack[0],output=stack[2];
    uint8_t state[0x46]{};
    if(!ReadBytesSafe(reinterpret_cast<uint8_t*>(module),state,sizeof(state)) || !state[0x44]) return;
    uint32_t type=0,start=0,duration=0,pause=0;
    memcpy(&type,state,4);memcpy(&duration,state+0x30,4);
    memcpy(&start,state+0x34,4);memcpy(&pause,state+0x38,4);
    // Shared generic helper also serves other unpack classes; exclude them.
    if(type!=reinterpret_cast<uintptr_t>(VA(0x00C456F8))) return;
    uint32_t logical=0,client=0,logicOwner=0,clientOwner=0;
    if(!duration || !UprisingUnpackFrames(&logical,&client,&logicOwner,&clientOwner)) {
        const LONG fallbacks=InterlockedIncrement(&g_upUnpackFallback);
        if(fallbacks<=3)Log("UPRISING UNPACK PRESENTATION FALLBACK module=%08X duration=%u reason=zero-duration-or-unverified-client-getter; original output retained",module,duration);
        return;
    }
    const double now=uprising_presentation::LogicalNow(g_upUnpackAnchor,logicOwner,clientOwner,
        logical,client,g_upUnpackHz);
    const float value=uprising_presentation::UnpackProgress(start,duration,now,logical,state[0x45]!=0,pause);
    if(!std::isfinite(value)) {InterlockedIncrement(&g_upUnpackFallback);return;}
    // The original accessor just validated/wrote this same output pointer.
    float old=0;memcpy(&old,reinterpret_cast<void*>(output),4);
    memcpy(reinterpret_cast<void*>(output),&value,4);
    const LONG calls=InterlockedIncrement(barCaller?&g_upUnpackBarCalls:&g_upUnpackCalls);
    if(calls<=3 || (calls<=1024 && (calls&255)==0))
        Log("UPRISING UNPACK PRESENTATION build=unpack-clock-2026-11-07-v3 channel=%s caller=%08X module=%08X logical=%u client=%u start=%u duration=%u paused=%u rate=%.3f old=%.6f corrected=%.6f channelCalls=%ld animationCalls=%ld barCalls=%ld fallbacks=%ld",
            barCaller?"world-bar":"animation",static_cast<unsigned>(caller),module,logical,client,start,duration,
            state[0x45],g_upUnpackHz,old,value,calls,
            InterlockedCompareExchange(&g_upUnpackCalls,0,0),
            InterlockedCompareExchange(&g_upUnpackBarCalls,0,0),
            InterlockedCompareExchange(&g_upUnpackFallback,0,0));
}
#if defined(_MSC_VER) && defined(_M_IX86)
__declspec(naked) static void UprisingUnpackThunk() {
    __asm {
        push ecx
        push dword ptr [esp+12]
        push dword ptr [esp+12]
        call dword ptr [g_upUnpackOriginal]
        pushfd
        pushad
        mov ebx,esp
        sub esp,210h
        and esp,0FFFFFFF0h
        fxsave [esp]
        fninit
        cld
        push ebx
        call UprisingAdjustUnpack
        add esp,4
        fxrstor [esp]
        mov esp,ebx
        popad
        popfd
        lea esp,[esp+4]
        ret 8
    }
}
#endif
static void ConfigureUprisingUnpackPresentation() {
    if(!IsUprisingProfile())return;
    g_upUnpackBarEnabled=IniInt("uprising_experimental_unpack_bar_fix",0)!=0;
    if(!IniInt("uprising_experimental_unpack_presentation_fix",0)) {
        if(g_upUnpackBarEnabled) {
            Log("UPRISING UNPACK BAR REFUSED: enable uprising_experimental_unpack_presentation_fix with the verified native-core experiment");
            g_upUnpackBarEnabled=0;
        }
        return;
    }
    static bool attempted=false;if(attempted)return;attempted=true;
    // The observer publishes its cached identity flag later in ApplyPatches.
    // Verify independently here, as the already-installed core capability does.
    if(!(g_uprisingEngineIdentityVerified || VerifyUprising11EngineIdentity()) ||
       InterlockedCompareExchange(&g_uprisingCoreReady,0,0)!=1) {
        Log("UPRISING UNPACK PRESENTATION REFUSED: verified native-core experiment required");return;
    }
    g_upUnpackHz=IniFloat("uprising_presentation_hz",60.0f);
    if(!std::isfinite(g_upUnpackHz) || g_upUnpackHz<30 || g_upUnpackHz>240) {
        Log("UPRISING UNPACK PRESENTATION REFUSED: invalid configured rate");return;
    }
    struct Check {uintptr_t address;const uint8_t* bytes;size_t size;};
    const uint8_t entry[]={0x83,0xEC,0x10,0x57,0x8B,0xF9},subtract[]={0x2B,0xF5};
    const uint8_t draw[]={0xE8,0xB6,0xC9,0xE5,0xFF},getter[]={0x8B,0x41,0x48,0xC3};
    const Check checks[]={{0x00735D16,kUpUnpackCall,5},{0x0072A320,entry,6},
        {0x0072A441,subtract,2},{0x008D9345,draw,5},{0x00502D20,getter,4}};
    for(const auto& c:checks) {
        if(!BytesEqual(VA(c.address),c.bytes,c.size)) {
            uint8_t actual[8]{};ReadBytesSafe(VA(c.address),actual,c.size);
            char expectedText[25]{},actualText[25]{};
            for(size_t i=0;i<c.size;++i) {
                sprintf_s(expectedText+i*3,sizeof(expectedText)-i*3,"%02X ",c.bytes[i]);
                sprintf_s(actualText+i*3,sizeof(actualText)-i*3,"%02X ",actual[i]);
            }
            Log("UPRISING UNPACK SIGNATURE FAILURE address=%08X expected=%s actual=%s; feature disabled",
                static_cast<unsigned>(c.address),expectedText,actualText);return;
        }
    }
    if(g_upUnpackBarEnabled && !BytesEqual(VA(0x0054F291),kUpUnpackBarCall,sizeof(kUpUnpackBarCall))) {
        uint8_t actual[sizeof(kUpUnpackBarCall)]{};
        ReadBytesSafe(VA(0x0054F291),actual,sizeof(actual));
        Log("UPRISING UNPACK BAR SIGNATURE FAILURE address=0054F291 expected=E8 6A 6A 1E 00 actual=%02X %02X %02X %02X %02X; bar-only correction disabled",
            actual[0],actual[1],actual[2],actual[3],actual[4]);
        g_upUnpackBarEnabled=0;
    }
#if defined(_MSC_VER) && defined(_M_IX86)
    g_upUnpackOriginal=VA(0x0072A320);
    UprisingInstallSite site{VA(0x00735D16),kUpUnpackCall,{0xE8,0,0,0,0},5,0};
    *reinterpret_cast<int32_t*>(site.patch+1)=static_cast<int32_t>(reinterpret_cast<uint8_t*>(&UprisingUnpackThunk)-(site.target+5));
    if(!UprisingCommitSites(&site,1,false)) {
        Log("UPRISING UNPACK PRESENTATION REFUSED: patch transaction failed");return;
    }
    InterlockedExchange(&g_upUnpackEnabled,1);
    Log("UPRISING UNPACK PRESENTATION INSTALLED build=unpack-clock-2026-11-07-v3 site=00735D16 helper=0072A320 animationReturn=008D934A barReturn=%s configuredHz=%.3f; production/AI/mode1 callers unchanged",
        g_upUnpackBarEnabled?"0054F296":"disabled",g_upUnpackHz);
#endif
}
