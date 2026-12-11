// Presentation-only clock bridge. Existing 15-Hz writer and client identity untouched.
// Anchor raw client frames to the current logical tick: no absolute C/rate epoch assumption.
struct PresentationAnchor { uint32_t logicOwner=0, clientOwner=0, frame=0, client=0; bool valid=false; };
static PresentationAnchor g_pcAnchor;
static volatile LONG g_pcEnabled=0, g_pcBeam=0, g_pcEmpire=0;
static volatile LONG g_pcBar=0,g_pcBarCalls=0,g_pcBarSampleVersion=0;
static float g_pcConfiguredHz=60.0f;
static volatile LONG g_pcHzBits=0;
static bool g_pcDynamic=true;
static DWORD g_pcLogTick=0;
static void* g_pcOriginalUnpack=nullptr;
static uint8_t* g_pcBeamCave=nullptr;
static constexpr uintptr_t kPcBeamAddress=0x005F5765, kPcUnpackAddress=0x00726786;
static constexpr uintptr_t kPcMatchCaller=0x00937DEA;
static const uint8_t kPcBeamBytes[]={0xF3,0x0F,0x5C,0xCE,0xF3,0x0F,0x5E,0xCB};
static const uint8_t kPcUnpackBytes[]={0xE8,0x05,0x97,0xFF,0xFF};
static const char* kPcBuild="presentation-clock-rate-aware-2026-10-07-v1";
enum PcMetric { PC_BEAM_CALLS,PC_BEAM_ZERO,PC_BEAM_LIVE_ZERO,PC_UNPACK_CALLS,
    PC_UNPACK_ONE,PC_UNPACK_ACTIVE_ONE,PC_UNPACK_EARLY_ONE,PC_FALLBACK,PC_REANCHOR,PC_METRICS };
