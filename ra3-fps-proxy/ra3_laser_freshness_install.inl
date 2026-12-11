static bool InstallRa3LaserFreshnessProbe() {
    if (!g_hookRa3LaserFreshnessProbe || g_laserFreshnessInstalled) return true;
    if (g_addr.gameLogicUpdateFunc != 0x00521E90) return false;
    const uint8_t loop[] = {0x8B,0x03,0x85,0xC0,0x74,0x6D};
    const uint8_t decision[] = {0x85,0xFF,0x74,0x0C,0x8B,0x53,0x04};
    const uint8_t tail[] = {0x83,0xC2,0x02,0x39,0x54,0x24,0x14,0x76,0x0D,
        0xC7,0x03,0,0,0,0,0xC7,0x43,0x04,0,0,0,0};
    if (!BytesEqual(VA(0x00756663),loop,sizeof(loop)) ||
        !BytesEqual(VA(0x007566B9),decision,sizeof(decision)) ||
        !BytesEqual(VA(0x007566C0),tail,sizeof(tail))) {
        Log("RA3 laser freshness: signature mismatch; refused"); return false;
    }
    auto* cave = static_cast<uint8_t*>(VirtualAlloc(nullptr,512,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    if (!cave) return false;
    for (unsigned which=0;which<2;++which) {
        uint8_t* p=cave+which*256;
        const uint8_t save[]={0x9C,0x60,0x8B,0xDC,0x81,0xEC,0x10,0x02,0,0,
            0x83,0xE4,0xF0,0x0F,0xAE,0x04,0x24,0xFC,0x53};
        memcpy(p,save,sizeof(save));p+=sizeof(save);
        *p++=0xB8;
        *reinterpret_cast<uint32_t*>(p)=reinterpret_cast<uint32_t>(which?&ObserveLaserDecision:&ObserveLaserUpdate);p+=4;
        *p++=0xFF;*p++=0xD0;
        const uint8_t restore[]={0x83,0xC4,0x04,0x0F,0xAE,0x0C,0x24,0x8B,0xE3,0x61,0x9D};
        memcpy(p,restore,sizeof(restore));p+=sizeof(restore);
        if (!which) { *p++=0x8B;*p++=0x03;*p++=0x85;*p++=0xC0; } // original MOV/TEST
        else { *p++=0x85;*p++=0xFF; } // original TEST EDI
        *p++=0x0F;*p++=0x84; // relocate original JZ without changing flags
        *reinterpret_cast<int32_t*>(p)=static_cast<int32_t>(VA(which?0x007566C9:0x007566D6)-(p+4));p+=4;
        if (which) { *p++=0x8B;*p++=0x53;*p++=0x04; } // original MOV EDX,[EBX+4]
        *p++=0xE9;
        *reinterpret_cast<int32_t*>(p)=static_cast<int32_t>(VA(which?0x007566C0:0x00756669)-(p+4));
    }
    FlushInstructionCache(GetCurrentProcess(),cave,512);
    if (!WriteJmp(VA(0x00756663),cave,sizeof(loop),"RA3 laser update observation")) {
        VirtualFree(cave,0,MEM_RELEASE);return false;
    }
    if (!WriteJmp(VA(0x007566B9),cave+256,sizeof(decision),"RA3 laser decision observation")) {
        if (WriteBytes(VA(0x00756663),loop,sizeof(loop),"RA3 laser install rollback")) VirtualFree(cave,0,MEM_RELEASE);
        return false;
    }
    g_laserLogTick=GetTickCount();
    InterlockedExchange(&g_laserFreshnessInstalled,1);
    Log("RA3 laser freshness: installed 00756663 + 007566B9; original clear/threshold/return retained; intervalMs=2000 pairs=128 staleSamples=4/window,48/launch missingSamples=2/window,16/launch");
    return true;
}
