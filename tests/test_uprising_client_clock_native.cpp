#define UPRISING_CLIENT_CLOCK_NATIVE_TEST
#include "../d3d9_proxy.cpp"
#include <cassert>
#include <initializer_list>
#ifdef NDEBUG
#error Preservation tests require assertions enabled
#endif

__declspec(align(16)) static uint8_t capturedFx[512];
static uint32_t captured[9], ownerData[64];
static void* invokeEntry;
static uint32_t savedCallerEsp, returnEsp, stackTop, directionFlag;
__declspec(naked) static void CaptureCoreState() {
    __asm {
        fxsave capturedFx
        pushfd
        pushad
        mov esi,esp
        mov edi,offset captured
        mov ecx,9
        cld
        rep movsd
        popad
        popfd
        mov esp,returnEsp
        ret
    }
}
__declspec(naked) static void HoldTail() {
    __asm {
        pop edi
        jmp CaptureCoreState
    }
}
__declspec(naked) static void InvokeCore() {
    __asm {
        pushad
        mov savedCallerEsp,esp
        mov esp,stackTop
        sub esp,40h
        mov esi,offset ownerData
        mov eax,12345678h
        mov ebx,22334455h
        mov ecx,33445566h
        mov edx,44556677h
        mov edi,55667788h
        mov ebp,66778899h
        fninit
        fldpi
        fld1
        pcmpeqd xmm0,xmm0
        pcmpeqd xmm1,xmm1
        pcmpeqd xmm2,xmm2
        pcmpeqd xmm3,xmm3
        pcmpeqd xmm4,xmm4
        pcmpeqd xmm5,xmm5
        pcmpeqd xmm6,xmm6
        pcmpeqd xmm7,xmm7
        cmp directionFlag,0
        je forward
        std
        jmp ready
    forward:
        cld
    ready:
        stc
        lea eax,[esp-4]
        mov returnEsp,eax
        mov eax,12345678h
        call invokeEntry
        cld
        fninit
        mov esp,savedCallerEsp
        popad
        ret
    }
}
struct State { uint32_t regs[9];uint8_t fx[512]; };
static State Run(void* entry,bool df) {
    invokeEntry=entry;directionFlag=df?1:0;InvokeCore();
    State s{};memcpy(s.regs,captured,sizeof(captured));memcpy(s.fx,capturedFx,512);return s;
}
static uint8_t unpackModule[0x48]{};
static float unpackOutput=0;
static uint32_t unpackCaller=0x008D934A,unpackMode=0;
__declspec(naked) static void MockUnpack() {
    __asm {
        mov eax,[esp+4]
        mov dword ptr [eax],3F800000h
        mov eax,1
        cmp eax,1
        ret 8
    }
}
__declspec(naked) static void InvokeUnpack() {
    __asm {
        pushad
        mov savedCallerEsp,esp
        mov esp,stackTop
        sub esp,40h
        fninit
        fldpi
        fld1
        pcmpeqd xmm0,xmm0
        pcmpeqd xmm1,xmm1
        pcmpeqd xmm2,xmm2
        pcmpeqd xmm3,xmm3
        pcmpeqd xmm4,xmm4
        pcmpeqd xmm5,xmm5
        pcmpeqd xmm6,xmm6
        pcmpeqd xmm7,xmm7
        push unpackCaller
        push unpackMode
        push offset unpackOutput
        mov ecx,offset unpackModule
        mov ebx,22334455h
        mov edx,44556677h
        mov esi,55667788h
        mov edi,66778899h
        mov ebp,778899AAh
        cmp directionFlag,0
        je unpack_forward
        std
        jmp unpack_ready
    unpack_forward:
        cld
    unpack_ready:
        call invokeEntry
        lea esp,[esp+4]
        fxsave capturedFx
        pushfd
        pushad
        mov esi,esp
        mov edi,offset captured
        mov ecx,9
        cld
        rep movsd
        fninit
        mov esp,savedCallerEsp
        popad
        ret
    }
}
static State RunUnpack(void* entry,bool df) {
    invokeEntry=entry;directionFlag=df?1:0;InvokeUnpack();
    State s{};memcpy(s.regs,captured,sizeof(captured));memcpy(s.fx,capturedFx,512);return s;
}
static void Same(const State& a,const State& b) {
    assert(memcmp(a.regs,b.regs,sizeof(a.regs))==0);
    assert(memcmp(a.fx,b.fx,5)==0);
    assert(memcmp(a.fx+24,b.fx+24,8)==0);
    assert(memcmp(a.fx+32,b.fx+32,128)==0);
    assert(memcmp(a.fx+160,b.fx+160,128)==0);
}
static HRESULT g_presentResult=S_OK;
static HRESULT __stdcall MockPresent(void*,const RECT* a,const RECT* b,HWND window,const RGNDATA* dirty) {
    assert(!a && !b && !window && !dirty);return g_presentResult;
}
int main() {
    setvbuf(stdout,nullptr,_IONBF,0);
    auto* memory=static_cast<uint8_t*>(VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));assert(memory);
    auto* stack=static_cast<uint8_t*>(VirtualAlloc(nullptr,65536,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(stack);
    stackTop=reinterpret_cast<uint32_t>(stack+65024);
    memcpy(memory,kUprisingCoreSignature,6);
    assert(WriteJmp(memory+6,reinterpret_cast<void*>(&CaptureCoreState),5,"test core continuation"));
    assert(WriteJmp(memory+64,reinterpret_cast<void*>(&CaptureCoreState),5,"test native hold reference"));
    g_uprisingCoreContinue=reinterpret_cast<uintptr_t>(memory+6);
    g_uprisingCoreBypass=reinterpret_cast<uintptr_t>(&HoldTail);
    g_uprisingCoreFrequency.QuadPart=60000;
    for(int i=0;i<2000;++i) {
        ownerData[0x58/4]=1+(i%6);g_uprisingCoreActive=0;
        Same(Run(memory,i&1),Run(reinterpret_cast<void*>(&UprisingCoreGateThunk),i&1));
    }
    g_uprisingCoreActive=1;
    for(int i=0;i<600;++i) {
        ownerData[0x58/4]=1+(i%6);g_uprisingCoreClock={};g_uprisingCoreTestNow=0;
        Same(Run(memory,i&1),Run(reinterpret_cast<void*>(&UprisingCoreGateThunk),i&1));
        g_uprisingCoreTestNow=1000;
        Same(Run(memory+64,i&1),Run(reinterpret_cast<void*>(&UprisingCoreGateThunk),i&1));
        g_uprisingCoreTestNow=2000;
        Same(Run(memory,i&1),Run(reinterpret_cast<void*>(&UprisingCoreGateThunk),i&1));
    }
    puts("PASS: actual gate thunk preserves registers/EFLAGS/ESP/x87/SSE, original CMP flags, held-tail PUSH EDI balance, DF=0/1; 2000 OFF + 1800 active executions");
    g_uprisingCoreActive=0;

    FILE* disk=nullptr;fopen_s(&disk,"D:\\SteamLibrary\\steamapps\\common\\Command and Conquer Red Alert 3 Uprising\\Data\\ra3ep1_1.1.game","rb");assert(disk);
    struct Site{uintptr_t va;const uint8_t* signature;size_t n;};
    const uint8_t unpackEntry[]={0x83,0xEC,0x10,0x57,0x8B,0xF9},unpackDraw[]={0xE8,0xB6,0xC9,0xE5,0xFF};
    for(const auto& site:{Site{0x6352CF,kUprisingCoreSignature,6},Site{0xB7E6F0,kUprisingPresentSignature,8},Site{0x65B4D7,kUprisingLimiterSignature,6},
        Site{0x735D16,kUpUnpackCall,5},Site{0x72A320,unpackEntry,6},Site{0x8D9345,unpackDraw,5}}){
        uint8_t bytes[8];assert(fseek(disk,static_cast<long>(site.va-GHIDRA_BASE),SEEK_SET)==0);
        assert(fread(bytes,1,site.n,disk)==site.n && !memcmp(bytes,site.signature,site.n));
    }
    fseek(disk,0xB7E6F0-GHIDRA_BASE,SEEK_SET);assert(fread(memory+128,1,27,disk)==27);fclose(disk);
    uint32_t table[128]{},device[4]{},renderer[8]{};
    table[17]=reinterpret_cast<uint32_t>(&MockPresent);device[0]=reinterpret_cast<uint32_t>(table);renderer[3]=reinterpret_cast<uint32_t>(device);
    g_uprisingOriginalEnginePresent=reinterpret_cast<decltype(g_uprisingOriginalEnginePresent)>(memory+128);
    g_presentResult=S_OK;assert(UprisingEnginePresent(renderer,nullptr,0));
    g_presentResult=E_FAIL;assert(!UprisingEnginePresent(renderer,nullptr,0));
    puts("PASS: exact installed-engine signatures and original Present wrapper BOOL/HRESULT semantics (success/failure), four null Present arguments, thiscall stack cleanup");

    uint8_t expected[8]={0x90,0x90,0x90,0x90,0x90,0x90,0x90,0x90};
    memcpy(memory+256,expected,8);memcpy(memory+288,expected,8);
    UprisingInstallSite sites[2]={{memory+256,expected,{0xC3},8,0},{memory+288,expected,{0xC3},8,0}};
    memory[288]=0xCC;
    assert(!UprisingCommitSites(sites,2,false));assert(!memcmp(memory+256,expected,8) && memory[288]==0xCC);
    memcpy(memory+288,expected,8);assert(UprisingCommitSites(sites,2,false));
    assert(memory[256]==0xC3 && memory[288]==0xC3);
    puts("PASS: transaction rejects a mismatched dependent site without partial writes; complete valid transaction commits");
    g_gameBase=reinterpret_cast<HMODULE>(0x00400000);
    g_upUnpackOriginal=reinterpret_cast<void*>(&MockUnpack);
    g_upUnpackTestInputs=true;g_upUnpackTestL=130;g_upUnpackTestC=9000;
    *reinterpret_cast<uint32_t*>(unpackModule)=0x00C456F8;
    *reinterpret_cast<uint32_t*>(unpackModule+0x30)=60;
    *reinterpret_cast<uint32_t*>(unpackModule+0x34)=100;
    unpackModule[0x44]=1;
    for(int mode=0;mode<5;++mode) for(int df=0;df<2;++df) for(int i=0;i<100;++i) {
        g_upUnpackEnabled=mode!=0;g_uprisingCoreActive=mode!=1;
        unpackCaller=mode==2?0x0054F296:0x008D934A;
        unpackMode=mode==3?1:0;g_upUnpackAnchor={};
        State reference=RunUnpack(reinterpret_cast<void*>(&MockUnpack),df!=0);
        State corrected=RunUnpack(reinterpret_cast<void*>(&UprisingUnpackThunk),df!=0);
        Same(reference,corrected);
        assert(unpackOutput==(mode==4?0.5f:1.0f));
    }
    // A different generic unpack class must not be changed by this feature.
    *reinterpret_cast<uint32_t*>(unpackModule)=0x00C42678;
    RunUnpack(reinterpret_cast<void*>(&UprisingUnpackThunk),false);assert(unpackOutput==1);
    g_upUnpackEnabled=0;g_uprisingCoreActive=0;
    puts("PASS: 1000 actual unpack wrapper calls preserve GPR/EFLAGS/ESP/DF/x87/SSE; OFF, native-core OFF, UI caller, logical mode and enabled animation isolation; other unpack class excluded");
    VirtualFree(memory,0,MEM_RELEASE);VirtualFree(stack,0,MEM_RELEASE);
    return 0;
}
