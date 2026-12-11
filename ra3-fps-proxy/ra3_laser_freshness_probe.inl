// Observation only. Pair addresses and the frame snapshot come from the original stack.
struct LaserSample {
    uint32_t receiver, vt, owner, target, slot, stamp, frame, age, reason;
    int phase, group;
};
struct LaserPair {
    uint32_t receiver, vt, owner, updates, active, missing, stale;
};
struct LaserWindow {
    uint32_t updates, active, missing, stale, ages[5], future, distinct, overflow;
    uint32_t phases[7], groups[5], sampleCount;
    LaserPair pairs[128];
    LaserSample samples[6];
};
static SRWLOCK g_laserLock = SRWLOCK_INIT;
static LaserWindow g_laserWindow{};
static DWORD g_laserLogTick;
static uint32_t g_laserStaleSamples, g_laserMissingSamples;

static void ObserveLaser(const uint32_t* regs, bool decision) {
    // pushad frame: EDI, ESI, EBP, saved ESP (after pushfd), EBX, EDX, ECX, EAX.
    const auto* stack = reinterpret_cast<const uint32_t*>(regs[3] + 4);
    const uint32_t slot = 3 - stack[3];
    if (slot > 2 || (!decision && slot != 0)) return;
    LaserSample s{};
    s.receiver = stack[6] - 0x20;
    s.vt = static_cast<uint32_t>(AddressToGhidraVA(*reinterpret_cast<const uint32_t*>(s.receiver)));
    s.owner = *reinterpret_cast<const uint32_t*>(s.receiver - 8); // module+8; receiver=module+10h
    s.phase = g_currentRa3PhaseArg;
    s.group = g_currentRa3FrameGroup;
    if (decision) {
        const auto* entry = reinterpret_cast<const uint32_t*>(regs[4]); // original EBX
        s.target = entry[0]; s.stamp = entry[1]; s.frame = stack[5]; s.slot = slot;
        s.age = s.frame - s.stamp;
        // Match the game's unsigned ADD/CMP and its missing-target precedence, including wrap.
        s.reason = regs[0] == 0 ? 1 : (s.frame > uint32_t(s.stamp + 2) ? 2 : 0);
    }
    AcquireSRWLockExclusive(&g_laserLock);
    auto& w = g_laserWindow;
    if (!decision) {
        ++w.updates;
        ++w.phases[s.phase >= 1 && s.phase <= 6 ? s.phase : 0];
        ++w.groups[s.group >= 0 && s.group <= 4 ? s.group : 0];
    } else {
        ++w.active;
        ++w.ages[s.age < 4 ? s.age : 4];
        if (s.stamp > s.frame) ++w.future; // distinguishes unsigned age wrap from genuine old stamps
        if (s.reason == 1) ++w.missing;
        if (s.reason == 2) ++w.stale;
    }
    const uint32_t start = ((s.receiver >> 4) ^ (s.vt >> 4)) & 127;
    bool found = false;
    for (uint32_t i = 0; i < 128; ++i) {
        auto& p = w.pairs[(start + i) & 127];
        if (!p.receiver) { p.receiver = s.receiver; p.vt = s.vt; p.owner = s.owner; ++w.distinct; }
        if (p.receiver != s.receiver || p.vt != s.vt) continue;
        if (!decision) ++p.updates;
        else { ++p.active; if (s.reason == 1) ++p.missing; if (s.reason == 2) ++p.stale; }
        found = true; break;
    }
    if (!found) ++w.overflow;
    // Maximum four stale + two missing details/window, and 48 + 16 for the entire launch.
    if (decision && s.reason && w.sampleCount < 6) {
        uint32_t thisReason = 0;
        for (uint32_t i=0; i<w.sampleCount; ++i) if (w.samples[i].reason == s.reason) ++thisReason;
        auto& lifetime = s.reason == 2 ? g_laserStaleSamples : g_laserMissingSamples;
        if (thisReason < (s.reason == 2 ? 4u : 2u) && lifetime < (s.reason == 2 ? 48u : 16u)) {
            w.samples[w.sampleCount++] = s; ++lifetime;
        }
    }
    ReleaseSRWLockExclusive(&g_laserLock);
}
extern "C" __declspec(noinline) void __cdecl ObserveLaserUpdate(const uint32_t* r) { ObserveLaser(r, false); }
extern "C" __declspec(noinline) void __cdecl ObserveLaserDecision(const uint32_t* r) { ObserveLaser(r, true); }

static void LogLaserFreshness(DWORD now) {
    if (!g_laserFreshnessInstalled || !g_hookRa3LaserFreshnessProbe) return;
    DWORD elapsed = now - g_laserLogTick;
    if (elapsed < 2000) return;
    LaserWindow w;
    AcquireSRWLockExclusive(&g_laserLock);
    w = g_laserWindow; memset(&g_laserWindow, 0, sizeof(g_laserWindow));
    ReleaseSRWLockExclusive(&g_laserLock);
    g_laserLogTick = now;
    const double scale = 1000.0 / elapsed;
    Log("ra3laser00756640 elapsedMs=%lu updates=%u updatesSec=%.2f activeEntries=%u activeSec=%.2f missing=%u missingSec=%.2f stale=%u staleSec=%.2f age0=%u age1=%u age2=%u age3=%u age4plus=%u futureStamp=%u distinctPairs=%u tableOverflowEvents=%u p0=%u p1=%u p2=%u p3=%u p4=%u p5=%u p6=%u group1=%u group4=%u",
        elapsed,w.updates,w.updates*scale,w.active,w.active*scale,w.missing,w.missing*scale,w.stale,w.stale*scale,
        w.ages[0],w.ages[1],w.ages[2],w.ages[3],w.ages[4],w.future,w.distinct,w.overflow,
        w.phases[0],w.phases[1],w.phases[2],w.phases[3],w.phases[4],w.phases[5],w.phases[6],w.groups[1],w.groups[4]);
    for (unsigned rank=0; rank<4; ++rank) {
        LaserPair* best=nullptr;
        for (auto& p:w.pairs) if (p.stale && (!best || p.stale>best->stale)) best=&p;
        if (!best) break;
        Log("ra3laser-top receiver=%08X vt=%08X owner=%08X updates=%u active=%u missing=%u stale=%u staleSec=%.2f",
            best->receiver,best->vt,best->owner,best->updates,best->active,best->missing,best->stale,best->stale*scale);
        best->stale=0;
    }
    for (uint32_t i=0;i<w.sampleCount;++i) {
        const auto& s=w.samples[i];
        Log("ra3laser-clear reason=%s receiver=%08X vt=%08X owner=%08X targetID=%08X slot=%u stamp=%u currentFrame=%u age=%u phase=%d group=%d",
            s.reason==2?"STALE_STAMP":"MISSING_TARGET",s.receiver,s.vt,s.owner,s.target,s.slot,s.stamp,s.frame,s.age,s.phase,s.group);
    }
}