static volatile LONG g_pcCounts[PC_METRICS]{};
struct PcSample { uint32_t receiver,logic,client,start,duration,condition; float expiry,now,oldValue,newValue; };
static PcSample g_pcBeamSample{},g_pcUnpackSample{};
static volatile LONG g_pcBeamSampleVersion=0,g_pcUnpackSampleVersion=0;
static LONG g_pcBeamSamplesLogged=0,g_pcUnpackSamplesLogged=0;
struct PcBarSample { uint32_t module,owner,logic,client,start,duration,caller; uint32_t objectProgressValid; float objectProgress,oldValue,newValue; };
static PcBarSample g_pcBarSample{};
static LONG g_pcBarSamplesLogged=0;
static uint32_t g_pcSampleBeam=0,g_pcSampleUnpack=0;
static volatile LONG g_pcUnpackLateMax=0;
static float PresentationHz() {
    LONG bits=InterlockedCompareExchange(&g_pcHzBits,0,0); float v; memcpy(&v,&bits,4);return v;
}
static void PresentationSetHz(float hz) { LONG bits;memcpy(&bits,&hz,4);InterlockedExchange(&g_pcHzBits,bits); }
static void PresentationClockRateSample(bool stable,double hz) {
    if(!g_pcEnabled || !g_pcDynamic || !stable || hz<40.0 || hz>240.0 || !std::isfinite(hz))return;
    PresentationSetHz(static_cast<float>(hz)); // 2-second worker sample; no QPC in draw calls.
}
static void PresentationClockOnLogicalSample(uint32_t owner,uint32_t frame,bool reset,bool gap) {
    if(!g_pcEnabled)return;
    uint32_t clientOwner=DualRead32(reinterpret_cast<uintptr_t>(VA(0x00CE4C10)));
    if(!clientOwner){g_pcAnchor.valid=false;return;}
    uint32_t client=DualRead32(clientOwner+0x48);
    if(!g_pcAnchor.valid || reset || gap || g_pcAnchor.logicOwner!=owner ||
       g_pcAnchor.clientOwner!=clientOwner || g_pcAnchor.frame!=frame || client<g_pcAnchor.client) {
        g_pcAnchor={owner,clientOwner,frame,client,true};
        InterlockedIncrement(&g_pcCounts[PC_REANCHOR]);
    }
}
static double PresentationBridgeSeconds(uint32_t logical,uint32_t client,
                                        uint32_t anchorLogic,uint32_t anchorClient,double hz) {
    // End fraction is strictly below the next integer logical frame. Only a genuine
    // logical advancement can finish a logical duration. Pauses cannot run ahead.
    double fraction=client>=anchorClient?(client-anchorClient)*15.0/hz:0.0;
    if(fraction<0.0)fraction=0.0;
    if(fraction>0.999999)fraction=0.999999;
    return (logical+(logical==anchorLogic?fraction:0.0))/15.0;
}
static bool PresentationNow(double* seconds,uint32_t* logical,uint32_t* client) {
    uint32_t owner=DualRead32(reinterpret_cast<uintptr_t>(VA(0x00CE21A4)));
    uint32_t cowner=DualRead32(reinterpret_cast<uintptr_t>(VA(0x00CE4C10)));
    if(!owner || !cowner || !g_pcEnabled)return false;
    *logical=DualRead32(owner+0x50);*client=DualRead32(cowner+0x48);
    if(!g_pcAnchor.valid || g_pcAnchor.logicOwner!=owner || g_pcAnchor.clientOwner!=cowner ||
       g_pcAnchor.frame!=*logical || *client<g_pcAnchor.client)
        PresentationClockOnLogicalSample(owner,*logical,true,false);
    float hz=PresentationHz();if(!IsSupportedPresentationRate(hz) || !g_pcAnchor.valid)return false;
    *seconds=PresentationBridgeSeconds(*logical,*client,g_pcAnchor.frame,g_pcAnchor.client,hz);
    return true;
}
static float PresentationFade(float expiry,double now,float duration) {
    return static_cast<float>((static_cast<double>(expiry)-now)/duration);
}
static float PresentationUnpackFraction(uint32_t start,uint32_t duration,double now,
                                       bool paused,uint32_t pause) {
    if(!duration)return 0.0f;
    double elapsed=paused?static_cast<double>(pause)-start:now*15.0-start;
    double p=elapsed/duration;float value=static_cast<float>(p<0?0:p>1?1:p);
    if(p<1.0 && value>=1.0f) { uint32_t bits=0x3F7FFFFF;memcpy(&value,&bits,4); }
    return value;
}
static bool PresentationBeamEntryIsLive(uint32_t entry) {
    uint8_t allocated=0;return ReadBytesSafe(reinterpret_cast<uint8_t*>(entry),&allocated,1) && allocated!=0;
}
// PUSHAD pointer plus FXSAVE image; all original state restored, except the low
// scalar of XMM1 that the displaced SUBSS/DIVSS are meant to produce.
static void __cdecl PresentationBeam(uint32_t* r,uint8_t* fx) {
    float expiry,nominalNow,fade,fadeIn;
    memcpy(&expiry,fx+176,4);memcpy(&nominalNow,fx+256,4);
    memcpy(&fade,fx+208,4);memcpy(&fadeIn,fx+272,4);
    float result=(expiry-nominalNow)/fade;double now=nominalNow;uint32_t logical=0,client=0;
    if(g_pcBeam && std::isfinite(expiry) && fade>0 && PresentationNow(&now,&logical,&client)) {
        result=PresentationFade(expiry,now,fade);
        LONG calls=InterlockedIncrement(&g_pcCounts[PC_BEAM_CALLS]);
        float clamped=result<0?0:result>1?1:result;
        if(clamped*fadeIn<=0) {
            InterlockedIncrement(&g_pcCounts[PC_BEAM_ZERO]);
            // This branch is a currently submitted laser-manager entry, not a proof
            // of provider/target validity. Count validity only when its W3DLaserDraw
            // handle allocation flag is nonzero. This is NOT a fresh provider query.
            if(PresentationBeamEntryIsLive(r[1]))InterlockedIncrement(&g_pcCounts[PC_BEAM_LIVE_ZERO]);
        }
        if(calls==1 || ((calls&1023)==0 && g_pcBeamSamplesLogged<8)) {
            g_pcBeamSample={r[1],logical,client,0,0,0,expiry,static_cast<float>(now),
                (expiry-nominalNow)/fade,result};InterlockedIncrement(&g_pcBeamSampleVersion);
        }
    } else InterlockedIncrement(&g_pcCounts[PC_FALLBACK]);
    memcpy(fx+176,&result,4);
}
// Original helper executes first, including flags/FP side effects and return value.
// Only MATCH_UNPACKING and, with the separate bar flag, two verified UI callers
// have their output replaced. All other accessor callers retain the original result.
static void __cdecl PresentationAdjustUnpack(uint32_t* r) {
    auto* stack=reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(r)+36);
    uint32_t module=stack[0], output=stack[2], mode=stack[3], outerCaller=stack[4];
    bool visual=g_pcEmpire && outerCaller==reinterpret_cast<uint32_t>(VA(kPcMatchCaller));
    bool bar=g_pcBar && (outerCaller==reinterpret_cast<uint32_t>(VA(0x00549C66)) ||
                        outerCaller==reinterpret_cast<uint32_t>(VA(0x00A50983)));
    if((!visual && !bar) || mode || !r[7])return;
    uint8_t state[0x46];if(!ReadBytesSafe(reinterpret_cast<uint8_t*>(module),state,sizeof(state)) || !state[0x44])return;
    uint32_t duration,start,pause,owner;memcpy(&duration,state+0x38,4);memcpy(&start,state+0x3C,4);
    memcpy(&pause,state+0x40,4);memcpy(&owner,state+8,4);
    double now;uint32_t logical,client;
    if(!duration || !PresentationNow(&now,&logical,&client)){InterlockedIncrement(&g_pcCounts[PC_FALLBACK]);return;}
    float oldValue=0;ReadBytesSafe(reinterpret_cast<uint8_t*>(output),reinterpret_cast<uint8_t*>(&oldValue),4);
    float value=PresentationUnpackFraction(start,duration,now,state[0x45]!=0,pause);
    // Pointer was validated and written by the original helper immediately before us.
    *reinterpret_cast<float*>(output)=value;
    if(bar) {
        LONG barCall=InterlockedIncrement(&g_pcBarCalls);
        if(barCall==1 || ((barCall&63)==0 && g_pcBarSamplesLogged<8)) {
            float objectProgress=0.0f;
            const bool objectProgressValid=owner && ReadF32Safe(reinterpret_cast<uint8_t*>(owner+0x3F4),&objectProgress) && std::isfinite(objectProgress);
            g_pcBarSample={module,owner,logical,client,start,duration,outerCaller,
                objectProgressValid?1u:0u,objectProgress,oldValue,value};
            InterlockedIncrement(&g_pcBarSampleVersion);
        }
    }
    LONG calls=InterlockedIncrement(&g_pcCounts[PC_UNPACK_CALLS]);
    uint32_t condition=owner?(DualRead32(owner+0xA0)&0x1000):0;
    if(value>=1) {
        InterlockedIncrement(&g_pcCounts[PC_UNPACK_ONE]);
        if(condition) {
            InterlockedIncrement(&g_pcCounts[PC_UNPACK_ACTIVE_ONE]);
            if(logical<start+duration)InterlockedIncrement(&g_pcCounts[PC_UNPACK_EARLY_ONE]);
            LONG late=logical>=start+duration?static_cast<LONG>(logical-start-duration):0;
            if(late>g_pcUnpackLateMax)InterlockedExchange(&g_pcUnpackLateMax,late);
        }
    }
    if(calls==1 || ((calls&255)==0 && g_pcUnpackSamplesLogged<8)) {
        g_pcUnpackSample={module,logical,client,start,duration,condition,0,static_cast<float>(now),oldValue,value};
        InterlockedIncrement(&g_pcUnpackSampleVersion);
    }
}
__declspec(naked) static void PresentationUnpackThunk() {
    __asm {
        push ecx
        push dword ptr [esp+12]
        push dword ptr [esp+12]
        call dword ptr [g_pcOriginalUnpack]
        pushfd
        pushad
        mov ebx,esp
        sub esp,210h
        and esp,0FFFFFFF0h
        fxsave [esp]
        fninit
        cld
        push ebx
        call PresentationAdjustUnpack
        add esp,4
        fxrstor [esp]
        mov esp,ebx
        popad
        popfd
        lea esp,[esp+4]
        ret 8
    }
}
static uint8_t* PresentationEmitBeam(uint8_t* cave) {
    uint8_t* p=cave;
    const uint8_t save[]={0x9C,0x60,0x8B,0xDC,0x81,0xEC,0x10,0x02,0,0,0x83,0xE4,0xF0,
        0x0F,0xAE,0x04,0x24,0xDB,0xE3,0xFC,0x54,0x53,0xB8};
    memcpy(p,save,sizeof(save));p+=sizeof(save);
    *reinterpret_cast<uint32_t*>(p)=reinterpret_cast<uint32_t>(&PresentationBeam);p+=4;
    const uint8_t restore[]={0xFF,0xD0,0x83,0xC4,8,0x0F,0xAE,0x0C,0x24,0x8B,0xE3,0x61,0x9D,0xE9};
    memcpy(p,restore,sizeof(restore));p+=sizeof(restore);
    *reinterpret_cast<int32_t*>(p)=static_cast<int32_t>(VA(kPcBeamAddress+8)-(p+4));return p+4;
}
static bool PresentationSignature(uintptr_t address,const uint8_t* expected,size_t size) {
    if(BytesEqual(VA(address),expected,size))return true;
    uint8_t got[8]{};ReadBytesSafe(VA(address),got,size);char e[32]{},a[32]{};
    for(size_t i=0;i<size;++i){sprintf_s(e+i*3,sizeof(e)-i*3,"%02X ",expected[i]);sprintf_s(a+i*3,sizeof(a)-i*3,"%02X ",got[i]);}
    Log("PRESENTATION CLOCK SIGNATURE MISMATCH address=%08X expected=%s actual=%s FEATURE DISABLED; no subsystem writes",static_cast<unsigned>(address),e,a);return false;
}
static bool PresentationPreflight(bool beam,bool empire) {
    bool ok=true;
    if(beam) {
        const uint8_t branch[]={0x76,0x36},zero[]={0x0F,0x28,0xCC},out[]={0xF3,0x0F,0x11,0x4C,0x24,0x2C};
        ok=PresentationSignature(kPcBeamAddress,kPcBeamBytes,8) && ok;
        ok=PresentationSignature(0x005F5751,branch,2) && ok;
        ok=PresentationSignature(0x005F5772,zero,3) && ok;
        ok=PresentationSignature(0x005F5783,out,6) && ok;
    }
    if(empire) {
        const uint8_t caller[]={0xE8,0x56,0xE9,0xDE,0xFF},input[]={0x6A,0,0x51,0x8B,0xC8};
        ok=PresentationSignature(kPcUnpackAddress,kPcUnpackBytes,5) && ok;
        ok=PresentationSignature(0x00937DE5,caller,5) && ok;
        ok=PresentationSignature(0x00726781,input,5) && ok;
        const uint8_t entry[]={0x83,0xEC,0x10,0x57,0x8B,0xF9},subtract[]={0x2B,0xF5};
        ok=PresentationSignature(0x0071FE90,entry,6) && ok;
        ok=PresentationSignature(0x0071FFB1,subtract,2) && ok;
    }
    return ok;
}
static bool PresentationFreeze(HANDLE* peers,size_t* count,bool beam,bool empire) {
    *count=0;HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    if(snapshot==INVALID_HANDLE_VALUE)return false;
    THREADENTRY32 t{};t.dwSize=sizeof(t);bool ok=Thread32First(snapshot,&t)!=0;
    while(ok) {
        if(t.th32OwnerProcessID==GetCurrentProcessId() && t.th32ThreadID!=GetCurrentThreadId()) {
            if(*count==128){ok=false;break;}
            HANDLE h=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,t.th32ThreadID);
            if(!h || SuspendThread(h)==static_cast<DWORD>(-1)){if(h)CloseHandle(h);ok=false;break;}
            peers[(*count)++]=h;CONTEXT c{};c.ContextFlags=CONTEXT_CONTROL;
            if(!GetThreadContext(h,&c)){ok=false;break;}
            uintptr_t b=reinterpret_cast<uintptr_t>(VA(kPcBeamAddress)),u=reinterpret_cast<uintptr_t>(VA(kPcUnpackAddress));
            if((beam && c.Eip>=b && c.Eip<b+8) || (empire && c.Eip>=u && c.Eip<u+5)){ok=false;break;}
        }
        if(!Thread32Next(snapshot,&t)){ok=GetLastError()==ERROR_NO_MORE_FILES;break;}
    }
    CloseHandle(snapshot);return ok;
}
static bool InstallPresentationClock(bool beam,bool empire) {
    if(!beam && !empire)return true;
    if(!g_dualInstalled || !g_dualMutate || !IsRa3FastClientPreset(g_selectedFpsPreset) || g_addr.gameLogicUpdateFunc!=0x00521E90) {
        Log("PRESENTATION CLOCK REFUSED: active coherent dualclock15 and RA3 1.13 60/120 preset required");return false;
    }
    if(!PresentationPreflight(beam,empire))return false;
    uint8_t* cave=nullptr;
    if(beam) {
        cave=static_cast<uint8_t*>(VirtualAlloc(nullptr,128,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
        if(!cave)return false;PresentationEmitBeam(cave);DWORD old=0;
        if(!VirtualProtect(cave,128,PAGE_EXECUTE_READ,&old) || !FlushInstructionCache(GetCurrentProcess(),cave,128)) {
            VirtualFree(cave,0,MEM_RELEASE);return false;
        }
    }
    g_pcOriginalUnpack=VA(0x0071FE90);
    HANDLE peers[128];size_t count=0;bool ok=PresentationFreeze(peers,&count,beam,empire);
    if(ok)ok=(!beam || BytesEqual(VA(kPcBeamAddress),kPcBeamBytes,8)) && (!empire || BytesEqual(VA(kPcUnpackAddress),kPcUnpackBytes,5));
    bool attemptedBeam=false,attemptedEmpire=false;
    if(ok && beam) {
        uint8_t patch[8]={0xE9,0,0,0,0,0x90,0x90,0x90};
        *reinterpret_cast<int32_t*>(patch+1)=static_cast<int32_t>(cave-(VA(kPcBeamAddress)+5));
        attemptedBeam=true;ok=DualSilentWrite(VA(kPcBeamAddress),patch,8);
    }
    if(ok && empire) {
        uint8_t patch[5]={0xE8};
        *reinterpret_cast<int32_t*>(patch+1)=static_cast<int32_t>(reinterpret_cast<uint8_t*>(&PresentationUnpackThunk)-(VA(kPcUnpackAddress)+5));
        attemptedEmpire=true;ok=DualSilentWrite(VA(kPcUnpackAddress),patch,5);
    }
    bool restored=true;
    if(!ok) {
        if(attemptedBeam && !DualSilentWrite(VA(kPcBeamAddress),kPcBeamBytes,8))restored=false;
        if(attemptedEmpire && !DualSilentWrite(VA(kPcUnpackAddress),kPcUnpackBytes,5))restored=false;
    } else {
        g_pcBeamCave=cave;InterlockedExchange(&g_pcBeam,beam?1:0);InterlockedExchange(&g_pcEmpire,empire?1:0);InterlockedExchange(&g_pcEnabled,1);
    }
    DualResumePeers(peers,count);
    if(!ok) {
        if(cave && restored)VirtualFree(cave,0,MEM_RELEASE);
        Log("PRESENTATION CLOCK INSTALL FAILED rollback=%s beam=OFF empire=OFF",restored?"complete":"INCOMPLETE: original-math caves retained");return false;
    }
    Log("PRESENTATION CLOCK installed beam=%s @005F5765 empire=%s @00726786 (caller00937DEA only); simulation/client writers unchanged",beam?"ON":"OFF",empire?"ON":"OFF");return true;
}
static void ConfigurePresentationClockOnce() {
    bool master=IniInt("ra3_experimental_presentation_clock_fix",0)!=0;
    bool beam=master && IniInt("ra3_experimental_beam_clock_fix",0)!=0;
    bool empire=master && IniInt("ra3_experimental_empire_unpack_clock_fix",0)!=0;
    bool bar=master && IniInt("ra3_experimental_empire_unpack_bar_fix",0)!=0;
    if(bar) {
        const uint8_t first[]={0xE8,0xDA,0xCA,0x1D,0x00};
        const uint8_t second[]={0xE8,0xBD,0x5D,0xCD,0xFF};
        if(!PresentationSignature(0x00549C61,first,5) || !PresentationSignature(0x00A5097E,second,5))bar=false;
    }
    const float profileHz=IsRa3FastClientPreset(g_selectedFpsPreset)?static_cast<float>(g_selectedFpsPreset):60.0f;
    g_pcConfiguredHz=IniFloat("ra3_experimental_presentation_hz",profileHz);
    g_pcDynamic=IniInt("ra3_experimental_presentation_dynamic_rate",1)!=0;
    PresentationSetHz(g_pcConfiguredHz);g_pcLogTick=GetTickCount();
    Log("==================================================");
    Log("PRESENTATION CLOCK BUILD=%s INI=%s MASTER=%d BEAM_FLAG=%d EMPIRE_FLAG=%d",kPcBuild,g_iniPath,master?1:0,IniInt("ra3_experimental_beam_clock_fix",0),IniInt("ra3_experimental_empire_unpack_clock_fix",0));
    Log("PRESENTATION CLOCK LOGIC TARGET: 15 HZ | CLIENT TARGET: %.3f HZ | RATE SOURCE: %s; actual client identity unchanged",g_pcConfiguredHz,g_pcDynamic?"existing 2-second client counter sample; configured fallback":"configured");
    if(!master || (!beam && !empire && !bar)) {
        Log("PRESENTATION CLOCK EXPERIMENT INACTIVE / CONTROL MODE; no new sites installed");Log("==================================================");return;
    }
    if(!IsSupportedPresentationRate(g_pcConfiguredHz)) {
        Log("PRESENTATION CLOCK REFUSED: configured presentation Hz must be finite 40..240; feature disabled");Log("==================================================");return;
    }
    bool ok=InstallPresentationClock(beam,empire||bar);
    if(ok){InterlockedExchange(&g_pcEmpire,empire?1:0);InterlockedExchange(&g_pcBar,bar?1:0);}
    Log("CLEANUP BAR flag=%d installed=%d callers=00549C66,00A50983; gameplay accessors unchanged",IniInt("ra3_experimental_empire_unpack_bar_fix",0),g_pcBar);
    if(ok)Log("PRESENTATION CLOCK EXPERIMENT ACTIVE | BEAM CLOCK FIX: %s | EMPIRE UNPACK CLOCK FIX: %s | INSTALL: SUCCESS",beam?"ON":"OFF",empire?"ON":"OFF");
    else Log("PRESENTATION CLOCK EXPERIMENT INACTIVE / INSTALL FAILED");
    Log("==================================================");
}
static void LogPresentationClockIfDue() {
    if(!g_pcEnabled)return;DWORD now=GetTickCount(),elapsed=now-g_pcLogTick;if(elapsed<2000)return;g_pcLogTick=now;
    LONG c[PC_METRICS];for(int i=0;i<PC_METRICS;++i)c[i]=InterlockedExchange(&g_pcCounts[i],0);
    Log("CLEANUP BAR correctedCalls=%ld windowMs=%lu",InterlockedExchange(&g_pcBarCalls,0),elapsed);
    Log("PRESENTATION CLOCK windowMs=%lu rateHz=%.3f configuredHz=%.3f dynamic=%d beamClockFixCalls=%ld beamFadeZeroCount=%ld beamValidAtZeroFadeCount=%ld unpackProgressFixCalls=%ld unpackProgressReachedOne=%ld unpackConditionStillActiveAtOne=%ld unpackPrematureOne=%ld maxActiveLateLogicalFrames=%ld fallback=%ld reanchors=%ld (valid=allocated submitted manager entry, not provider re-resolution)",elapsed,PresentationHz(),g_pcConfiguredHz,g_pcDynamic?1:0,c[PC_BEAM_CALLS],c[PC_BEAM_ZERO],c[PC_BEAM_LIVE_ZERO],c[PC_UNPACK_CALLS],c[PC_UNPACK_ONE],c[PC_UNPACK_ACTIVE_ONE],c[PC_UNPACK_EARLY_ONE],g_pcUnpackLateMax,c[PC_FALLBACK],c[PC_REANCHOR]);
    if(c[PC_UNPACK_EARLY_ONE])Log("PRESENTATION CLOCK ERROR: unpack fraction1 before logical deadline");
    if(g_pcUnpackLateMax>3)Log("PRESENTATION CLOCK WARNING: unpack condition still active >3 logical frames after deadline; additional handoff/guard issue");
    static LONG beamSeen=0,unpackSeen=0;
    static LONG barSeen=0;
    if(g_pcBarSamplesLogged<8 && barSeen!=g_pcBarSampleVersion) {
        barSeen=g_pcBarSampleVersion;PcBarSample s=g_pcBarSample;++g_pcBarSamplesLogged;
        Log("CLEANUP BAR sample=%ld caller=%08X module=%08X owner=%08X logical=%u client=%u start=%u duration=%u oldProgress=%.6f correctedProgress=%.6f owner+3F4Valid=%u owner+3F4=%.6f",
            g_pcBarSamplesLogged,s.caller,s.module,s.owner,s.logic,s.client,s.start,s.duration,
            s.oldValue,s.newValue,s.objectProgressValid,s.objectProgress);
    }
    if(g_pcBeamSamplesLogged<8 && beamSeen!=g_pcBeamSampleVersion) {
        beamSeen=g_pcBeamSampleVersion;PcSample s=g_pcBeamSample;++g_pcBeamSamplesLogged;
        Log("PRESENTATION CLOCK beam sample=%ld entry=%08X logical=%u client=%u expirySeconds=%.6f bridgedNowSeconds=%.6f oldRawFade=%.6f newRawFade=%.6f",g_pcBeamSamplesLogged,s.receiver,s.logic,s.client,s.expiry,s.now,s.oldValue,s.newValue);
    }
    if(g_pcUnpackSamplesLogged<8 && unpackSeen!=g_pcUnpackSampleVersion) {
        unpackSeen=g_pcUnpackSampleVersion;PcSample s=g_pcUnpackSample;++g_pcUnpackSamplesLogged;
        Log("PRESENTATION CLOCK unpack sample=%ld module=%08X logical=%u client=%u start=%u duration=%u condition12=%u oldProgress=%.6f newProgress=%.6f",g_pcUnpackSamplesLogged,s.receiver,s.logic,s.client,s.start,s.duration,s.condition?1:0,s.oldValue,s.newValue);
    }
}
