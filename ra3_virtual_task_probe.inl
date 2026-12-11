// One callsite classifier. Fixed storage, no allocation or logging on the game thread.
// The wrapper preserves GPRs, EFLAGS and x87/SSE state and resumes at the original CALL.
struct Ra3VirtualTarget {
    uint32_t target;
    uint32_t receiver, vtable, owner;
    uint32_t lastReceiver, lastVtable;
    uint32_t phase[7];
    uint32_t queueMask;
    uint32_t calls, receiverCalls, allowIntent, skipIntent;
};
struct Ra3VirtualWindow {
    uint32_t calls, overflow, distinct;
    uint32_t phase[7], group1, group4, allowIntent, skipIntent;
    int lastSchedulerFrame;
    Ra3VirtualTarget targets[128];
};
static SRWLOCK g_virtualTaskLock = SRWLOCK_INIT;
static Ra3VirtualWindow g_virtualTaskWindow{};
static DWORD g_virtualTaskLogTick = 0;

extern "C" __declspec(noinline) void __cdecl ClassifyRa3VirtualTask(const uint32_t* regs) {
    // pushad: EDI, ESI, EBP, ESP(after pushfd), EBX, EDX, ECX, EAX.
    const uint32_t receiver = regs[1];
    const uint32_t vtable = *reinterpret_cast<const uint32_t*>(receiver);
    const uint32_t target = static_cast<uint32_t>(AddressToGhidraVA(
        *reinterpret_cast<const uint32_t*>(vtable)));
    const uint32_t owner = *reinterpret_cast<const uint32_t*>(receiver + 0x10);
    const uint32_t phase = *reinterpret_cast<const uint32_t*>(regs[3] + 0x44);
    const uint32_t queueGroup = *reinterpret_cast<const uint32_t*>(regs[3] + 0x20);
    const uint32_t phaseIndex = phase <= 6 ? phase : 0;
    const bool allow = g_currentPhase1ShouldAdvanceGameLogic;
    AcquireSRWLockExclusive(&g_virtualTaskLock);
    auto& w = g_virtualTaskWindow;
    ++w.calls;
    ++w.phase[phaseIndex];
    if (phase >= 1 && phase <= 3) ++w.group1;
    if (phase >= 4 && phase <= 6) ++w.group4;
    if (allow) ++w.allowIntent; else ++w.skipIntent;
    w.lastSchedulerFrame = g_lastSchedulerFrame; // existing scheduler argument, not +0x50
    // Open addressing bounds both memory and work; a full table is reported explicitly.
    const uint32_t start = ((target >> 4) ^ (target >> 12)) & 127;
    for (uint32_t i = 0; i < 128; ++i) {
        auto& t = w.targets[(start + i) & 127];
        if (!t.target) {
            t.target = target;
            t.receiver = receiver;
            t.vtable = static_cast<uint32_t>(AddressToGhidraVA(vtable));
            t.owner = owner;
            ++w.distinct;
        }
        if (t.target != target) continue;
        ++t.calls;
        if (receiver == t.receiver && owner == t.owner &&
            AddressToGhidraVA(vtable) == t.vtable) ++t.receiverCalls;
        t.lastReceiver = receiver;
        t.lastVtable = static_cast<uint32_t>(AddressToGhidraVA(vtable));
        ++t.phase[phaseIndex];
        if (queueGroup < 4) t.queueMask |= 1u << queueGroup;
        if (allow) ++t.allowIntent; else ++t.skipIntent;
        ReleaseSRWLockExclusive(&g_virtualTaskLock);
        return;
    }
    ++w.overflow;
    ReleaseSRWLockExclusive(&g_virtualTaskLock);
}

static const char* Ra3VirtualTargetLabel(uint32_t target) {
    if (target == 0x007E3770) return "ProductionUpdate_gameplay_mixed";
    if (target == 0x00803080) return "JetAIUpdate_gameplay_mixed";
    return "unclassified";
}

static void LogRa3VirtualTaskWindow(DWORD now) {
    if (!g_hookRa3VirtualTaskProbe || !g_virtualTaskProbeInstalled) return;
    if (!g_virtualTaskLogTick) { g_virtualTaskLogTick = now; return; }
    DWORD elapsed = now - g_virtualTaskLogTick;
    if (elapsed < 2000) return;
    Ra3VirtualWindow snapshot;
    AcquireSRWLockExclusive(&g_virtualTaskLock);
    snapshot = g_virtualTaskWindow;
    memset(&g_virtualTaskWindow, 0, sizeof(g_virtualTaskWindow));
    ReleaseSRWLockExclusive(&g_virtualTaskLock);
    g_virtualTaskLogTick = now;
    const double scale = 1000.0 / elapsed;
    Log("ra3task00522474 elapsedMs=%lu calls=%u cps=%.2f distinct=%u overflow=%u p0=%u p1=%u p2=%u p3=%u p4=%u p5=%u p6=%u g1=%u g4=%u allowIntent=%u skipIntent=%u schedulerArg=%d",
        elapsed, snapshot.calls, snapshot.calls * scale, snapshot.distinct, snapshot.overflow,
        snapshot.phase[0], snapshot.phase[1], snapshot.phase[2], snapshot.phase[3],
        snapshot.phase[4], snapshot.phase[5], snapshot.phase[6], snapshot.group1, snapshot.group4,
        snapshot.allowIntent, snapshot.skipIntent, snapshot.lastSchedulerFrame);
    // Top twelve plus the two statically resolved gameplay targets, if outside that top twelve.
    uint32_t reported = 0;
    for (unsigned rank = 0; rank < 14; ++rank) {
        Ra3VirtualTarget* best = nullptr;
        for (auto& t : snapshot.targets) {
            if (!t.calls) continue;
            if (rank >= 12 && t.target != 0x007E3770 && t.target != 0x00803080) continue;
            if (!best || t.calls > best->calls) best = &t;
        }
        if (!best) break;
        auto& t = *best;
        Log("ra3task-target target=%08X class=%s calls=%u cps=%.2f receiver=%08X vt=%08X owner=%08X receiverCalls=%u receiverCps=%.2f lastReceiver=%08X lastVt=%08X p0=%u p1=%u p2=%u p3=%u p4=%u p5=%u p6=%u queueMask=%X allowIntent=%u skipIntent=%u",
            t.target, Ra3VirtualTargetLabel(t.target), t.calls, t.calls * scale,
            t.receiver, t.vtable, t.owner, t.receiverCalls, t.receiverCalls * scale,
            t.lastReceiver, t.lastVtable, t.phase[0], t.phase[1], t.phase[2], t.phase[3],
            t.phase[4], t.phase[5], t.phase[6], t.queueMask, t.allowIntent, t.skipIntent);
        reported += t.calls;
        t.calls = 0;
    }
    if (reported < snapshot.calls)
        Log("ra3task-other calls=%u cps=%.2f (unprinted targets plus overflow)",
            snapshot.calls - reported, (snapshot.calls - reported) * scale);
}
