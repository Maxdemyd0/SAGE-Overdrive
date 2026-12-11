#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <windows.h>
#include <tlhelp32.h>
#include <mmsystem.h>
#include <commctrl.h>
#include <wincrypt.h>

#define Direct3DCreate9 SDK_Direct3DCreate9
#include <d3d9.h>
#undef Direct3DCreate9

#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include "ra3_client_rate.h"
#include "uprising_timing_policy.h"
#include "uprising_client_clock_math.h"
#include "sage_overlay_policy.h"
#include <limits>
#include "ra3_presentation_sync.h"
#include "ra3_extended_zoom_math.h"
#ifdef _MSC_VER
#include <intrin.h>
#endif

static constexpr uintptr_t GHIDRA_BASE = 0x00400000;

// RA3 Uprising 1.1 timing targets found in Ghidra/x32dbg.
static constexpr uintptr_t VA_LOCAL_FRAME_LIMITER_CAP = 0x0065B4D7; // mov esi,[DAT_00CCCE94]
static constexpr uintptr_t VA_LOCAL_SCHEDULER_RATIO   = 0x00648406; // DAT_00CCCE94 / DAT_00CCCE90
static constexpr uintptr_t VA_SCHEDULER_FRAME_FUNC    = 0x006482E0;
static constexpr uintptr_t VA_GAME_LOGIC_UPDATE_FUNC  = 0x005274C0; // Scheduler vtable + 0x34; phase 1 advances sim.
static constexpr uintptr_t VA_PHASE1_FRAME_INCREMENT  = 0x00527578; // add [scheduler+50h], ebp inside phase-1 update.
static constexpr uintptr_t VA_SCHEDULER_PRIMARY_UPDATE_CALL = 0x006483F8;
static constexpr uintptr_t VA_SCHEDULER_EXTRA_UPDATE_CALL   = 0x00648450;
static constexpr uintptr_t VA_DRAWABLE_PASS_FUNC       = 0x00648540;
static constexpr uintptr_t VA_TERRAIN_RENDER_FUNC      = 0x005EC8B0;
static constexpr uintptr_t VA_UNIT_RENDER_FUNC         = 0x005F5890;
static constexpr uintptr_t VA_STRUCTURE_RENDER_FUNC    = 0x005EC990;
static constexpr uintptr_t VA_DRAWABLE_LIST_GLOBAL     = 0x00CCDF20;
static constexpr uintptr_t VA_LOCAL_WAIT_SCALE_INSTR  = 0x0065B50E; // fmul dword ptr [00CCD41C]
static constexpr uintptr_t VA_LOCAL_TIMESTEP_SCALE_INSTR = 0x0064846C; // mulss xmm0,dword ptr [00C237D0]

// ModelConditionState factory target.
// FUN_00496200 allocates 0xEC bytes and writes the new state pointer through param_3.
static constexpr uintptr_t VA_MODEL_CONDITION_STATE_FACTORY = 0x00496200;
static constexpr uintptr_t VA_MODEL_CONDITION_STATE_PARSER = 0x0048F0B0;
static constexpr uintptr_t VA_MODEL_CONDITION_MASK_FROM_NAME = 0x0047E180;
static constexpr uintptr_t VA_BASE_RA3_MODEL_CONDITION_STATE_FACTORY = 0x00491BE0;
static constexpr uintptr_t VA_BASE_RA3_MODEL_CONDITION_STATE_PARSER = 0x0048A170;
static constexpr uintptr_t VA_BASE_RA3_SCRIPTED_MODEL_DRAW_MODULE_DATA_PARSER = 0x004B06C0;

// Likely W3DScriptedModelDrawModuleData parser.
// It parses child ModelConditionState entries into module + 0x1E0 / +0x1E4.
static constexpr uintptr_t VA_SCRIPTED_MODEL_DRAW_MODULE_DATA_PARSER = 0x004B5EB0;

// Runtime model-condition setters. Object live condition mask starts at object + 0xA4.
static constexpr uintptr_t VA_LIVE_CONDITION_SET_ONE = 0x00733D90;
static constexpr uintptr_t VA_LIVE_CONDITION_SET_MASK = 0x00733E20;
static constexpr uintptr_t VA_RUNTIME_DRAWABLE_FLAG_SET = 0x007416E0;
static constexpr uintptr_t VA_RUNTIME_DRAWABLE_FLAG_CLEAR = 0x00741800;
static constexpr uintptr_t VA_OBJECT_RENDER_DIRTY = 0x00733CF0;
static constexpr uintptr_t VA_OBJECT_PRIMARY_DRAW_MODULE = 0x007361C0;

// Timing globals for logging.
static constexpr uintptr_t VA_FRAME_CAP_GLOBAL = 0x00CCCE94;
static constexpr uintptr_t VA_FRAME_MIN_GLOBAL = 0x00CCCE90;
static constexpr uintptr_t VA_LAST_ACCEPT_TIME = 0x00CFFF24;
static constexpr uintptr_t VA_LAST_FRAME_TIME  = 0x00CFFF20;
static constexpr uintptr_t VA_EXTRA_WAIT_TOTAL = 0x00CFFF18;
static constexpr uintptr_t VA_EXTRA_WAIT_LAST  = 0x00CFFF1C;
static constexpr uintptr_t VA_ORIGINAL_WAIT_SCALE = 0x00CCD41C;
static constexpr uintptr_t VA_ORIGINAL_TIMESTEP_SCALE = 0x00C237D0;
static constexpr uintptr_t VA_CAMERA_MANAGER_GLOBAL = 0x00CF870C;

struct GameAddressProfile {
    const char* name;
    int engineFamily;
    uintptr_t localFrameLimiterCap;
    uintptr_t localFrameLimiterMin;
    uintptr_t localSchedulerRatio;
    uintptr_t schedulerFrameFunc;
    uintptr_t schedulerPrimaryUpdateCall;
    uintptr_t schedulerExtraUpdateCall;
    uintptr_t gameLogicUpdateFunc;
    uintptr_t phase1FrameIncrement;
    uintptr_t drawablePassFunc;
    uintptr_t terrainRenderFunc;
    uintptr_t unitRenderFunc;
    uintptr_t structureRenderFunc;
    uintptr_t drawableListGlobal;
    uintptr_t localWaitScaleInstr;
    uintptr_t localTimestepScaleInstr;
    uintptr_t modelConditionStateFactory;
    uintptr_t scriptedModelDrawModuleDataParser;
    uintptr_t liveConditionSetOne;
    uintptr_t liveConditionSetMask;
    uintptr_t frameCapGlobal;
    uintptr_t frameMinGlobal;
    uintptr_t lastAcceptTime;
    uintptr_t lastFrameTime;
    uintptr_t extraWaitTotal;
    uintptr_t extraWaitLast;
    uintptr_t originalWaitScale;
    uintptr_t originalTimestepScale;
    uintptr_t schedulerObjectGlobal;
    uintptr_t renderObjectGlobal;
    uintptr_t modelConditionStateParser;
    uintptr_t modelConditionMaskFromName;
    uintptr_t runtimeDrawableFlagSet;
    uintptr_t runtimeDrawableFlagClear;
    uintptr_t objectRenderDirty;
    uintptr_t objectPrimaryDrawModule;
    size_t liveConditionMaskOffset;
    size_t runtimeFlagsOffset;
    size_t drawLinkOffset;
    uintptr_t renderElapsedSubInstr;
    uintptr_t cameraManagerGlobal;
    uintptr_t durationFramesPerMsecConst;
    uintptr_t secondsPerLogicFrameConst;
    uintptr_t logicFramesPerSecondConst;
    uintptr_t taskFrameCompareRead;
    uintptr_t taskFrameScheduleRead;
    uintptr_t phase1LateTickCall;
};

enum GameEngineFamily {
    ENGINE_RA3 = 0,
    ENGINE_CNC3 = 1
};

// ModelConditionState layouts. Uprising's parser copies 8-dword masks into
// +0xA8/+0xC8; base RA3 1.13 copies 9-dword masks into +0xA4/+0xC8/+0xEC.
// The construction bits we touch are in the first 8 dwords for both layouts.
static constexpr size_t UPRISING_STATE_REQUIRED_MASK = 0xA8;
static constexpr size_t UPRISING_STATE_EXCLUDED_MASK = 0xC8;
static constexpr size_t BASE_RA3_STATE_REQUIRED_MASK = 0xA4;
static constexpr size_t BASE_RA3_STATE_EXCLUDED_MASK = 0xC8;
static constexpr size_t STATE_REQUIRED_MASK = UPRISING_STATE_REQUIRED_MASK;
static constexpr size_t STATE_EXCLUDED_MASK = UPRISING_STATE_EXCLUDED_MASK;
static constexpr size_t MASK_DWORDS = 8;
static constexpr size_t MODEL_CONDITION_AWAITING_CONSTRUCTION = 51;
static constexpr size_t MODEL_CONDITION_PARTIALLY_CONSTRUCTED = 52;
static constexpr size_t MODEL_CONDITION_ACTIVELY_BEING_CONSTRUCTED = 53;
static constexpr size_t MODEL_CONDITION_ACTIVELY_CONSTRUCTING = 56;
static constexpr size_t UPRISING_LIVE_CONDITION_MASK = 0xA4;
static constexpr size_t UPRISING_RUNTIME_FLAGS = 0xA8;
static constexpr size_t UPRISING_DRAW_LINK = 0x428;
static constexpr size_t BASE_RA3_LIVE_CONDITION_MASK = 0xA0;
static constexpr size_t BASE_RA3_RUNTIME_FLAGS = 0xA4;
static constexpr size_t BASE_RA3_DRAW_LINK = 0x418;
static constexpr size_t LIVE_CONDITION_MASK_DWORDS = 15;

using Direct3DCreate9Fn = IDirect3D9* (WINAPI*)(UINT);
using TaskDialogIndirectFn = HRESULT (WINAPI*)(const TASKDIALOGCONFIG*, int*, int*, BOOL*);
using DevicePresentFn = HRESULT (STDMETHODCALLTYPE*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using DevicePresentExFn = HRESULT (STDMETHODCALLTYPE*)(void*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);
using DeviceEndSceneFn = HRESULT (STDMETHODCALLTYPE*)(IDirect3DDevice9*);
using DeviceResetFn = HRESULT (STDMETHODCALLTYPE*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using SwapChainPresentFn = HRESULT (STDMETHODCALLTYPE*)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, DWORD);
using TimeBeginPeriodFn = MMRESULT (WINAPI*)(UINT);
using SchedulerFrameFn = void (__thiscall*)(void*, int);
using GameLogicUpdateFn = void (__thiscall*)(void*, int);
using VoidThiscallFn = void (__thiscall*)(void*);
using ModelConditionStateFactoryFn = void (__cdecl*)(uint32_t, uint32_t, uint32_t*, uint32_t);
using ModelConditionStateParserFn = void (__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t);
using ScriptedModelDrawModuleDataParserFn = void (__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t);
using LiveConditionSetOneFn = void (__thiscall*)(uint32_t, uint32_t, uint32_t);
using LiveConditionSetMaskFn = void (__thiscall*)(uint32_t, uint32_t*, uint32_t);
using RuntimeDrawableFlagSetFn = void (__thiscall*)(void*, uint32_t);
using ModelConditionMaskFromNameFn = void (__thiscall*)(uint32_t*, const char*);
using ObjectRenderDirtyFn = void (__thiscall*)(uint32_t);
using ObjectPrimaryDrawModuleFn = uint32_t (__thiscall*)(uint32_t);
using DrawModuleRefreshFn = void (__thiscall*)(uint32_t, uint32_t, int);

static const GUID IID_IDirect3D9_Local =
    { 0x81bdcbca, 0x64d4, 0x426d, { 0xae, 0x8d, 0xad, 0x01, 0x47, 0xf4, 0x27, 0x5c } };
// Read-only route probe for the D3D9Ex device interface. This is queried only
// for an explicitly enabled, exact-identity Uprising observer run.
static const GUID IID_IDirect3DDevice9Ex_SAGE =
    { 0xb18b10ce, 0x2649, 0x405a, { 0x87, 0x0f, 0x95, 0xf7, 0x77, 0xd4, 0x31, 0x3a } };

static HMODULE g_realD3D9 = nullptr;
static HMODULE g_gameBase = nullptr;
static HMODULE g_thisDll = nullptr;

static char g_iniPath[MAX_PATH]{};
static char g_logPath[MAX_PATH]{};

static CRITICAL_SECTION g_logLock;
static bool g_logLockReady = false;
static bool LiveObjectHasConstructionActive(uint32_t objectPtr);
static bool HookLiveConditionSetOne();
static bool HookLiveConditionSetMask();
static bool HookRuntimeDrawableFlagSet();
static bool HookRuntimeDrawableFlagClear();
static bool ReadU32Safe(uint8_t* p, uint32_t* out);
static bool ReadF32Safe(uint8_t* p, float* out);
static void BuildSchedulerRatioExpected(uint8_t* out, size_t len);
static void SageOverlayOnDeviceCreated(HWND window, IDirect3DDevice9* device);
static void SageOverlayDraw(IDirect3DDevice9* device);
static void SageOverlayPollConfigReload(IDirect3DDevice9* device);
static void SageOverlayMeasurePresent(bool success);

static ModelConditionStateFactoryFn g_originalFactory = nullptr;
static ModelConditionStateParserFn g_originalStateParser = nullptr;
static SchedulerFrameFn g_originalSchedulerFrame = nullptr;
static GameLogicUpdateFn g_originalGameLogicUpdate = nullptr;
static VoidThiscallFn g_originalDrawablePass = nullptr;
static VoidThiscallFn g_originalTerrainRender = nullptr;
static VoidThiscallFn g_originalUnitRender = nullptr;
static VoidThiscallFn g_originalStructureRender = nullptr;
static ScriptedModelDrawModuleDataParserFn g_originalModuleParser = nullptr;
static LiveConditionSetOneFn g_originalLiveConditionSetOne = nullptr;
static LiveConditionSetMaskFn g_originalLiveConditionSetMask = nullptr;
static RuntimeDrawableFlagSetFn g_originalRuntimeFlagSet = nullptr;
static VoidThiscallFn g_originalRuntimeFlagClear = nullptr;
static ObjectRenderDirtyFn g_originalObjectRenderDirty = nullptr;
static DevicePresentFn g_originalDevicePresent = nullptr;
static DevicePresentExFn g_originalDevicePresentEx = nullptr;
static DeviceEndSceneFn g_originalDeviceEndScene = nullptr;
static DevicePresentFn g_originalDeviceExPresent = nullptr;
static DeviceResetFn g_originalDeviceReset = nullptr;
static SwapChainPresentFn g_originalSwapChainPresent = nullptr;
static thread_local LONG g_presentDispatchDepth = 0;

static uint32_t g_underConstructionMask[MASK_DWORDS]{};
static uint32_t g_constructionActiveMask[MASK_DWORDS]{};
static bool g_underConstructionMaskResolved = false;

static LONG g_ratioCounter = 0;
static LONG g_schedulerCallCount = 0;
static LONG g_splitSchedulerCallCount = 0;
static LONG g_cadenceSchedulerCallCount = 0;
static LONG g_cadenceSchedulerSkipCount = 0;
static LONG g_schedulerCadenceCounter = 0;
static LONG g_phase1CadenceAccumulator = 0;
static LONG g_phase1ChildGateAccumulator = 0;
static LONG g_phase1ChildGateCallCount = 0;
static LONG g_phase1ChildGateRunCount = 0;
static LONG g_phase1ChildGateSkipCount = 0;
static LONG g_phase1LogicCallCount = 0;
static LONG g_phase1LogicRunCount = 0;
static LONG g_phase1LogicDowngradeCount = 0;
static LONG g_phase1CadenceIndex = 0;
static LONG g_phase1AllowCount = 0;
static LONG g_phase1SkipIntentCount = 0;
static LONG g_phase1OriginalCallCount = 0;
static volatile LONG g_phase1ClockGateDecision = 1;
static LONG g_cnc3SimCadenceCounter = 0;
static LONG g_cnc3SimCallCount = 0;
static LONG g_cnc3SimRunCount = 0;
static LONG g_cnc3SimSkipCount = 0;
static LONG g_cadenceGameplayArmed = 0;
static LONG g_cadenceGameplaySignalCount = 0;
static LONG g_drawablePassCount = 0;
static LONG g_drawableListLast = 0;
static LONG g_drawableListMax = 0;
static LONG g_terrainRenderCount = 0;
static LONG g_unitRenderCount = 0;
static LONG g_structureRenderCount = 0;
static LONG g_stateLogCount = 0;
static LONG g_statePatchCount = 0;
static LONG g_underConstructionStatePatchCount = 0;
static LONG g_moduleLogCount = 0;
static LONG g_modulePatchCount = 0;
static LONG g_liveConditionLogCount = 0;
static LONG g_runtimeFlagLogCount = 0;
static LONG g_runtimeFlagSetCount = 0;
static LONG g_runtimeFlagClearCount = 0;
static LONG g_runtimeConstructionLogCount = 0;
static LONG g_runtimeConstructionPatchCount = 0;
static LONG g_runtimeConstructionDirtyCount = 0;
static LONG g_runtimeConstructionRefreshCount = 0;
static LONG g_infiniteZoomPatchCount = 0;
static LONG g_ra3PresentFrequencyCount = 0;
static LONG g_ra3SchedulerFrameFrequencyCount = 0;
static LONG g_ra3PhaseUpdateFrequencyCount = 0;
static LONG g_ra3DrawablePassFrequencyCount = 0;
static LONG g_ra3ObjectDirtyFrequencyCount = 0;
static LONG g_ra3RuntimeFlagSetFrequencyCount = 0;
static LONG g_ra3RuntimeFlagClearFrequencyCount = 0;
static LONG g_ra3LiveConditionSetOneFrequencyCount = 0;
static LONG g_ra3LiveConditionSetMaskFrequencyCount = 0;

struct Ra3FrequencyBucket {
    uintptr_t key;
    LONG count;
};

struct Ra3DurationConversionProbeStats {
    LONG hits;
    LONG scalarMinOrder = -1;
    LONG scalarMaxOrder;
    LONG globalMinOrder = -1;
    LONG globalMaxOrder;
    LONG templateMinOrder = -1;
    LONG templateMaxOrder;
    LONG delayMin = (std::numeric_limits<LONG>::max)();
    LONG delayMax = (std::numeric_limits<LONG>::min)();
    LONG lastTemplateBits;
    LONG lastScalarBits;
    LONG lastGlobalBits;
    LONG lastDelay;
    LONG lastFrame;
    LONG lastPhase;
    LONG scalarOverflow;
    LONG globalOverflow;
    LONG templateOverflow;
    LONG delayOverflow;
    LONG callerOverflow;
    Ra3FrequencyBucket scalarBits[8];
    Ra3FrequencyBucket globalBits[8];
    Ra3FrequencyBucket templateBits[8];
    Ra3FrequencyBucket delays[16];
    Ra3FrequencyBucket callers[8];
};

enum Ra3InnerProbeId {
    RA3_INNER_PHASE1_FRAME = 0,
    RA3_INNER_TASK_COMPARE,
    RA3_INNER_TASK_SCHEDULE,
    RA3_INNER_LATE_PHASE1_CHILD,
    RA3_INNER_LOCAL_SCHED_RATIO,
    RA3_INNER_SCHED_EXTRA_UPDATE,
    RA3_INNER_COUNT
};

struct Ra3InnerProbeStats {
    const char* label;
    uintptr_t ghidraVA;
    LONG hits;
    LONG inPhase1;
    LONG allowIntent;
    LONG skipIntent;
    LONG outsidePhase1;
    LONG phaseHits[7];
    LONG group1Hits;
    LONG group4Hits;
    LONG otherPhaseHits;
    LONG changed;
    LONG lastOwner;
    LONG lastBefore;
    LONG lastAfter;
    LONG lastDelta;
    LONG lastPhase;
    LONG lastFrameGroup;
    Ra3FrequencyBucket phaseCallers[4];
    Ra3FrequencyBucket callers[8];
};

struct Ra3ClockFieldProbeStats {
    LONG offsetPlusOne;
    LONG hits;
    LONG inPhase1;
    LONG allowIntent;
    LONG skipIntent;
    LONG outsidePhase1;
    LONG changed;
    LONG lastOwner;
    LONG lastBefore;
    LONG lastAfter;
    LONG lastDelta;
    Ra3FrequencyBucket callers[8];
};

enum Ra3Scheduler50ProbeSite {
    RA3_SCHED50_PHASE_INCREMENT = 0,
    RA3_SCHED50_TASK_COMPARE,
    RA3_SCHED50_TASK_SCHEDULE,
    RA3_SCHED50_SITE_COUNT
};

struct Ra3Scheduler50RwStats {
    const char* label;
    uintptr_t ghidraVA;
    LONG reads;
    LONG writes;
    LONG inPhase1;
    LONG allowIntent;
    LONG skipIntent;
    LONG outsidePhase1;
    LONG lastOld;
    LONG lastNew;
    LONG lastValue;
};

struct Ra3Phase1ChildCallProbeStats {
    LONG hits;
    LONG inPhase1;
    LONG allowIntent;
    LONG skipIntent;
    LONG outsidePhase1;
    LONG phaseHits[7];
    LONG group1Hits;
    LONG group4Hits;
    LONG otherPhaseHits;
    LONG lastPhase;
    LONG lastFrameGroup;
    Ra3FrequencyBucket phaseCallers[4];
};

struct Ra3B67A0ProbeStats {
    LONG hits;
    LONG inPhase1;
    LONG allowIntent;
    LONG skipIntent;
    LONG outsidePhase1;
    LONG phaseHits[7];
    LONG group1Hits;
    LONG group4Hits;
    LONG otherPhaseHits;
    LONG lastThis;
    LONG lastArg;
    LONG lastScheduler50;
    LONG lastFlags80;
    LONG lastFlags88;
    LONG lastTimer468;
    LONG lastTimer46C;
    Ra3FrequencyBucket phaseCallers[4];
    Ra3FrequencyBucket objects[8];
};

struct Ra3B67A0SubcallStats {
    const char* label;
    uintptr_t callVA;
    uintptr_t targetVA;
    LONG hits;
    LONG inPhase1;
    LONG allowIntent;
    LONG skipIntent;
    LONG outsidePhase1;
    LONG phaseHits[7];
    LONG group1Hits;
    LONG group4Hits;
    LONG otherPhaseHits;
    LONG lastThis;
    LONG lastArg;
    Ra3FrequencyBucket objects[8];
};

struct Ra3PendingTimedActionStats {
    LONG hits;
    LONG nonEmptyObjects;
    LONG nodesDecremented;
    LONG expiredNodes;
    LONG handlerCallbacks;
    LONG call0079B840;
    LONG visualRefreshCalls;
    LONG modeBit0Set;
    LONG modeBit0Clear;
    LONG inPhase1;
    LONG allowIntent;
    LONG skipIntent;
    LONG outsidePhase1;
    LONG phaseHits[7];
    LONG group1Hits;
    LONG group4Hits;
    LONG otherPhaseHits;
    LONG lastOwner;
    LONG lastNode;
    LONG lastPayload;
    LONG lastHandler;
    LONG lastCallbackTarget;
    LONG lastAttachedSource;
    LONG lastFlags471;
    LONG lastPayloadType;
    Ra3FrequencyBucket owners[8];
    Ra3FrequencyBucket payloadTypes[8];
    Ra3FrequencyBucket handlerTargets[8];
};

struct Ra3ClockFieldSnapshot {
    uint32_t offset;
    uint32_t beforeValue;
    bool valid;
};

static Ra3FrequencyBucket g_ra3SchedulerFrameBuckets[16]{};
static Ra3FrequencyBucket g_ra3SchedulerCallerBuckets[16]{};
static Ra3FrequencyBucket g_ra3PhaseBuckets[8]{};
static Ra3FrequencyBucket g_ra3PhaseCallerBuckets[16]{};
static Ra3FrequencyBucket g_ra3ObjectDirtyCallerBuckets[16]{};
static Ra3FrequencyBucket g_ra3RuntimeFlagCallerBuckets[16]{};
static Ra3FrequencyBucket g_ra3LiveConditionCallerBuckets[16]{};
static Ra3ClockFieldProbeStats g_ra3ClockFieldProbes[16]{};
static Ra3Scheduler50RwStats g_ra3Scheduler50RwStats[RA3_SCHED50_SITE_COUNT] = {
    { "phaseInc00521F48", 0x00521F48 },
    { "taskCompare005223F1", 0x005223F1 },
    { "taskSchedule00522491", 0x00522491 }
};
static Ra3InnerProbeStats g_ra3InnerProbes[RA3_INNER_COUNT] = {
    { "phaseFrame00521F48", 0x00521F48 },
    { "taskCompare005223F1", 0x005223F1 },
    { "taskSchedule00522491", 0x00522491 },
    { "lateChild005220A6", 0x005220A6 },
    { "schedRatio0063F4F6", 0x0063F4F6 },
    { "schedExtra0063F540", 0x0063F540 }
};
static Ra3Phase1ChildCallProbeStats g_ra3Phase1ChildCallProbe{};

enum Ra3B67A0SubcallId {
    RA3_B67_SUB_F4_PTR_00553090 = 0,
    RA3_B67_SUB_LIST26C_00770480,
    RA3_B67_SUB_TIMER468_004FE5A0,
    RA3_B67_SUB_TIMER46C_004FE5A0,
    RA3_B67_SUB_LIST100_007B65A0,
    RA3_B67_SUB_TRANSFORM218_007091C0,
    RA3_B67_SUBCALL_COUNT
};

static Ra3B67A0ProbeStats g_ra3B67A0Probe{};
static Ra3B67A0SubcallStats g_ra3B67A0Subcalls[RA3_B67_SUBCALL_COUNT] = {
    { "f4ptr_00553090", 0x007B67E8, 0x00553090 },
    { "list26c_00770480", 0x007B6808, 0x00770480 },
    { "timer468_evt4d_004FE5A0", 0x007B6833, 0x004FE5A0 },
    { "timer46c_evt04_004FE5A0", 0x007B6875, 0x004FE5A0 },
    { "list100_007B65A0", 0x007B688C, 0x007B65A0 },
    { "transform218_007091C0", 0x007B68A2, 0x007091C0 }
};
static Ra3PendingTimedActionStats g_ra3PendingTimedAction{};
static Ra3DurationConversionProbeStats g_ra3DurationConversion{};

static thread_local bool g_inRa3Phase1Update = false;
static thread_local bool g_currentPhase1ShouldAdvanceGameLogic = true;
static thread_local int g_currentRa3PhaseArg = -1;
static thread_local uintptr_t g_currentRa3PhaseCaller = 0;
static thread_local int g_currentRa3FrameGroup = 0;
static thread_local uint32_t g_currentRa3B67A0This = 0;
static thread_local uint32_t g_currentRa3B67A0Arg = 0;
static thread_local bool g_ra3SchedulerPhaseTraceActive = false;
static thread_local LONG g_ra3SchedulerPhaseTraceCurrentSeq = 0;
static thread_local uintptr_t g_ra3SchedulerPhaseTraceSchedulerCaller = 0;
static thread_local int g_ra3SchedulerPhaseTraceFrameIn = 0;
static thread_local int g_ra3SchedulerPhaseTraceFrameOut = 0;
static thread_local int g_ra3SchedulerPhaseTraceCount = 0;
static thread_local char g_ra3SchedulerPhaseTraceText[512]{};

static int g_ratioBase = 3;
static int g_ratioExtraEvery = 0;
static int g_schedulerFrameArgScalePerMille = 600;
static int g_selectedFpsPreset = 0;
static int g_patch120EngineUpgrade = 0;
static int g_log120Diagnostics = 0;
static int g_diag120Mode = 0;
static int g_lastSchedulerFrame = 0;
static int g_lastVirtualSchedulerFrame = 0;
static int g_schedulerUpdateNumerator = 2;
static int g_schedulerUpdateDenominator = 5;
static int g_cadenceGameplayOnly = 1;
static int g_cadenceGameplaySignalThreshold = 300;
static int g_cadenceGameplaySignalTimeoutMs = 1500;
static int g_phase1UpdateNumerator = 32;
static int g_phase1UpdateDenominator = 100;
static int g_phase1SkipInsteadOfDowngrade = 1;
static int g_phase1ClockGateZeroTimestep = 1;
static int g_patch60GameLogicCadence = 0;
static int g_patch60Phase1ClockGate = 0;
static int g_patch60Phase1TimestepScale = 0;
static int g_phase1TimestepScalePerMille = 500;
static float g_phase1TimestepScaleValue = 0.5f;
static LONG g_phase1TimestepScalePatched = 0;
static int g_patch60VirtualTaskFrame = 0;
static int g_virtualTaskFrameScalePerMille = 500;
static uint32_t g_virtualTaskFrameScale = 500;
static uint32_t g_virtualTaskFrame = 0;
static uint32_t g_virtualTaskFrameRemainder = 0;
static LONG g_virtualTaskFramePatched = 0;
static int g_patch60Phase1LateTickGate = 0;
static int g_phase1LateTickGateNumerator = 1;
static int g_phase1LateTickGateDenominator = 2;
static int g_phase1IndexedCallGateIndex = -1;
static LONG g_phase1LateTickGatePatched = 0;
static volatile LONG g_phase1LateTickGateDecision = 1;
static int g_cnc3WaitNumeratorPerMille = 500;
static int g_cnc3SimCadenceEnabled = 1;
static int g_cnc3SimUpdateNumerator = 3;
static int g_cnc3SimUpdateDenominator = 8;
static int g_patch60VisualAnimationTimestep = 0;
static int g_visualAnimationTimestepPerMille = 500;
static LONG g_visualAnimationTimestepPatched = 0;
static int g_patch60RuntimeRenderElapsedScale = 0;
static int g_runtimeRenderElapsedScalePerMille = 500;
static float g_runtimeRenderElapsedScaleValue = 0.5f;
static LONG g_runtimeRenderElapsedScalePatched = 0;
static LONG g_runtimeRenderElapsedScaleHitCount = 0;
static int g_patchInfiniteZoom = 0;
static int g_infiniteZoomMaxHeight = 8000;
static int g_infiniteZoomCandidateMin = 200;
static int g_infiniteZoomCandidateMax = 3000;
static int g_infiniteZoomScanRadius = 768;
static int g_infiniteZoomMaxWritesPerScan = 32;
static int g_infiniteZoomRescanMs = 5000;
static int g_infiniteZoomPatchManagerFields = 1;
static int g_infiniteZoomManagerScanBytes = 0x2000;
static int g_infiniteZoomPointerScanBytes = 0x4000;
static int g_infiniteZoomMaxPointerRegions = 16;
static int g_infiniteZoomPointerFieldStart = 0x80;
static int g_infiniteZoomPointerFieldEnd = 0x400;
static int g_infiniteZoomPatchAllManagerFloats = 0;
static int g_infiniteZoomAllFloatMin = 120;
static int g_infiniteZoomAllFloatMax = 1200;
static int g_logInfiniteZoomCameraState = 1;
static int g_maxInfiniteZoomFloatLogs = 80;
static LONG g_infiniteZoomFloatLogCount = 0;
static DWORD g_lastInfiniteZoomScanTick = 0;
static int g_patch60ModelConditionAnimationScale = 0;
static int g_modelConditionAnimationScalePerMille = 500;
static int g_logModelConditionAnimationScale = 0;
static int g_maxModelConditionAnimationLogs = 120;
static LONG g_modelConditionAnimationScaleLogCount = 0;
static LONG g_modelConditionAnimationScalePatchCount = 0;
static int g_patch60GameplayConversionConstants = 0;
static int g_gameplayConversionTargetFps = 60;
static int g_patchGameplayDurationConversion = 1;
static int g_patchGameplayVelocityConversion = 1;
static int g_patchGameplayLogicFpsConstant = 1;
static LONG g_gameplayConversionPatchCount = 0;
static int g_patchManualFloatSpeedFix = 0;
static int g_manualFloatSpeedPatchCount = 8;
static int g_allowVisualUnsafeSpeedExperiments = 0;
static DWORD g_lastGameplaySignalTick = 0;
static LONG g_presentFrameGate = 0;
static int g_presentFrameGateFps = 120;
static LONG g_duplicatePresent60 = 0;
static LONG g_presentCallCount = 0;
static LONG g_presentationVsyncEnabled = 0;
static LONG g_presentSyncDiagnostics = 0;
static LONG g_presentSyncActive = 0;
static LONG g_presentSyncSupportedIntervals = 0;
static LONG g_presentSyncDisplayHz = 0;
static LONG g_presentSyncActualInterval = 0;
static LONG g_presentSyncLogTick = 0;
static LONG g_presentSyncCallCount = 0;
static LONG g_presentSyncDeviceRouteCount = 0;
static LONG g_presentSyncSwapChainRouteCount = 0;
static LONG g_presentSyncResetCount = 0;
static LONG g_presentSyncRasterSamples = 0;
static LONG g_presentSyncLastInVBlank = -1;
static LONG g_presentSyncLastScanLine = -1;
static LARGE_INTEGER g_presentSyncLastQpc{};
static LONGLONG g_presentSyncIntervalTotal = 0;
static LONGLONG g_presentSyncIntervalMin = std::numeric_limits<LONGLONG>::max();
static LONGLONG g_presentSyncIntervalMax = 0;
static int g_logRa3UpdateFrequency = 0;
static int g_logRa3UpdateFrequencyIntervalMs = 1000;
static int g_hookRa3SchedulerFrame = 0;
static int g_hookRa3PhaseUpdate = 0;
static int g_hookRa3DrawablePass = 0;
static int g_hookRa3ObjectDirty = 0;
static int g_hookRa3RuntimeDrawableFlags = 0;
static int g_hookRa3LiveConditionSetters = 0;
static int g_hookRa3InnerTiming = 0;
static int g_hookRa3InnerPhaseFrame = 0;
static int g_hookRa3InnerTaskCompare = 0;
static int g_hookRa3InnerTaskSchedule = 0;
static int g_hookRa3InnerLateChild = 0;
static int g_hookRa3InnerSchedulerRatio = 0;
static int g_hookRa3InnerSchedulerExtra = 0;
static int g_lateChildSampleWindowMs = 0;
static int g_lateChildSampleEveryN = 0;
static LONG g_lateChildSampleHitCount = 0;
static LONG g_lateChildSampleLogCount = 0;
static DWORD g_lateChildSampleStartTick = 0;
static uintptr_t g_lateChildCallSite = 0;
static uintptr_t g_lateChildOriginalTarget = 0;
static int g_hookRa3Phase1ChildCallProbe = 0;
static int g_ra3Phase1ChildCallProbeIndex = -1;
static int g_phase1ChildCallSampleWindowMs = 0;
static int g_phase1ChildCallSampleEveryN = 0;
static LONG g_phase1ChildCallSampleHitCount = 0;
static LONG g_phase1ChildCallSampleLogCount = 0;
static DWORD g_phase1ChildCallSampleStartTick = 0;
static LONG g_phase1ChildCallProbeInstalled = 0;
static uintptr_t g_phase1ChildCallProbeSite = 0;
static uintptr_t g_phase1ChildCallProbeTarget = 0;
static int g_hookRa3B67A0Probe = 0;
static int g_hookRa3B67A0Subcalls = 0;
static int g_ra3B67A0SubcallProbeIndex = -1;
static int g_b67A0SampleWindowMs = 0;
static int g_b67A0SampleEveryN = 0;
static LONG g_b67A0SampleHitCount = 0;
static LONG g_b67A0SampleLogCount = 0;
static DWORD g_b67A0SampleStartTick = 0;
static LONG g_b67A0EntryHookInstalled = 0;
static LONG g_b67A0SubcallHooksInstalled = 0;
static int g_hookRa3PendingTimedAction = 0;
static int g_hookRa3DurationConversionProbe = 0;
static LONG g_ra3DurationConversionProbeInstalled = 0;
static int g_hookRa3VirtualTaskProbe = 0;
static LONG g_virtualTaskProbeInstalled = 0;
static int g_hookRa3LaserFreshnessProbe = 0;
static LONG g_laserFreshnessInstalled = 0;
static int g_logRa3PendingTimedAction = 0;
static int g_pendingTimedActionSampleEveryN = 64;
static int g_pendingTimedActionSampleWindowMs = 180000;
static int g_pendingTimedActionLogPayloadWords = 1;
static int g_pendingTimedActionLogFloatFields = 1;
static LONG g_pendingTimedActionSampleHitCount = 0;
static LONG g_pendingTimedActionSampleLogCount = 0;
static DWORD g_pendingTimedActionSampleStartTick = 0;
static DWORD g_pendingTimedActionLastSampleTick = 0;
static LONG g_pendingTimedActionHooksInstalled = 0;
static thread_local uint32_t g_pendingTimedActionObservedNode = 0;
static thread_local float g_pendingTimedActionObservedOldCountdown = 0.0f;
static int g_hookRa3PhaseScopeClockProbe = 0;
static uint32_t g_ra3ClockProbeStartOffset = 0x40;
static uint32_t g_ra3ClockProbeEndOffset = 0x80;
static uint32_t g_ra3ClockProbeStride = 4;
static int g_logRa3SchedulerPhaseTrace = 0;
static int g_maxRa3SchedulerPhaseTraceLogs = 240;
static LONG g_ra3SchedulerPhaseTraceLogCount = 0;
static LONG g_ra3SchedulerPhaseTraceSequence = 0;
static int g_hookRa3Scheduler50RwProbe = 0;
static int g_logRa3Scheduler50RwProbe = 0;
static int g_maxScheduler50RwLogs = 300;
static LONG g_scheduler50RwLogCount = 0;
static LONG g_scheduler50RwSequence = 0;
static LONG g_scheduler50RwHookInstalled = 0;
static int g_patchRa3Scheduler50Rollback = 0;
static int g_logRa3Scheduler50Rollback = 0;
static int g_maxScheduler50RollbackLogs = 200;
static LONG g_scheduler50RollbackLogCount = 0;
static LONG g_scheduler50RollbackAttemptCount = 0;
static LONG g_scheduler50RollbackRestoreCount = 0;
static LONG g_scheduler50RollbackSkipCount = 0;
static LONG g_scheduler50RollbackSkipNotSkipIntentCount = 0;
static LONG g_scheduler50RollbackSkipBeforeZeroCount = 0;
static LONG g_scheduler50RollbackSkipDeltaNotOneCount = 0;
static LONG g_scheduler50RollbackSkipReadAfterFailCount = 0;
static LONG g_scheduler50RollbackSkipWriteFailCount = 0;
static DWORD g_lastRa3UpdateFrequencyLogTick = 0;
static LONG g_ra3RuntimeFlagChangeLogBudget = 12;
static LONG g_ra3BaseDrawableMidHookInstalled = 0;
static LONG g_ra3InnerTimingHookInstalled = 0;
static LARGE_INTEGER g_qpcFrequency{};
static int g_uprisingTimingObserverRequested = 0;
static int g_uprisingPresentRouteObserverRequested = 0;
static int g_uprisingEngineIdentityVerified = 0;
static int g_uprisingObserverInstallOk = 0;
static LONG g_uprisingIdentityChecked = 0;
static LONG g_uprisingObserverPreflightState = 0;
static LONG g_uprisingFastPresetRefusalLogged = 0;
static LONG g_uprisingPresentSuccessCount = 0;
static LONG g_uprisingPresentAttemptCount = 0;
static LONG g_uprisingPresentFailureCount = 0;
static LONG g_uprisingPresentDeviceAttemptCount = 0;
static LONG g_uprisingPresentSwapChainAttemptCount = 0;
static LONG g_uprisingPresentDeviceExBaseAttemptCount = 0;
static LONG g_uprisingPresentExAttemptCount = 0;
static LONG g_uprisingPresentLastFailureHr = 0;
static LONG g_uprisingPresentExQueryResult = 0;
static LONG g_uprisingPresentExHookInstalled = 0;
static LONG g_uprisingPresentExSharesBaseVtable = 0;
static LONG g_uprisingEndSceneCount = 0;
static LONG g_uprisingEndScenePresentSlotTarget = 0;
static LONG g_uprisingEndScenePresentSlotIsHook = -1;
static const LONG kUprisingSchedulerTraceSlots = 32;
struct UprisingSchedulerTraceRecord {
    volatile LONG callId;
    volatile LONG inputPhase;
    volatile LONG phaseCount;
    volatile LONG packedPhases;
    volatile LONG complete;
};
static UprisingSchedulerTraceRecord g_uprisingSchedulerTrace[kUprisingSchedulerTraceSlots]{};
static volatile LONG g_uprisingSchedulerTraceCallId = 0;
static volatile LONG g_uprisingLastReportedSchedulerTraceCallId = 0;
static thread_local LONG g_uprisingCurrentSchedulerTraceIndex = -1;
static LONG g_uprisingTaskCompareCount = 0;
static LONG g_uprisingTaskScheduleCount = 0;
static LONG g_uprisingFrameWriterCount = 0;
static LONG g_uprisingPhase1CallCount = 0;
// Read-only phase-argument histogram for Uprising load/pause/gameplay windows.
// This reports calls by argument only; it does not classify an argument as a
// whole simulation frame or infer a loading state.
static volatile LONG g_uprisingPhaseArgCounts[8]{};
static volatile LONG g_uprisingPhaseSequence[128]{};
static volatile LONG g_uprisingPhaseSequenceCount = 0;
static LONGLONG g_uprisingObserverLastQpc = 0;
static uint32_t g_uprisingObserverLastFrame = 0;
static int g_uprisingObserverLastFrameValid = 0;
static LONGLONG g_nextPresentQpc = 0;
static float g_waitScaleValue = 0.0f;
static float g_timestepScaleValue = 0.0f;
static const char* g_gameProfileName = "RA3 Uprising";

static GameAddressProfile g_addr = {
    "RA3 Uprising",
    ENGINE_RA3,
    VA_LOCAL_FRAME_LIMITER_CAP,
    0,
    VA_LOCAL_SCHEDULER_RATIO,
    VA_SCHEDULER_FRAME_FUNC,
    VA_SCHEDULER_PRIMARY_UPDATE_CALL,
    VA_SCHEDULER_EXTRA_UPDATE_CALL,
    VA_GAME_LOGIC_UPDATE_FUNC,
    VA_PHASE1_FRAME_INCREMENT,
    VA_DRAWABLE_PASS_FUNC,
    VA_TERRAIN_RENDER_FUNC,
    VA_UNIT_RENDER_FUNC,
    VA_STRUCTURE_RENDER_FUNC,
    VA_DRAWABLE_LIST_GLOBAL,
    VA_LOCAL_WAIT_SCALE_INSTR,
    VA_LOCAL_TIMESTEP_SCALE_INSTR,
    VA_MODEL_CONDITION_STATE_FACTORY,
    VA_SCRIPTED_MODEL_DRAW_MODULE_DATA_PARSER,
    VA_LIVE_CONDITION_SET_ONE,
    VA_LIVE_CONDITION_SET_MASK,
    VA_FRAME_CAP_GLOBAL,
    VA_FRAME_MIN_GLOBAL,
    VA_LAST_ACCEPT_TIME,
    VA_LAST_FRAME_TIME,
    VA_EXTRA_WAIT_TOTAL,
    VA_EXTRA_WAIT_LAST,
    VA_ORIGINAL_WAIT_SCALE,
    VA_ORIGINAL_TIMESTEP_SCALE,
    0x00CF5C18,
    0x00D00A08,
    VA_MODEL_CONDITION_STATE_PARSER,
    VA_MODEL_CONDITION_MASK_FROM_NAME,
    VA_RUNTIME_DRAWABLE_FLAG_SET,
    VA_RUNTIME_DRAWABLE_FLAG_CLEAR,
    VA_OBJECT_RENDER_DIRTY,
    VA_OBJECT_PRIMARY_DRAW_MODULE,
    UPRISING_LIVE_CONDITION_MASK,
    UPRISING_RUNTIME_FLAGS,
    UPRISING_DRAW_LINK,
    0,
    VA_CAMERA_MANAGER_GLOBAL,
    0x00BF8268, // LOGICFRAMES_PER_MSEC_REAL = 0.03
    0x00BFE484, // SECONDS_PER_LOGICFRAME_REAL = 1/30
    0x00BF832C, // LOGICFRAMES_PER_SECOND as float = 30.0
    0x00527A21, // task queue compare reads scheduler + 0x50
    0x00527AC1, // task queue reschedule reads scheduler + 0x50
    0x005276D6  // late phase-1 child tick call
};

static const GameAddressProfile kUprisingProfile = g_addr;
static const GameAddressProfile kBaseRa3Profile = {
    "RA3 1.13",
    ENGINE_RA3,
    0x00652C77,
    0,
    0x0063F4F6,
    0x0063F3D0,
    0x0063F4E8,
    0x0063F540,
    0x00521E90,
    0x00521F48,
    VA_DRAWABLE_PASS_FUNC,
    VA_TERRAIN_RENDER_FUNC,
    VA_UNIT_RENDER_FUNC,
    VA_STRUCTURE_RENDER_FUNC,
    VA_DRAWABLE_LIST_GLOBAL,
    0x00652CAE,
    0x0063F55C,
    VA_BASE_RA3_MODEL_CONDITION_STATE_FACTORY,
    VA_BASE_RA3_SCRIPTED_MODEL_DRAW_MODULE_DATA_PARSER,
    0x007247C0, // liveConditionSetOne
    0x00724850, // liveConditionSetMask
    0x00CB8514,
    0x00CB8510,
    0x00CEC434,
    0x00CEC430,
    0x00CEC428,
    0x00CEC42C,
    0x00CB8ABC,
    0x00C16F10,
    0x00CE21A4,
    0x00CECF3C,
    VA_BASE_RA3_MODEL_CONDITION_STATE_PARSER,
    0,          // modelConditionMaskFromName
    0x00731D70, // runtimeDrawableFlagSet
    0x00731E90, // runtimeDrawableFlagClear
    0x00724710, // objectRenderDirty, called by base runtime flag helpers
    0,          // objectPrimaryDrawModule
    BASE_RA3_LIVE_CONDITION_MASK,
    BASE_RA3_RUNTIME_FLAGS,
    BASE_RA3_DRAW_LINK,
    0x005F5717, // SUBSS XMM0,[ESI+50h] render elapsed in FUN_005F5580
    0x00CE4C74, // camera manager global; NamedCameras are loaded from manager + 0x80
    0x00BED668, // LOGICFRAMES_PER_MSEC_REAL = 0.03
    0x00BF35E0, // SECONDS_PER_LOGICFRAME_REAL = 1/30
    0x00BED72C, // LOGICFRAMES_PER_SECOND as float = 30.0
    0x005223F1, // task queue compare reads scheduler + 0x50
    0x00522491, // task queue reschedule reads scheduler + 0x50
    0x005220A6  // late phase-1 child tick call
};

static const GameAddressProfile kCnc3Profile = {
    "C&C3 1.10",
    ENGINE_CNC3,
    0x0055DDDD,
    0x0055DDF8,
    0,          // localSchedulerRatio
    0x0055D9C3, // schedulerFrameFunc
    0x0055D942, // schedulerPrimaryUpdateCall
    0x0055D997, // schedulerExtraUpdateCall
    0,          // gameLogicUpdateFunc
    0,          // phase1FrameIncrement
    0,          // drawablePassFunc
    0,          // terrainRenderFunc
    0,          // unitRenderFunc
    0,          // structureRenderFunc
    0,          // drawableListGlobal
    0x0055DD20, // localWaitScaleInstr: fdivr [wait numerator]
    0,          // localTimestepScaleInstr
    0,          // modelConditionStateFactory
    0,          // scriptedModelDrawModuleDataParser
    0,          // liveConditionSetOne
    0,          // liveConditionSetMask
    0x00B877C4,
    0x00B877C0,
    0,
    0x00BF3474,
    0,
    0,
    0x00BF3704,
    0,
    0x00BEE574,
    0x00BF92DC,
    0,
    0,
    0,
    0,          // taskFrameCompareRead
    0,          // taskFrameScheduleRead
    0           // phase1LateTickCall
};

static const GameAddressProfile kKanesWrathProfile = {
    "Kane's Wrath 1.03",
    ENGINE_CNC3,
    0x005C40DD,
    0x005C40F8,
    0,          // localSchedulerRatio
    0x005C3CC3, // schedulerFrameFunc
    0x005C3C41, // schedulerPrimaryUpdateCall
    0x005C3C96, // schedulerExtraUpdateCall
    0,          // gameLogicUpdateFunc
    0,          // phase1FrameIncrement
    0,          // drawablePassFunc
    0,          // terrainRenderFunc
    0,          // unitRenderFunc
    0,          // structureRenderFunc
    0,          // drawableListGlobal
    0x005C4020, // localWaitScaleInstr: fdivr [wait numerator]
    0,          // localTimestepScaleInstr
    0,          // modelConditionStateFactory
    0,          // scriptedModelDrawModuleDataParser
    0,          // liveConditionSetOne
    0,          // liveConditionSetMask
    0x00B7D4D0,
    0x00B7D4CC,
    0,
    0x00BFBEF8,
    0,
    0,
    0x00BFC18C,
    0,
    0x00BF7F98,
    0x00C01F0C,
    0,
    0,
    0,
    0,          // taskFrameCompareRead
    0,          // taskFrameScheduleRead
    0           // phase1LateTickCall
};

struct Phase1CallGateTarget {
    int index;
    uintptr_t uprisingCall;
    uintptr_t baseRa3Call;
};

static const Phase1CallGateTarget kPhase1CallGateTargets[] = {
    { 20, 0x005276D6, 0x005220A6 },
    { 21, 0x00527701, 0x005220D1 },
    { 22, 0x005277BD, 0x0052218D },
    { 23, 0x005277CC, 0x0052219C },
    { 24, 0x005277E3, 0x005221B3 },
    { 26, 0x0052780F, 0x005221DF },
    { 27, 0x0052783A, 0x0052220A },
    { 28, 0x00527859, 0x00522229 },
    { 32, 0x0052788F, 0x0052225F },
    { 33, 0x0052789A, 0x0052226A },
    { 34, 0x005278A5, 0x00522275 },
    { 36, 0x005278C9, 0x00522299 },
    { 38, 0x005278F5, 0x005222C5 },
    { 45, 0x00527B9D, 0x0052256D },
    { 48, 0x00527BF9, 0x005225C9 },
    { 56, 0x00527CAC, 0x0052267C },
    { 57, 0x00527CB8, 0x00522688 },
};

enum Diagnostic120Mode {
    MODE_120_RAW = 0,
    MODE_120_SCALED_ENTRY = 1,
    MODE_120_SPLIT_SCHEDULER = 2,
    MODE_120_SPLIT_PLUS_CULLING = 3,
    MODE_120_CADENCE_SCHEDULER = 4,
    MODE_120_PHASE1_CADENCE = 5,
    MODE_120_PHASE1_CLOCK_GATE = 6
};

static int g_hookStates = 0;
static int g_logStates = 0;
static int g_maxStateLogs = 100;
static int g_beamSafeMode = 1;
static int g_patchDefaultExcludeSeen = 0;
static int g_patchNonConstructionExcludeUnderConstruction = 0;
static int g_hookStateParser = 0;
static int g_hookModuleParser = 0;
static int g_patchModuleStatesExcludeUnderConstruction = 0;
static int g_patchBaseRa3ModuleStateArrayScan = 0;
static int g_logModuleStatePatches = 0;
static int g_maxModuleStateLogs = 120;
static int g_hookLiveConditionLogging = 0;
static int g_maxLiveConditionLogs = 240;
static int g_hookRuntimeDrawableFlags = 0;
static int g_logRuntimeDrawableFlags = 0;
static int g_maxRuntimeDrawableFlagLogs = 240;
static int g_patchRuntimeConstructionExperiments = 0;
static int g_runtimeConstructionDirty = 1;
static int g_runtimeConstructionRefreshPrimaryModule = 0;
static int g_logRuntimeConstructionExperiments = 0;
static int g_maxRuntimeConstructionLogs = 240;
static uint32_t g_runtimeConstructionFlagClearMask = 0x0001C000;
static uint32_t g_runtimeConstructionFlagOrMask = 0;
static int g_patchRuntimeConstructionLiveMaskClear = 0;
static int g_runtimeConstructionAllowLiveMaskClear = 0;
static uint32_t g_runtimeConstructionLiveClearMask[4]{};

// Global experiment: collect every nonzero required condition mask we see,
// then add that union to zero-required/default states' exclude masks.
// This is intentionally optional because it is an educated guess.
static uint32_t g_seenRequiredUnion[MASK_DWORDS]{};

static uintptr_t g_defaultStatePtrs[4096]{};
static LONG g_defaultStateCount = 0;

static void InitPaths() {
    if (g_iniPath[0] && g_logPath[0]) {
        return;
    }

    char userProfile[MAX_PATH]{};
    DWORD len = GetEnvironmentVariableA("USERPROFILE", userProfile, MAX_PATH);

    if (len > 0 && len < MAX_PATH) {
        sprintf_s(g_iniPath, "%s\\Desktop\\overdrive.ini", userProfile);
        sprintf_s(g_logPath, "%s\\Desktop\\overdrive.log", userProfile);

        char oldIniPath[MAX_PATH]{};
        sprintf_s(oldIniPath, "%s\\Desktop\\ra3_fps_test.ini", userProfile);
        if (GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesA(oldIniPath) != INVALID_FILE_ATTRIBUTES) {
            MoveFileExA(oldIniPath, g_iniPath, MOVEFILE_COPY_ALLOWED);
        }
    } else {
        GetTempPathA(MAX_PATH, g_iniPath);
        strcpy_s(g_logPath, g_iniPath);
        strcat_s(g_iniPath, "overdrive.ini");
        strcat_s(g_logPath, "overdrive.log");

        char oldIniPath[MAX_PATH]{};
        GetTempPathA(MAX_PATH, oldIniPath);
        strcat_s(oldIniPath, "ra3_fps_test.ini");
        if (GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES &&
            GetFileAttributesA(oldIniPath) != INVALID_FILE_ATTRIBUTES) {
            MoveFileExA(oldIniPath, g_iniPath, MOVEFILE_COPY_ALLOWED);
        }
    }
}

static void Log(const char* fmt, ...) {
    InitPaths();

    if (g_logLockReady) {
        EnterCriticalSection(&g_logLock);
    }

    FILE* f = nullptr;
    fopen_s(&f, g_logPath, "a+");
    if (!f) {
        if (g_logLockReady) {
            LeaveCriticalSection(&g_logLock);
        }
        return;
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);
    fprintf(f, "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);

    fprintf(f, "\n");
    fclose(f);

    if (g_logLockReady) {
        LeaveCriticalSection(&g_logLock);
    }
}

static void WriteDefaultIniIfMissing() {
    InitPaths();

    if (GetFileAttributesA(g_iniPath) != INVALID_FILE_ATTRIBUTES) {
        return;
    }

    FILE* f = nullptr;
    fopen_s(&f, g_iniPath, "w");
    if (!f) {
        return;
    }

    fprintf(
        f,
        "; Do not modify unless you know what you're doing.\n"
        "\n"
        "[patch]\n"
        "; SAGE Overdrive timing + building-state proxy.\n"
        "; show_fps_popup=1 asks for 30/60/120/144 FPS on every launch.\n"
        "show_fps_popup=1\n"
        "use_tkinter_popup=1\n"
        "fps_preset=60\n"
        "sage_overlay=0\n"
        "\n"
        "; 120 is intentionally experimental. Modes: raw, scaled_entry, split_scheduler, split_plus_culling, cadence_scheduler, phase1_cadence, phase1_clock_gate.\n"
        "patch_120_engine_upgrade=1\n"
        "diagnostic_120_mode=raw\n"
        "log_120_diagnostics=0\n"
        "use_present_frame_gate=1\n"
        "present_frame_gate_fps=120\n"
        "; Optional D3D9 v-sync: synchronizes Present to display refresh without changing simulation/client clocks.\n"
        "ra3_presentation_vsync=0\n"
        "ra3_present_sync_log=0\n"
        "; Safe 60 path: duplicate completed 30 Hz frames through Present instead of changing engine update cadence.\n"
        "duplicate_present_60=0\n"
        "; RA3 low-noise runtime frequency logger. Logging only; does not gate or mutate update paths.\n"
        "log_ra3_update_frequency=0\n"
        "log_ra3_update_frequency_interval_ms=1000\n"
        "hook_ra3_scheduler_frame=0\n"
        "hook_ra3_phase_update=0\n"
        "hook_ra3_drawable_pass=0\n"
        "hook_ra3_object_dirty=0\n"
        "hook_ra3_runtime_drawable_flags=0\n"
        "hook_ra3_live_condition_setters=0\n"
        "hook_ra3_inner_timing=0\n"
        "hook_ra3_inner_phase_frame=0\n"
        "hook_ra3_inner_task_compare=0\n"
        "hook_ra3_inner_task_schedule=0\n"
        "hook_ra3_inner_late_child=0\n"
        "hook_ra3_inner_scheduler_ratio=0\n"
        "hook_ra3_inner_scheduler_extra=0\n"
        "late_child_sample_window_ms=0\n"
        "late_child_sample_every_n=0\n"
        "hook_ra3_phase1_child_call_probe=0\n"
        "ra3_phase1_child_call_probe_index=21\n"
        "phase1_child_call_sample_window_ms=0\n"
        "phase1_child_call_sample_every_n=0\n"
        "hook_ra3_b67a0_probe=0\n"
        "hook_ra3_b67a0_subcalls=0\n"
        "ra3_b67a0_subcall_probe_index=-1\n"
        "b67a0_sample_window_ms=0\n"
        "b67a0_sample_every_n=0\n"
        "hook_ra3_pending_timed_action=0\n"
        "hook_ra3_duration_conversion_probe=0\n"
        "hook_ra3_virtual_task_probe=0\n"
        "hook_ra3_laser_freshness_probe=0\n"
        "ra3_experimental_dual_clock_15hz=0\n"
        "; Uprising 1.1 only: read-only cadence observer, requires the exact verified .game SHA-256.\n"
        "uprising_timing_observer=0\n"
        "; Reserved fail-closed option. No validated Uprising dual-clock hook is shipped yet.\n"
        "uprising_experimental_dual_clock_30hz=0\n"
        "ra3_experimental_dual_clock_observe_only=0\n"
        "ra3_experimental_dual_clock_log=1\n"
        "ra3_experimental_presentation_clock_fix=0\n"
        "ra3_experimental_beam_clock_fix=0\n"
        "ra3_experimental_empire_unpack_clock_fix=0\n"
        "ra3_experimental_presentation_hz=60.0\n"
        "ra3_experimental_presentation_dynamic_rate=1\n"
        "ra3_experimental_camera_pan_rate_fix=0\n"
        "ra3_experimental_camera_pan_probe=0\n"
        "; Experimental RA3 1.13 RMB-only pan compensation; set max_scale=512 for 8x zoom traversal.\n"
        "ra3_experimental_zoom_pan_compensation=0\n"
        "ra3_experimental_zoom_pan_max_scale=512.0\n"
        "ra3_experimental_zoom_pan_speed_scale=1.0\n"
        "ra3_experimental_pan_cursor_fix=0\n"
        "ra3_experimental_empire_unpack_bar_fix=0\n"
        "ra3_experimental_unit_interpolation_fix=0\n"
        "ra3_experimental_unit_jitter_probe=0\n"
        "log_ra3_pending_timed_action=0\n"
        "pending_timed_action_sample_every_n=8\n"
        "pending_timed_action_sample_window_ms=180000\n"
        "pending_timed_action_log_payload_words=0\n"
        "pending_timed_action_log_float_fields=0\n"
        "hook_ra3_phase_scope_clock_probe=0\n"
        "ra3_clock_probe_start_offset=0x40\n"
        "ra3_clock_probe_end_offset=0x80\n"
        "ra3_clock_probe_stride=4\n"
        "log_ra3_scheduler_phase_trace=0\n"
        "max_ra3_scheduler_phase_trace_logs=240\n"
        "hook_ra3_scheduler_50_rw_probe=0\n"
        "log_ra3_scheduler_50_rw_probe=0\n"
        "max_scheduler_50_rw_logs=300\n"
        "patch_ra3_scheduler_50_rollback=0\n"
        "log_ra3_scheduler_50_rollback=0\n"
        "max_scheduler_50_rollback_logs=200\n"
        "; Keep weapon beam/effect conditions intact. When enabled, this disables the\n"
        "; experimental model-condition/construction mutation hooks that can suppress beams.\n"
        "beam_safe_mode=1\n"
        "; Beam diagnostic: keep the frame cap/wait patch, but do not scale scheduler frame args.\n"
        "beam_safe_disable_scheduler_frame_arg_scale=1\n"
        "; 60 FPS speed fix: keep scheduler frame identity real, but run gameplay phase 1 at a cadence.\n"
        "patch_60_game_logic_cadence=0\n"
        "; The 60 FPS cadence path is visually unsafe with beam_safe_disable_scheduler_frame_arg_scale=1.\n"
        "allow_visual_unsafe_60_cadence=0\n"
        "; Safer speed experiment: run phase-1 every frame, but gate its internal frame-clock increment.\n"
        "patch_60_phase1_clock_gate=0\n"
        "scheduler_update_numerator=2\n"
        "scheduler_update_denominator=5\n"
        "phase1_update_numerator=32\n"
        "phase1_update_denominator=100\n"
        "phase1_skip_instead_of_downgrade=1\n"
        "phase1_clock_gate_zero_timestep=1\n"
        "; RA3 60 FPS only: scale the timestep passed into phase-1 while preserving every update call.\n"
        "patch_60_phase1_timestep_scale=0\n"
        "phase1_timestep_scale_per_mille=500\n"
        "cadence_gameplay_only=1\n"
        "cadence_gameplay_signal_threshold=300\n"
        "cadence_gameplay_signal_timeout_ms=1500\n"
        "\n"
        "patch_local_frame_limiter_cap=1\n"
        "frame_limiter_cap_value=58\n"
        "; C&C3/KW only: local min is patched with the cap to preserve the original cap/min ratio.\n"
        "patch_local_frame_limiter_min=0\n"
        "frame_limiter_min_value=30\n"
        "; C&C3/KW only: scale the wait numerator used by the older frame wait loop. 500 moved the 40 FPS test toward 60 FPS while preserving speed.\n"
        "patch_cnc3_wait_numerator_scale=1\n"
        "cnc3_wait_numerator_per_mille=500\n"
        "; C&C3/KW only: skip simulation updates after the wait loop is sped up. 3/8 is the current correction for the observed ~1.75x game speed.\n"
        "patch_cnc3_sim_cadence=1\n"
        "cnc3_sim_update_numerator=3\n"
        "cnc3_sim_update_denominator=8\n"
        "patch_local_wait_scale=1\n"
        "wait_scale_per_mille=1333\n"
        "patch_scheduler_frame_arg_scale=1\n"
        "scheduler_frame_arg_scale_per_mille=600\n"
        "patch_local_timestep_scale=0\n"
        "timestep_scale_per_mille=500\n"
        "; RA3 60 FPS only: safe visual animation experiment. This uses the render/interpolation\n"
        "; timestep site that earlier testing showed does not drive gameplay speed.\n"
        "patch_60_visual_animation_timestep=0\n"
        "visual_animation_timestep_per_mille=500\n"
        "; RA3 60 FPS only: runtime drawable render elapsed scalar.\n"
        "; Base RA3 target: 005F5717, where elapsed render time is calculated for model animation math.\n"
        "patch_60_runtime_render_elapsed_scale=0\n"
        "runtime_render_elapsed_scale_per_mille=500\n"
        "; RA3 60 FPS only: parser-time model animation scalar experiment.\n"
        "; Uprising scales ModelConditionState +0xE8. Base RA3 scales positive floats in the\n"
        "; expanded ModelConditionState timing block (+0x11C/+0x120/+0x124).\n"
        "patch_60_model_condition_animation_scale=0\n"
        "model_condition_animation_scale_per_mille=500\n"
        "log_model_condition_animation_scale=0\n"
        "max_model_condition_animation_logs=120\n"
        "; RA3 60 FPS only: gameplay data conversion retune. This leaves scheduler/render\n"
        "; frame identity alone and changes loaded frame-based durations/speeds to target 60 Hz.\n"
        "patch_60_gameplay_conversion_constants=0\n"
        "gameplay_conversion_target_fps=60\n"
        "patch_gameplay_duration_conversion=1\n"
        "patch_gameplay_velocity_conversion=1\n"
        "patch_gameplay_logic_fps_constant=1\n"
        "\n"
        "; RA3 60 FPS speed experiments. Default none preserves the current visual-safe state.\n"
        "; Modes: none, safe_duplicate_present_60, phase1_indexed_call_gate, phase1_late_tick_gate_50, virtual_task_frame_500, phase1_timestep_500, scheduler_ratio_4, scheduler_ratio_3,\n"
        "; scheduler_ratio_3_timestep_2000, wait_1500, wait_2000, conversion_60,\n"
        "; visual_timestep_500, render_elapsed_500, scheduler_arg_600,\n"
        "; phase1_gate_keep_visual, phase1_gate_zero_visual.\n"
        "; Scheduler-ratio, scheduler_arg, and phase-call/gate modes are known visual-unsafe and require allow_visual_unsafe_speed_experiments=1.\n"
        "speed_fix_experiment=none\n"
        "phase1_late_tick_gate_numerator=1\n"
        "phase1_late_tick_gate_denominator=2\n"
        "phase1_call_gate_index=34\n"
        "virtual_task_frame_scale_per_mille=500\n"
        "allow_visual_unsafe_speed_experiments=0\n"
        "; Manual float patch slots use Ghidra virtual addresses. Leave disabled unless testing\n"
        "; a confirmed candidate constant from the decompile.\n"
        "patch_manual_float_speed_fix=0\n"
        "manual_float_speed_patch_count=8\n"
        "manual_float_patch0_addr=0\n"
        "manual_float_patch0_expected=0\n"
        "manual_float_patch0_expected_any=0\n"
        "manual_float_patch0_value=0\n"
        "manual_float_patch1_addr=0\n"
        "manual_float_patch1_expected=0\n"
        "manual_float_patch1_expected_any=0\n"
        "manual_float_patch1_value=0\n"
        "manual_float_patch2_addr=0\n"
        "manual_float_patch2_expected=0\n"
        "manual_float_patch2_expected_any=0\n"
        "manual_float_patch2_value=0\n"
        "manual_float_patch3_addr=0\n"
        "manual_float_patch3_expected=0\n"
        "manual_float_patch3_expected_any=0\n"
        "manual_float_patch3_value=0\n"
        "manual_float_patch4_addr=0\n"
        "manual_float_patch4_expected=0\n"
        "manual_float_patch4_expected_any=0\n"
        "manual_float_patch4_value=0\n"
        "manual_float_patch5_addr=0\n"
        "manual_float_patch5_expected=0\n"
        "manual_float_patch5_expected_any=0\n"
        "manual_float_patch5_value=0\n"
        "manual_float_patch6_addr=0\n"
        "manual_float_patch6_expected=0\n"
        "manual_float_patch6_expected_any=0\n"
        "manual_float_patch6_value=0\n"
        "manual_float_patch7_addr=0\n"
        "manual_float_patch7_expected=0\n"
        "manual_float_patch7_expected_any=0\n"
        "manual_float_patch7_value=0\n"
        "\n"
        "; RA3-only experimental zoom-out patch. This raises cameraMaxHeight values after camera assets load.\n"
        "patch_infinite_zoom=0\n"
        "infinite_zoom_max_height=8000\n"
        "infinite_zoom_candidate_min=200\n"
        "infinite_zoom_candidate_max=3000\n"
        "infinite_zoom_scan_radius=768\n"
        "infinite_zoom_max_writes_per_scan=32\n"
        "infinite_zoom_rescan_ms=5000\n"
        "infinite_zoom_patch_manager_fields=1\n"
        "infinite_zoom_manager_scan_bytes=8192\n"
        "infinite_zoom_pointer_scan_bytes=16384\n"
        "infinite_zoom_max_pointer_regions=16\n"
        "infinite_zoom_pointer_field_start=128\n"
        "infinite_zoom_pointer_field_end=1024\n"
        "; Stronger diagnostic path: scan camera-manager-owned float fields and raise plausible zoom clamps.\n"
        "infinite_zoom_patch_all_manager_floats=0\n"
        "infinite_zoom_all_float_min=120\n"
        "infinite_zoom_all_float_max=1200\n"
        "log_infinite_zoom_camera_state=1\n"
        "max_infinite_zoom_float_logs=80\n"
        "; RA3 1.13 camera range extensions. Each is independent and off by default.\n"
        "ra3_extended_zoom=0\n"
        "ra3_zoom_max_multiplier=8.0\n"
        "; Keep the camera's sampled ground footprint inside its valid map region above vanilla max height. Experimental, opt-in.\n"
        "ra3_zoom_visible_footprint_guard=0\n"
        "ra3_terrain_edge_skirt_test=0\n"
        "ra3_terrain_edge_skirt_cells=12\n"
        "ra3_experimental_disable_drawable_culling=0\n"
        "ra3_extended_min_zoom=0\n"
        "ra3_zoom_min_height=175.0\n"
        "\n"
        "; Use dither for average ratio. base=3 extra_every=4 means 3,3,3,4 average 3.25.\n"
        "; RA3 scheduler-ratio modes are visually unsafe unless allow_visual_unsafe_speed_experiments=1.\n"
        "; Set scheduler_ratio_dither=0 and scheduler_ratio_value=3 only for diagnostics.\n"
        "patch_local_scheduler_ratio=0\n"
        "scheduler_ratio_dither=0\n"
        "scheduler_ratio_value=3\n"
        "scheduler_ratio_base=3\n"
        "scheduler_ratio_extra_every=4\n"
        "\n"
        "; Never turn global cap on unless you want the torch particle sun bug back.\n"
        "force_frame_cap_global=0\n"
        "frame_cap_value=60\n"
        "\n"
        "; Experimental building duplicate-model guess.\n"
        "; 0 = log only. 1 = mutate default ModelConditionStates so they exclude condition masks seen so far.\n"
        "hook_model_condition_state_factory=0\n"
        "hook_model_condition_state_parser=0\n"
        "log_model_condition_states=0\n"
        "max_model_condition_logs=100\n"
        "patch_default_state_exclude_seen_conditions=0\n"
        "\n"
        "; Building construction visual fix.\n"
        "; Exclude every non-UNDER_CONSTRUCTION ModelConditionState while UNDER_CONSTRUCTION is active.\n"
        "patch_non_construction_states_exclude_under_construction=0\n"
        "\n"
        "; Safer building construction visual fix.\n"
        "; Only mutates sibling states inside a draw module that actually has an UNDER_CONSTRUCTION state.\n"
        "hook_scripted_model_draw_module_data_parser=0\n"
        "patch_module_states_exclude_under_construction=0\n"
        "; Base RA3 wrappers contain mixed child object types. Leave this off unless diagnosing the walker.\n"
        "patch_base_ra3_module_state_array_scan=0\n"
        "log_module_state_patches=0\n"
        "max_module_state_logs=120\n"
        "\n"
        "; Runtime construction-condition diagnostics.\n"
        "hook_live_condition_logging=0\n"
        "max_live_condition_logs=240\n"
        "\n"
        "; Runtime drawable flag diagnostics for 120 flicker / construction visibility.\n"
        "hook_runtime_drawable_flags=0\n"
        "log_runtime_drawable_flags=0\n"
        "max_runtime_drawable_flag_logs=240\n"
        "\n"
        "; RA3-only construction runtime experiments.\n"
        "; These patch live draw-condition bits while UNDER_CONSTRUCTION is active, then dirty the object render state.\n"
        "patch_runtime_construction_experiments=0\n"
        "runtime_construction_dirty=1\n"
        "runtime_construction_flag_clear_mask=114688\n"
        "runtime_construction_flag_or_mask=0\n"
        "; Runtime construction live-mask cleanup. Clears only while construction is active.\n"
        "; Unsafe: can suppress weapon/beam visual conditions. Leave allow_live_mask_clear=0 unless diagnosing.\n"
        "patch_runtime_construction_live_mask_clear=0\n"
        "runtime_construction_allow_live_mask_clear=0\n"
        "runtime_construction_live_clear_mask0=0\n"
        "runtime_construction_live_clear_mask1=0\n"
        "runtime_construction_live_clear_mask2=0\n"
        "runtime_construction_live_clear_mask3=0\n"
        "runtime_construction_refresh_primary_module=0\n"
        "log_runtime_construction_experiments=0\n"
        "max_runtime_construction_logs=240\n"
        "\n"
        "watchdog=1\n"
        "log_values=1\n"
    );

    fclose(f);
}

static int IniInt(const char* key, int fallback) {
    InitPaths();
    return GetPrivateProfileIntA("patch", key, fallback, g_iniPath);
}

static void IniString(const char* key, const char* fallback, char* out, DWORD outSize) {
    InitPaths();
    GetPrivateProfileStringA("patch", key, fallback, out, outSize, g_iniPath);
}

static uint32_t IniU32(const char* key, uint32_t fallback) {
    char fallbackText[32]{};
    char valueText[64]{};
    sprintf_s(fallbackText, "%u", fallback);
    IniString(key, fallbackText, valueText, sizeof(valueText));
    return static_cast<uint32_t>(strtoul(valueText, nullptr, 0));
}

static float IniFloat(const char* key, float fallback) {
    char fallbackText[32]{};
    char valueText[64]{};
    sprintf_s(fallbackText, "%g", fallback);
    IniString(key, fallbackText, valueText, sizeof(valueText));
    char* end = nullptr;
    float value = strtof(valueText, &end);
    if (end == valueText || !std::isfinite(value)) {
        return fallback;
    }
    return value;
}

static uintptr_t AddressToGhidraVA(uintptr_t address) {
    if (g_gameBase) {
        uintptr_t base = reinterpret_cast<uintptr_t>(g_gameBase);
        if (address >= base && address < base + 0x02000000) {
            return GHIDRA_BASE + (address - base);
        }
    }

    return address;
}

#ifdef _MSC_VER
#define RA3_HOOK_RETURN_ADDRESS_VA() AddressToGhidraVA(reinterpret_cast<uintptr_t>(_ReturnAddress()))
#else
#define RA3_HOOK_RETURN_ADDRESS_VA() static_cast<uintptr_t>(0)
#endif

static void RecordRa3FrequencyBucket(Ra3FrequencyBucket* buckets, size_t count, uintptr_t key) {
    if (!buckets || !count) {
        return;
    }

    uintptr_t storedKey = key + 1;
    for (size_t i = 0; i < count; ++i) {
        if (buckets[i].key == storedKey) {
            InterlockedIncrement(&buckets[i].count);
            return;
        }
    }

    for (size_t i = 0; i < count; ++i) {
        if (buckets[i].key == 0) {
            buckets[i].key = storedKey;
            InterlockedIncrement(&buckets[i].count);
            return;
        }
    }

    InterlockedIncrement(&buckets[count - 1].count);
}

static uint32_t OrderedFloatBits(uint32_t bits) {
    return bits ^ ((bits & 0x80000000u) ? 0xFFFFFFFFu : 0x80000000u);
}

static uint8_t* VA(uintptr_t ghidraVA);

static float FloatFromOrderedBits(uint32_t ordered) {
    uint32_t bits = ordered ^ ((ordered & 0x80000000u) ? 0x80000000u : 0xFFFFFFFFu);
    float value = 0.0f;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static void RecordUnsignedMinMax(volatile LONG* minimum, volatile LONG* maximum, uint32_t value) {
    LONG old = *minimum;
    while (value < static_cast<uint32_t>(old)) {
        LONG seen = InterlockedCompareExchange(minimum, static_cast<LONG>(value), old);
        if (seen == old) break;
        old = seen;
    }
    old = *maximum;
    while (value > static_cast<uint32_t>(old)) {
        LONG seen = InterlockedCompareExchange(maximum, static_cast<LONG>(value), old);
        if (seen == old) break;
        old = seen;
    }
}

static void RecordSignedMinMax(volatile LONG* minimum, volatile LONG* maximum, LONG value) {
    LONG old = *minimum;
    while (value < old) {
        LONG seen = InterlockedCompareExchange(minimum, value, old);
        if (seen == old) break;
        old = seen;
    }
    old = *maximum;
    while (value > old) {
        LONG seen = InterlockedCompareExchange(maximum, value, old);
        if (seen == old) break;
        old = seen;
    }
}

static void RecordConversionBucket(Ra3FrequencyBucket* buckets, size_t count,
                                   uintptr_t key, volatile LONG* overflow) {
    const uintptr_t storedKey = key + 1;
    for (size_t i = 0; i < count; ++i) {
        if (buckets[i].key == storedKey) {
            InterlockedIncrement(&buckets[i].count);
            return;
        }
        if (!buckets[i].key) {
            buckets[i].key = storedKey;
            InterlockedIncrement(&buckets[i].count);
            return;
        }
    }
    InterlockedIncrement(overflow);
}

// Called after the original x87 FISTP and FLDCW, immediately before its PUSH EAX.
// pushad saved slots: EDI, ESI, EBP, pre-pushad ESP, EBX, EDX, ECX, EAX.
extern "C" __declspec(noinline) void __cdecl LogRa3DurationConversionProbe(const uint32_t* regs) {
    if (!regs || !g_hookRa3DurationConversionProbe || !g_gameBase) return;
    uint32_t gameLogic = *reinterpret_cast<const uint32_t*>(VA(0x00CE21A4));
    uint32_t templateData = regs[5];
    if (!gameLogic || !templateData) return;

    const uint32_t scalarBits = *reinterpret_cast<const uint32_t*>(gameLogic + 0x1BC);
    const uint32_t globalBits = *reinterpret_cast<const uint32_t*>(VA(0x00CE5118));
    const uint32_t templateBits = *reinterpret_cast<const uint32_t*>(templateData + 0x16C);
    const LONG delay = static_cast<LONG>(regs[7]);
    const uint32_t frame = *reinterpret_cast<const uint32_t*>(gameLogic + 0x50);
    const uint32_t returnAddress = *reinterpret_cast<const uint32_t*>(regs[3] + 0x5C);
    auto& s = g_ra3DurationConversion;

    RecordUnsignedMinMax(&s.scalarMinOrder, &s.scalarMaxOrder, OrderedFloatBits(scalarBits));
    RecordUnsignedMinMax(&s.globalMinOrder, &s.globalMaxOrder, OrderedFloatBits(globalBits));
    RecordUnsignedMinMax(&s.templateMinOrder, &s.templateMaxOrder, OrderedFloatBits(templateBits));
    RecordSignedMinMax(&s.delayMin, &s.delayMax, delay);
    RecordConversionBucket(s.scalarBits, 8, scalarBits, &s.scalarOverflow);
    RecordConversionBucket(s.globalBits, 8, globalBits, &s.globalOverflow);
    RecordConversionBucket(s.templateBits, 8, templateBits, &s.templateOverflow);
    RecordConversionBucket(s.delays, 16, static_cast<uint32_t>(delay), &s.delayOverflow);
    RecordConversionBucket(s.callers, 8, AddressToGhidraVA(returnAddress), &s.callerOverflow);
    InterlockedExchange(&s.lastTemplateBits, static_cast<LONG>(templateBits));
    InterlockedExchange(&s.lastScalarBits, static_cast<LONG>(scalarBits));
    InterlockedExchange(&s.lastGlobalBits, static_cast<LONG>(globalBits));
    InterlockedExchange(&s.lastDelay, delay);
    InterlockedExchange(&s.lastFrame, static_cast<LONG>(frame));
    InterlockedExchange(&s.lastPhase, g_currentRa3PhaseArg);
    InterlockedIncrement(&s.hits);
}

static void AppendText(char* out, size_t outSize, const char* fmt, ...) {
    if (!out || !outSize) {
        return;
    }

    size_t used = strlen(out);
    if (used >= outSize - 1) {
        return;
    }

    va_list args;
    va_start(args, fmt);
    vsnprintf_s(out + used, outSize - used, _TRUNCATE, fmt, args);
    va_end(args);
}

static void BeginRa3SchedulerPhaseTrace(
    LONG seq,
    uintptr_t schedulerCaller,
    int frameIn,
    int frameOut
) {
    g_ra3SchedulerPhaseTraceActive = true;
    g_ra3SchedulerPhaseTraceCurrentSeq = seq;
    g_ra3SchedulerPhaseTraceSchedulerCaller = schedulerCaller;
    g_ra3SchedulerPhaseTraceFrameIn = frameIn;
    g_ra3SchedulerPhaseTraceFrameOut = frameOut;
    g_ra3SchedulerPhaseTraceCount = 0;
    g_ra3SchedulerPhaseTraceText[0] = '\0';
}

static void RecordRa3SchedulerPhaseTracePhase(int phase, uintptr_t phaseCaller) {
    if (!g_ra3SchedulerPhaseTraceActive) {
        return;
    }

    if (g_ra3SchedulerPhaseTraceCount > 0) {
        AppendText(
            g_ra3SchedulerPhaseTraceText,
            sizeof(g_ra3SchedulerPhaseTraceText),
            ","
        );
    }

    AppendText(
        g_ra3SchedulerPhaseTraceText,
        sizeof(g_ra3SchedulerPhaseTraceText),
        "%08X:%d",
        static_cast<unsigned>(phaseCaller),
        phase
    );
    ++g_ra3SchedulerPhaseTraceCount;
}

static void EndRa3SchedulerPhaseTrace() {
    if (!g_ra3SchedulerPhaseTraceActive) {
        return;
    }

    Log(
        "ra3phase-dispatch seq=%ld schedulerCaller=%08X frameIn=%d frameOut=%d scaled=%d phaseCount=%d phases=%s",
        g_ra3SchedulerPhaseTraceCurrentSeq,
        static_cast<unsigned>(g_ra3SchedulerPhaseTraceSchedulerCaller),
        g_ra3SchedulerPhaseTraceFrameIn,
        g_ra3SchedulerPhaseTraceFrameOut,
        g_ra3SchedulerPhaseTraceFrameIn != g_ra3SchedulerPhaseTraceFrameOut ? 1 : 0,
        g_ra3SchedulerPhaseTraceCount,
        g_ra3SchedulerPhaseTraceText[0] ? g_ra3SchedulerPhaseTraceText : "none"
    );

    g_ra3SchedulerPhaseTraceActive = false;
}

static int Ra3FrameGroupForPhase(int phase) {
    if (phase >= 1 && phase <= 3) {
        return 1;
    }
    if (phase >= 4 && phase <= 6) {
        return 4;
    }
    return 0;
}

static void AppendAndResetTopBuckets(
    char* out,
    size_t outSize,
    const char* label,
    Ra3FrequencyBucket* buckets,
    size_t count,
    bool hexKey
) {
    if (!out || !label || !buckets || !count) {
        return;
    }

    Ra3FrequencyBucket snapshot[16]{};
    size_t copyCount = count < 16 ? count : 16;
    for (size_t i = 0; i < copyCount; ++i) {
        snapshot[i].key = buckets[i].key;
        snapshot[i].count = InterlockedExchange(&buckets[i].count, 0);
        buckets[i].key = 0;
    }

    AppendText(out, outSize, " %s=", label);
    bool any = false;
    for (size_t rank = 0; rank < 5; ++rank) {
        size_t best = copyCount;
        LONG bestCount = 0;
        for (size_t i = 0; i < copyCount; ++i) {
            if (snapshot[i].count > bestCount) {
                best = i;
                bestCount = snapshot[i].count;
            }
        }

        if (best == copyCount || bestCount <= 0) {
            break;
        }

        uintptr_t key = snapshot[best].key ? snapshot[best].key - 1 : 0;
        if (any) {
            AppendText(out, outSize, ",");
        }
        if (hexKey) {
            AppendText(out, outSize, "%08X:%ld", static_cast<unsigned>(key), bestCount);
        } else {
            AppendText(out, outSize, "%u:%ld", static_cast<unsigned>(key), bestCount);
        }
        snapshot[best].count = 0;
        any = true;
    }

    if (!any) {
        AppendText(out, outSize, "none");
    }
}

static void LoadRa3UpdateFrequencyConfig() {
    g_logRa3UpdateFrequency = IniInt("log_ra3_update_frequency", 0);
    g_logRa3UpdateFrequencyIntervalMs = IniInt("log_ra3_update_frequency_interval_ms", 1000);
    if (g_logRa3UpdateFrequencyIntervalMs < 250) {
        g_logRa3UpdateFrequencyIntervalMs = 250;
    }

    g_hookRa3SchedulerFrame = IniInt("hook_ra3_scheduler_frame", 0);
    g_hookRa3PhaseUpdate = IniInt("hook_ra3_phase_update", 0);
    g_hookRa3DrawablePass = IniInt("hook_ra3_drawable_pass", 0);
    g_hookRa3ObjectDirty = IniInt("hook_ra3_object_dirty", 0);
    g_hookRa3RuntimeDrawableFlags = IniInt("hook_ra3_runtime_drawable_flags", 0);
    g_hookRa3LiveConditionSetters = IniInt("hook_ra3_live_condition_setters", 0);
    g_hookRa3InnerTiming = IniInt("hook_ra3_inner_timing", 0);
    g_hookRa3InnerPhaseFrame = IniInt("hook_ra3_inner_phase_frame", 0);
    g_hookRa3InnerTaskCompare = IniInt("hook_ra3_inner_task_compare", 0);
    g_hookRa3InnerTaskSchedule = IniInt("hook_ra3_inner_task_schedule", 0);
    g_hookRa3InnerLateChild = IniInt("hook_ra3_inner_late_child", 0);
    g_hookRa3InnerSchedulerRatio = IniInt("hook_ra3_inner_scheduler_ratio", 0);
    g_hookRa3InnerSchedulerExtra = IniInt("hook_ra3_inner_scheduler_extra", 0);
    g_lateChildSampleWindowMs = IniInt("late_child_sample_window_ms", 0);
    g_lateChildSampleEveryN = IniInt("late_child_sample_every_n", 0);
    if (g_lateChildSampleWindowMs < 0) {
        g_lateChildSampleWindowMs = 0;
    }
    if (g_lateChildSampleWindowMs > 30000) {
        g_lateChildSampleWindowMs = 30000;
    }
    if (g_lateChildSampleEveryN < 0) {
        g_lateChildSampleEveryN = 0;
    }
    if (g_lateChildSampleEveryN > 100000) {
        g_lateChildSampleEveryN = 100000;
    }
    g_hookRa3Phase1ChildCallProbe = IniInt("hook_ra3_phase1_child_call_probe", 0);
    g_ra3Phase1ChildCallProbeIndex = IniInt("ra3_phase1_child_call_probe_index", 21);
    g_phase1ChildCallSampleWindowMs = IniInt("phase1_child_call_sample_window_ms", 0);
    g_phase1ChildCallSampleEveryN = IniInt("phase1_child_call_sample_every_n", 0);
    if (g_phase1ChildCallSampleWindowMs < 0) {
        g_phase1ChildCallSampleWindowMs = 0;
    }
    if (g_phase1ChildCallSampleWindowMs > 30000) {
        g_phase1ChildCallSampleWindowMs = 30000;
    }
    if (g_phase1ChildCallSampleEveryN < 0) {
        g_phase1ChildCallSampleEveryN = 0;
    }
    if (g_phase1ChildCallSampleEveryN > 100000) {
        g_phase1ChildCallSampleEveryN = 100000;
    }
    g_hookRa3B67A0Probe = IniInt("hook_ra3_b67a0_probe", 0);
    g_hookRa3B67A0Subcalls = IniInt("hook_ra3_b67a0_subcalls", 0);
    g_ra3B67A0SubcallProbeIndex = IniInt("ra3_b67a0_subcall_probe_index", -1);
    if (g_ra3B67A0SubcallProbeIndex < -1) {
        g_ra3B67A0SubcallProbeIndex = -1;
    }
    if (g_ra3B67A0SubcallProbeIndex >= RA3_B67_SUBCALL_COUNT) {
        g_ra3B67A0SubcallProbeIndex = -1;
    }
    g_b67A0SampleWindowMs = IniInt("b67a0_sample_window_ms", 0);
    g_b67A0SampleEveryN = IniInt("b67a0_sample_every_n", 0);
    if (g_b67A0SampleWindowMs < 0) {
        g_b67A0SampleWindowMs = 0;
    }
    if (g_b67A0SampleWindowMs > 30000) {
        g_b67A0SampleWindowMs = 30000;
    }
    if (g_b67A0SampleEveryN < 0) {
        g_b67A0SampleEveryN = 0;
    }
    if (g_b67A0SampleEveryN > 1000000) {
        g_b67A0SampleEveryN = 1000000;
    }
    g_hookRa3PendingTimedAction = IniInt("hook_ra3_pending_timed_action", 0);
    g_hookRa3DurationConversionProbe = IniInt("hook_ra3_duration_conversion_probe", 0);
    g_hookRa3VirtualTaskProbe = IniInt("hook_ra3_virtual_task_probe", 0);
    g_hookRa3LaserFreshnessProbe = IniInt("hook_ra3_laser_freshness_probe", 0);
    g_logRa3PendingTimedAction = IniInt("log_ra3_pending_timed_action", 0);
    g_pendingTimedActionSampleEveryN = IniInt("pending_timed_action_sample_every_n", 8);
    g_pendingTimedActionSampleWindowMs = IniInt("pending_timed_action_sample_window_ms", 180000);
    g_pendingTimedActionLogPayloadWords = IniInt("pending_timed_action_log_payload_words", 0);
    g_pendingTimedActionLogFloatFields = IniInt("pending_timed_action_log_float_fields", 0);
    if (g_pendingTimedActionSampleEveryN < 0) {
        g_pendingTimedActionSampleEveryN = 0;
    }
    if (g_pendingTimedActionSampleEveryN > 1000000) {
        g_pendingTimedActionSampleEveryN = 1000000;
    }
    if (g_pendingTimedActionSampleWindowMs < 0) {
        g_pendingTimedActionSampleWindowMs = 0;
    }
    if (g_pendingTimedActionSampleWindowMs > 300000) {
        g_pendingTimedActionSampleWindowMs = 300000;
    }
    g_hookRa3PhaseScopeClockProbe = IniInt("hook_ra3_phase_scope_clock_probe", 0);
    g_ra3ClockProbeStartOffset = IniU32("ra3_clock_probe_start_offset", 0x40);
    g_ra3ClockProbeEndOffset = IniU32("ra3_clock_probe_end_offset", 0x80);
    g_ra3ClockProbeStride = IniU32("ra3_clock_probe_stride", 4);
    if (g_ra3ClockProbeStride < 4) {
        g_ra3ClockProbeStride = 4;
    }
    if (g_ra3ClockProbeStride > 0x40) {
        g_ra3ClockProbeStride = 0x40;
    }
    g_ra3ClockProbeStride &= ~3u;
    if (g_ra3ClockProbeStride == 0) {
        g_ra3ClockProbeStride = 4;
    }
    g_ra3ClockProbeStartOffset &= ~3u;
    g_ra3ClockProbeEndOffset &= ~3u;
    if (g_ra3ClockProbeEndOffset <= g_ra3ClockProbeStartOffset) {
        g_ra3ClockProbeEndOffset = g_ra3ClockProbeStartOffset + g_ra3ClockProbeStride;
    }
    if (g_ra3ClockProbeEndOffset - g_ra3ClockProbeStartOffset > 0x100) {
        g_ra3ClockProbeEndOffset = g_ra3ClockProbeStartOffset + 0x100;
    }
    g_logRa3SchedulerPhaseTrace = IniInt("log_ra3_scheduler_phase_trace", 0);
    g_maxRa3SchedulerPhaseTraceLogs = IniInt("max_ra3_scheduler_phase_trace_logs", 240);
    if (g_maxRa3SchedulerPhaseTraceLogs < 0) {
        g_maxRa3SchedulerPhaseTraceLogs = 0;
    }
    if (g_maxRa3SchedulerPhaseTraceLogs > 5000) {
        g_maxRa3SchedulerPhaseTraceLogs = 5000;
    }
    g_hookRa3Scheduler50RwProbe = IniInt("hook_ra3_scheduler_50_rw_probe", 0);
    g_logRa3Scheduler50RwProbe = IniInt("log_ra3_scheduler_50_rw_probe", 0);
    g_maxScheduler50RwLogs = IniInt("max_scheduler_50_rw_logs", 300);
    if (g_maxScheduler50RwLogs < 0) {
        g_maxScheduler50RwLogs = 0;
    }
    if (g_maxScheduler50RwLogs > 2000) {
        g_maxScheduler50RwLogs = 2000;
    }
    g_patchRa3Scheduler50Rollback = IniInt("patch_ra3_scheduler_50_rollback", 0);
    g_logRa3Scheduler50Rollback = IniInt("log_ra3_scheduler_50_rollback", 0);
    g_maxScheduler50RollbackLogs = IniInt("max_scheduler_50_rollback_logs", 200);
    if (g_maxScheduler50RollbackLogs < 0) {
        g_maxScheduler50RollbackLogs = 0;
    }
    if (g_maxScheduler50RollbackLogs > 2000) {
        g_maxScheduler50RollbackLogs = 2000;
    }
}

static void RecordRa3InnerProbe(
    Ra3InnerProbeId id,
    uint32_t owner,
    uint32_t beforeValue,
    uint32_t afterValue,
    uint32_t deltaValue,
    uintptr_t caller
) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3InnerTiming ||
        id < 0 || id >= RA3_INNER_COUNT) {
        return;
    }

    Ra3InnerProbeStats& s = g_ra3InnerProbes[id];
    InterlockedIncrement(&s.hits);
    int currentPhase = g_currentRa3PhaseArg;
    int currentGroup = g_currentRa3FrameGroup;
    uintptr_t currentPhaseCaller = g_currentRa3PhaseCaller;
    if (currentPhase >= 1 && currentPhase <= 6) {
        InterlockedIncrement(&s.phaseHits[currentPhase]);
        if (currentGroup == 1) {
            InterlockedIncrement(&s.group1Hits);
        } else if (currentGroup == 4) {
            InterlockedIncrement(&s.group4Hits);
        } else {
            InterlockedIncrement(&s.otherPhaseHits);
        }
        if (currentPhaseCaller) {
            RecordRa3FrequencyBucket(s.phaseCallers, 4, currentPhaseCaller);
        }
    } else {
        InterlockedIncrement(&s.otherPhaseHits);
    }

    if (g_inRa3Phase1Update) {
        InterlockedIncrement(&s.inPhase1);
        if (g_currentPhase1ShouldAdvanceGameLogic) {
            InterlockedIncrement(&s.allowIntent);
        } else {
            InterlockedIncrement(&s.skipIntent);
        }
    } else {
        InterlockedIncrement(&s.outsidePhase1);
    }
    if (beforeValue != afterValue) {
        InterlockedIncrement(&s.changed);
    }

    InterlockedExchange(&s.lastOwner, static_cast<LONG>(owner));
    InterlockedExchange(&s.lastBefore, static_cast<LONG>(beforeValue));
    InterlockedExchange(&s.lastAfter, static_cast<LONG>(afterValue));
    InterlockedExchange(&s.lastDelta, static_cast<LONG>(deltaValue));
    InterlockedExchange(&s.lastPhase, static_cast<LONG>(currentPhase));
    InterlockedExchange(&s.lastFrameGroup, static_cast<LONG>(currentGroup));
    RecordRa3FrequencyBucket(s.callers, 8, caller);
}

static void MaybeLogRa3LateChildSample() {
    if (!g_hookRa3InnerLateChild || g_lateChildSampleWindowMs <= 0 ||
        g_lateChildSampleEveryN <= 0) {
        return;
    }

    DWORD now = GetTickCount();
    if (g_lateChildSampleStartTick == 0) {
        g_lateChildSampleStartTick = now;
    }
    if (now - g_lateChildSampleStartTick >
        static_cast<DWORD>(g_lateChildSampleWindowMs)) {
        return;
    }

    LONG hit = InterlockedIncrement(&g_lateChildSampleHitCount);
    if (hit % g_lateChildSampleEveryN != 0) {
        return;
    }

    LONG slot = InterlockedIncrement(&g_lateChildSampleLogCount);
    if (slot > 120) {
        return;
    }

    Log(
        "ra3latechild-sample hit=%ld phase=%d group=%d inPhase1=%d allowIntent=%d phaseCaller=%08X callSite=%08X target=%08X",
        hit,
        g_currentRa3PhaseArg,
        g_currentRa3FrameGroup,
        g_inRa3Phase1Update ? 1 : 0,
        g_currentPhase1ShouldAdvanceGameLogic ? 1 : 0,
        static_cast<unsigned>(g_currentRa3PhaseCaller),
        static_cast<unsigned>(g_lateChildCallSite),
        static_cast<unsigned>(g_lateChildOriginalTarget)
    );
}

static bool LookupRa3Phase1ChildCallProbeTarget(int index, uintptr_t* callOut) {
    if (callOut) {
        *callOut = 0;
    }
    bool uprising = g_addr.gameLogicUpdateFunc == VA_GAME_LOGIC_UPDATE_FUNC;
    for (size_t i = 0; i < ARRAYSIZE(kPhase1CallGateTargets); ++i) {
        if (kPhase1CallGateTargets[i].index == index) {
            if (callOut) {
                *callOut = uprising
                    ? kPhase1CallGateTargets[i].uprisingCall
                    : kPhase1CallGateTargets[i].baseRa3Call;
            }
            return true;
        }
    }
    return false;
}

static bool IsRejectedRa3Phase1ChildCallIndex(int index) {
    return index == 20 || index == 34;
}

static void MaybeLogRa3Phase1ChildCallSample(LONG hit) {
    if (g_phase1ChildCallSampleWindowMs <= 0 ||
        g_phase1ChildCallSampleEveryN <= 0) {
        return;
    }

    DWORD now = GetTickCount();
    if (g_phase1ChildCallSampleStartTick == 0) {
        g_phase1ChildCallSampleStartTick = now;
    }
    if (now - g_phase1ChildCallSampleStartTick >
        static_cast<DWORD>(g_phase1ChildCallSampleWindowMs)) {
        return;
    }

    if (hit % g_phase1ChildCallSampleEveryN != 0) {
        return;
    }

    LONG slot = InterlockedIncrement(&g_phase1ChildCallSampleLogCount);
    if (slot > 120) {
        return;
    }

    Log(
        "ra3phase1child-sample hit=%ld index=%d phase=%d group=%d inPhase1=%d allowIntent=%d phaseCaller=%08X callSite=%08X target=%08X",
        hit,
        g_ra3Phase1ChildCallProbeIndex,
        g_currentRa3PhaseArg,
        g_currentRa3FrameGroup,
        g_inRa3Phase1Update ? 1 : 0,
        g_currentPhase1ShouldAdvanceGameLogic ? 1 : 0,
        static_cast<unsigned>(g_currentRa3PhaseCaller),
        static_cast<unsigned>(g_phase1ChildCallProbeSite),
        static_cast<unsigned>(g_phase1ChildCallProbeTarget)
    );
}

extern "C" __declspec(noinline)
void __stdcall LogRa3Phase1ChildCallProbe() {
    if (!g_logRa3UpdateFrequency || !g_hookRa3Phase1ChildCallProbe) {
        return;
    }

    Ra3Phase1ChildCallProbeStats& s = g_ra3Phase1ChildCallProbe;
    LONG hit = InterlockedIncrement(&s.hits);
    int currentPhase = g_currentRa3PhaseArg;
    int currentGroup = g_currentRa3FrameGroup;
    uintptr_t currentPhaseCaller = g_currentRa3PhaseCaller;

    if (currentPhase >= 1 && currentPhase <= 6) {
        InterlockedIncrement(&s.phaseHits[currentPhase]);
        if (currentGroup == 1) {
            InterlockedIncrement(&s.group1Hits);
        } else if (currentGroup == 4) {
            InterlockedIncrement(&s.group4Hits);
        } else {
            InterlockedIncrement(&s.otherPhaseHits);
        }
        if (currentPhaseCaller) {
            RecordRa3FrequencyBucket(s.phaseCallers, 4, currentPhaseCaller);
        }
    } else {
        InterlockedIncrement(&s.otherPhaseHits);
    }

    if (g_inRa3Phase1Update) {
        InterlockedIncrement(&s.inPhase1);
        if (g_currentPhase1ShouldAdvanceGameLogic) {
            InterlockedIncrement(&s.allowIntent);
        } else {
            InterlockedIncrement(&s.skipIntent);
        }
    } else {
        InterlockedIncrement(&s.outsidePhase1);
    }

    InterlockedExchange(&s.lastPhase, static_cast<LONG>(currentPhase));
    InterlockedExchange(&s.lastFrameGroup, static_cast<LONG>(currentGroup));
    MaybeLogRa3Phase1ChildCallSample(hit);
}

static void RecordRa3B67A0Context(
    LONG* inPhase1,
    LONG* allowIntent,
    LONG* skipIntent,
    LONG* outsidePhase1,
    LONG phaseHits[7],
    LONG* group1Hits,
    LONG* group4Hits,
    LONG* otherPhaseHits
) {
    int currentPhase = g_currentRa3PhaseArg;
    int currentGroup = g_currentRa3FrameGroup;

    if (currentPhase >= 1 && currentPhase <= 6) {
        InterlockedIncrement(&phaseHits[currentPhase]);
        if (currentGroup == 1) {
            InterlockedIncrement(group1Hits);
        } else if (currentGroup == 4) {
            InterlockedIncrement(group4Hits);
        } else {
            InterlockedIncrement(otherPhaseHits);
        }
    } else {
        InterlockedIncrement(otherPhaseHits);
    }

    if (g_inRa3Phase1Update) {
        InterlockedIncrement(inPhase1);
        if (g_currentPhase1ShouldAdvanceGameLogic) {
            InterlockedIncrement(allowIntent);
        } else {
            InterlockedIncrement(skipIntent);
        }
    } else {
        InterlockedIncrement(outsidePhase1);
    }
}

static bool IsRa3B67A0SampleHit(LONG hit) {
    if (g_b67A0SampleWindowMs <= 0 || g_b67A0SampleEveryN <= 0) {
        return false;
    }

    DWORD now = GetTickCount();
    if (g_b67A0SampleStartTick == 0) {
        g_b67A0SampleStartTick = now;
    }
    if (now - g_b67A0SampleStartTick > static_cast<DWORD>(g_b67A0SampleWindowMs)) {
        return false;
    }
    if (hit % g_b67A0SampleEveryN != 0) {
        return false;
    }
    return true;
}

static void MaybeLogRa3B67A0Sample(LONG hit, uint32_t thisPtr, uint32_t arg, bool sampleHit) {
    if (!sampleHit) {
        return;
    }
    LONG slot = InterlockedIncrement(&g_b67A0SampleLogCount);
    if (slot > 120) {
        return;
    }

    uint32_t flags80 = 0;
    uint32_t flags88 = 0;
    uint32_t timer468 = 0;
    uint32_t timer46c = 0;
    uint32_t scheduler50 = 0;
    ReadU32Safe(reinterpret_cast<uint8_t*>(thisPtr + 0x80), &flags80);
    ReadU32Safe(reinterpret_cast<uint8_t*>(thisPtr + 0x88), &flags88);
    ReadU32Safe(reinterpret_cast<uint8_t*>(thisPtr + 0x468), &timer468);
    ReadU32Safe(reinterpret_cast<uint8_t*>(thisPtr + 0x46C), &timer46c);
    if (g_addr.schedulerObjectGlobal && g_gameBase) {
        uint32_t schedulerObj = 0;
        uint8_t* schedulerGlobalPtr = reinterpret_cast<uint8_t*>(
            reinterpret_cast<uintptr_t>(g_gameBase) + (g_addr.schedulerObjectGlobal - GHIDRA_BASE)
        );
        if (ReadU32Safe(schedulerGlobalPtr, &schedulerObj) && schedulerObj) {
            ReadU32Safe(reinterpret_cast<uint8_t*>(schedulerObj + 0x50), &scheduler50);
        }
    }

    Log(
        "ra3b67a0-sample hit=%ld this=%08X arg=%08X phase=%d group=%d inPhase1=%d allowIntent=%d scheduler50=%08X flags80=%08X flags88=%08X timer468=%08X timer46c=%08X phaseCaller=%08X",
        hit,
        thisPtr,
        arg,
        g_currentRa3PhaseArg,
        g_currentRa3FrameGroup,
        g_inRa3Phase1Update ? 1 : 0,
        g_currentPhase1ShouldAdvanceGameLogic ? 1 : 0,
        scheduler50,
        flags80,
        flags88,
        timer468,
        timer46c,
        static_cast<unsigned>(g_currentRa3PhaseCaller)
    );
}

extern "C" __declspec(noinline)
void __stdcall LogRa3B67A0EntryProbe(uint32_t thisPtr, uint32_t arg) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3B67A0Probe) {
        return;
    }

    g_currentRa3B67A0This = thisPtr;
    g_currentRa3B67A0Arg = arg;

    Ra3B67A0ProbeStats& s = g_ra3B67A0Probe;
    LONG hit = InterlockedIncrement(&s.hits);
    LONG sampleHitNumber = InterlockedIncrement(&g_b67A0SampleHitCount);
    bool sampleHit = IsRa3B67A0SampleHit(sampleHitNumber);
    RecordRa3B67A0Context(
        &s.inPhase1,
        &s.allowIntent,
        &s.skipIntent,
        &s.outsidePhase1,
        s.phaseHits,
        &s.group1Hits,
        &s.group4Hits,
        &s.otherPhaseHits
    );

    InterlockedExchange(&s.lastThis, static_cast<LONG>(thisPtr));
    InterlockedExchange(&s.lastArg, static_cast<LONG>(arg));
    if (sampleHit && thisPtr) {
        uint32_t value = 0;
        if (ReadU32Safe(reinterpret_cast<uint8_t*>(thisPtr + 0x80), &value)) {
            InterlockedExchange(&s.lastFlags80, static_cast<LONG>(value));
        }
        if (ReadU32Safe(reinterpret_cast<uint8_t*>(thisPtr + 0x88), &value)) {
            InterlockedExchange(&s.lastFlags88, static_cast<LONG>(value));
        }
        if (ReadU32Safe(reinterpret_cast<uint8_t*>(thisPtr + 0x468), &value)) {
            InterlockedExchange(&s.lastTimer468, static_cast<LONG>(value));
        }
        if (ReadU32Safe(reinterpret_cast<uint8_t*>(thisPtr + 0x46C), &value)) {
            InterlockedExchange(&s.lastTimer46C, static_cast<LONG>(value));
        }
        RecordRa3FrequencyBucket(s.objects, 8, thisPtr);
    }
    if (sampleHit && g_addr.schedulerObjectGlobal && g_gameBase) {
        uint32_t schedulerObj = 0;
        uint8_t* schedulerGlobalPtr = reinterpret_cast<uint8_t*>(
            reinterpret_cast<uintptr_t>(g_gameBase) + (g_addr.schedulerObjectGlobal - GHIDRA_BASE)
        );
        uint32_t scheduler50 = 0;
        if (ReadU32Safe(schedulerGlobalPtr, &schedulerObj) && schedulerObj &&
            ReadU32Safe(reinterpret_cast<uint8_t*>(schedulerObj + 0x50), &scheduler50)) {
            InterlockedExchange(&s.lastScheduler50, static_cast<LONG>(scheduler50));
        }
    }
    if (sampleHit && g_currentRa3PhaseCaller) {
        RecordRa3FrequencyBucket(s.phaseCallers, 4, g_currentRa3PhaseCaller);
    }
    MaybeLogRa3B67A0Sample(sampleHitNumber, thisPtr, arg, sampleHit);
}

extern "C" __declspec(noinline)
void __stdcall LogRa3B67A0SubcallProbe(uint32_t subcallId) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3B67A0Subcalls ||
        subcallId >= RA3_B67_SUBCALL_COUNT) {
        return;
    }

    Ra3B67A0SubcallStats& s = g_ra3B67A0Subcalls[subcallId];
    InterlockedIncrement(&s.hits);
    RecordRa3B67A0Context(
        &s.inPhase1,
        &s.allowIntent,
        &s.skipIntent,
        &s.outsidePhase1,
        s.phaseHits,
        &s.group1Hits,
        &s.group4Hits,
        &s.otherPhaseHits
    );
    InterlockedExchange(&s.lastThis, static_cast<LONG>(g_currentRa3B67A0This));
    InterlockedExchange(&s.lastArg, static_cast<LONG>(g_currentRa3B67A0Arg));
    if (g_currentRa3B67A0This) {
        RecordRa3FrequencyBucket(s.objects, 8, g_currentRa3B67A0This);
    }
}

static bool IsRa3PendingTimedActionSampleHit(LONG hit) {
    if (!g_logRa3PendingTimedAction ||
        g_pendingTimedActionSampleWindowMs <= 0 ||
        g_pendingTimedActionSampleEveryN <= 0) {
        return false;
    }

    if (hit != 1 && (hit % g_pendingTimedActionSampleEveryN) != 0) {
        return false;
    }

    DWORD now = GetTickCount();
    if (g_pendingTimedActionSampleStartTick == 0) {
        g_pendingTimedActionSampleStartTick = now;
    }
    if (now - g_pendingTimedActionSampleStartTick >
        static_cast<DWORD>(g_pendingTimedActionSampleWindowMs)) {
        return false;
    }
    // Spread the bounded samples across the match, including later aircraft actions.
    if (g_pendingTimedActionLastSampleTick != 0 &&
        now - g_pendingTimedActionLastSampleTick < 10000) {
        return false;
    }
    if (InterlockedCompareExchange(&g_pendingTimedActionSampleLogCount, 0, 0) >= 16) {
        return false;
    }
    g_pendingTimedActionLastSampleTick = now;
    return true;
}

static uint32_t ReadU32OrZero(uint32_t address) {
    uint32_t value = 0;
    ReadU32Safe(reinterpret_cast<uint8_t*>(address), &value);
    return value;
}

static float ReadF32OrZero(uint32_t address) {
    float value = 0.0f;
    ReadF32Safe(reinterpret_cast<uint8_t*>(address), &value);
    return value;
}

static void RecordRa3PendingTimedActionContext() {
    RecordRa3B67A0Context(
        &g_ra3PendingTimedAction.inPhase1,
        &g_ra3PendingTimedAction.allowIntent,
        &g_ra3PendingTimedAction.skipIntent,
        &g_ra3PendingTimedAction.outsidePhase1,
        g_ra3PendingTimedAction.phaseHits,
        &g_ra3PendingTimedAction.group1Hits,
        &g_ra3PendingTimedAction.group4Hits,
        &g_ra3PendingTimedAction.otherPhaseHits
    );
}

static uint32_t ResolvePendingActionHandlerTarget(uint32_t handler) {
    uint32_t vtable = 0;
    uint32_t target = 0;
    if (handler &&
        ReadU32Safe(reinterpret_cast<uint8_t*>(handler), &vtable) &&
        vtable) {
        ReadU32Safe(reinterpret_cast<uint8_t*>(vtable + 0x10), &target);
    }
    return target;
}

static void MaybeLogRa3PendingTimedActionExpireSample(
    LONG hit,
    uint32_t owner,
    uint32_t node,
    uint32_t payload,
    float oldCountdown,
    float newCountdown,
    bool oldCountdownExact,
    float node60,
    uint32_t handler,
    uint32_t callbackTarget,
    uint32_t attachedSource,
    uint32_t flags471,
    uint32_t payloadType,
    bool sampleHit
) {
    if (!sampleHit) {
        return;
    }

    LONG slot = InterlockedIncrement(&g_pendingTimedActionSampleLogCount);
    if (slot > 16) {
        return;
    }

    uint32_t p44 = 0;
    uint32_t p7c = 0;
    uint32_t p80 = 0;
    float p4c = 0.0f;
    float p50 = 0.0f;
    float p54 = 0.0f;
    float p58 = 0.0f;
    float p5c = 0.0f;
    float p60 = 0.0f;
    float p70 = 0.0f;
    float p74 = 0.0f;
    float p78 = 0.0f;

    if (payload) {
        if (g_pendingTimedActionLogPayloadWords) {
            p44 = ReadU32OrZero(payload + 0x44);
            p7c = ReadU32OrZero(payload + 0x7C);
            p80 = ReadU32OrZero(payload + 0x80);
        }
        if (g_pendingTimedActionLogFloatFields) {
            p4c = ReadF32OrZero(payload + 0x4C);
            p50 = ReadF32OrZero(payload + 0x50);
            p54 = ReadF32OrZero(payload + 0x54);
            p58 = ReadF32OrZero(payload + 0x58);
            p5c = ReadF32OrZero(payload + 0x5C);
            p60 = ReadF32OrZero(payload + 0x60);
            p70 = ReadF32OrZero(payload + 0x70);
            p74 = ReadF32OrZero(payload + 0x74);
            p78 = ReadF32OrZero(payload + 0x78);
        }
    }

    Log(
        "ra3pta-expire sample=%ld hit=%ld owner=%08X node=%08X payload=%08X phase=%d group=%d allowIntent=%d old48=%.3f new48=%.3f oldExact=%d node60=%.3f handler=%08X cbTarget=%08X attachedF4=%08X flags471=%02X payloadType=%08X p44=%08X p4c=%.3f p50=%.3f p54=%.3f p58=%.3f p5c=%.3f p60=%.3f p70=%.3f p74=%.3f p78=%.3f p7c=%08X p80=%08X",
        slot,
        hit,
        owner,
        node,
        payload,
        g_currentRa3PhaseArg,
        g_currentRa3FrameGroup,
        g_currentPhase1ShouldAdvanceGameLogic ? 1 : 0,
        oldCountdown,
        newCountdown,
        oldCountdownExact ? 1 : 0,
        node60,
        handler,
        callbackTarget,
        attachedSource,
        flags471 & 0xFF,
        payloadType,
        p44,
        p4c,
        p50,
        p54,
        p58,
        p5c,
        p60,
        p70,
        p74,
        p78,
        p7c,
        p80
    );
}

extern "C" __declspec(noinline)
void __stdcall LogRa3PendingTimedActionEntryProbe(uint32_t owner) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3PendingTimedAction) {
        return;
    }

    Ra3PendingTimedActionStats& s = g_ra3PendingTimedAction;
    InterlockedIncrement(&s.hits);
    RecordRa3PendingTimedActionContext();
    uint32_t first = 0;
    if (owner &&
        ReadU32Safe(reinterpret_cast<uint8_t*>(owner + 0x100), &first) &&
        first != owner + 0x100) {
        InterlockedIncrement(&s.nonEmptyObjects);
    }
}

extern "C" __declspec(noinline)
void __stdcall LogRa3PendingTimedActionNodeProbe(uint32_t owner, uint32_t node, uint32_t oldCountdownBits) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3PendingTimedAction) {
        return;
    }

    InterlockedIncrement(&g_ra3PendingTimedAction.nodesDecremented);
    float oldCountdown = 0.0f;
    memcpy(&oldCountdown, &oldCountdownBits, sizeof(oldCountdown));
    g_pendingTimedActionObservedNode = oldCountdown < 1.0f ? node : 0;
    g_pendingTimedActionObservedOldCountdown = oldCountdown;
    (void)owner;
}

extern "C" __declspec(noinline)
void __stdcall LogRa3PendingTimedActionExpiredProbe(uint32_t owner, uint32_t node, uint32_t payload) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3PendingTimedAction) {
        return;
    }

    Ra3PendingTimedActionStats& s = g_ra3PendingTimedAction;
    LONG hit = InterlockedIncrement(&s.expiredNodes);
    LONG sampleHitNumber = InterlockedIncrement(&g_pendingTimedActionSampleHitCount);
    bool sampleHit = IsRa3PendingTimedActionSampleHit(sampleHitNumber);

    uint32_t flags471 = owner ? ReadU32OrZero(owner + 0x471) & 0xFF : 0;
    uint32_t handler = owner ? ReadU32OrZero(owner + 0x33C) : 0;
    if ((flags471 & 1) == 0) {
        InterlockedIncrement(&s.modeBit0Clear);
        if (handler) {
            InterlockedIncrement(&s.handlerCallbacks);
        }
    } else {
        InterlockedIncrement(&s.modeBit0Set);
    }

    if (!sampleHit) {
        return;
    }

    uint32_t callbackTarget = ResolvePendingActionHandlerTarget(handler);
    uint32_t attachedSource = owner ? ReadU32OrZero(owner + 0x0F4) : 0;
    uint32_t payloadType = payload ? ReadU32OrZero(payload) : 0;
    float newCountdown = node ? ReadF32OrZero(node + 0x48) : 0.0f;
    bool oldCountdownExact = node && g_pendingTimedActionObservedNode == node;
    float oldCountdown = oldCountdownExact ? g_pendingTimedActionObservedOldCountdown : newCountdown + 1.0f;
    float node60 = node ? ReadF32OrZero(node + 0x60) : 0.0f;

    InterlockedExchange(&s.lastOwner, static_cast<LONG>(owner));
    InterlockedExchange(&s.lastNode, static_cast<LONG>(node));
    InterlockedExchange(&s.lastPayload, static_cast<LONG>(payload));
    InterlockedExchange(&s.lastHandler, static_cast<LONG>(handler));
    InterlockedExchange(&s.lastCallbackTarget, static_cast<LONG>(callbackTarget));
    InterlockedExchange(&s.lastAttachedSource, static_cast<LONG>(attachedSource));
    InterlockedExchange(&s.lastFlags471, static_cast<LONG>(flags471));
    InterlockedExchange(&s.lastPayloadType, static_cast<LONG>(payloadType));

    RecordRa3FrequencyBucket(s.owners, 8, owner);
    if (payloadType) {
        RecordRa3FrequencyBucket(s.payloadTypes, 8, payloadType);
    }
    if (callbackTarget) {
        RecordRa3FrequencyBucket(s.handlerTargets, 8, callbackTarget);
    }

    MaybeLogRa3PendingTimedActionExpireSample(
        sampleHitNumber,
        owner,
        node,
        payload,
        oldCountdown,
        newCountdown,
        oldCountdownExact,
        node60,
        handler,
        callbackTarget,
        attachedSource,
        flags471,
        payloadType,
        sampleHit
    );
}

extern "C" __declspec(noinline)
void __stdcall LogRa3PendingTimedActionApplyPayloadProbe(uint32_t owner, uint32_t payload) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3PendingTimedAction) {
        return;
    }

    InterlockedIncrement(&g_ra3PendingTimedAction.call0079B840);
    (void)owner;
    (void)payload;
}

extern "C" __declspec(noinline)
void __stdcall LogRa3PendingTimedActionDrawableRefreshProbe(uint32_t source, uint32_t resolvedDrawable) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3PendingTimedAction) {
        return;
    }

    InterlockedIncrement(&g_ra3PendingTimedAction.visualRefreshCalls);
    (void)source;
    (void)resolvedDrawable;
}

extern "C" __declspec(noinline)
void __stdcall LogRa3InnerTimingProbe(uint32_t id, uint32_t owner, uint32_t beforeValue, uint32_t afterValue) {
    uint32_t deltaValue = afterValue - beforeValue;
    RecordRa3InnerProbe(
        static_cast<Ra3InnerProbeId>(id),
        owner,
        beforeValue,
        afterValue,
        deltaValue,
        id < RA3_INNER_COUNT ? g_ra3InnerProbes[id].ghidraVA : 0
    );
}

extern "C" __declspec(noinline)
void __stdcall LogRa3InnerTimingDeltaProbe(uint32_t id, uint32_t owner, uint32_t deltaValue) {
    uint32_t afterValue = 0;
    uint32_t beforeValue = 0;
    if (owner && ReadU32Safe(reinterpret_cast<uint8_t*>(owner + 0x50), &afterValue)) {
        beforeValue = afterValue - deltaValue;
    }

    RecordRa3InnerProbe(
        static_cast<Ra3InnerProbeId>(id),
        owner,
        beforeValue,
        afterValue,
        deltaValue,
        id < RA3_INNER_COUNT ? g_ra3InnerProbes[id].ghidraVA : 0
    );
}

extern "C" __declspec(noinline)
void __stdcall LogRa3InnerTimingNoFieldProbe(uint32_t id) {
    if (id == RA3_INNER_LATE_PHASE1_CHILD) {
        MaybeLogRa3LateChildSample();
    }
    RecordRa3InnerProbe(
        static_cast<Ra3InnerProbeId>(id),
        0,
        0,
        0,
        0,
        id < RA3_INNER_COUNT ? g_ra3InnerProbes[id].ghidraVA : 0
    );
}

static Ra3ClockFieldProbeStats* GetRa3ClockFieldProbeSlot(uint32_t offset) {
    LONG encoded = static_cast<LONG>(offset + 1);
    for (size_t i = 0; i < 16; ++i) {
        if (InterlockedCompareExchange(&g_ra3ClockFieldProbes[i].offsetPlusOne, 0, 0) == encoded) {
            return &g_ra3ClockFieldProbes[i];
        }
    }

    for (size_t i = 0; i < 16; ++i) {
        LONG expected = 0;
        if (InterlockedCompareExchange(&g_ra3ClockFieldProbes[i].offsetPlusOne, encoded, expected) == expected) {
            return &g_ra3ClockFieldProbes[i];
        }
    }

    return &g_ra3ClockFieldProbes[15];
}

static void RecordRa3ClockFieldProbe(
    uint32_t owner,
    uint32_t offset,
    uint32_t beforeValue,
    uint32_t afterValue,
    uintptr_t caller
) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3PhaseScopeClockProbe) {
        return;
    }

    Ra3ClockFieldProbeStats* s = GetRa3ClockFieldProbeSlot(offset);
    if (!s) {
        return;
    }

    InterlockedIncrement(&s->hits);
    if (g_inRa3Phase1Update) {
        InterlockedIncrement(&s->inPhase1);
        if (g_currentPhase1ShouldAdvanceGameLogic) {
            InterlockedIncrement(&s->allowIntent);
        } else {
            InterlockedIncrement(&s->skipIntent);
        }
    } else {
        InterlockedIncrement(&s->outsidePhase1);
    }
    if (beforeValue != afterValue) {
        InterlockedIncrement(&s->changed);
    }

    InterlockedExchange(&s->lastOwner, static_cast<LONG>(owner));
    InterlockedExchange(&s->lastBefore, static_cast<LONG>(beforeValue));
    InterlockedExchange(&s->lastAfter, static_cast<LONG>(afterValue));
    InterlockedExchange(&s->lastDelta, static_cast<LONG>(afterValue - beforeValue));
    RecordRa3FrequencyBucket(s->callers, 8, caller);
}

static int CaptureRa3SchedulerClockFieldSnapshot(
    Ra3ClockFieldSnapshot* snapshot,
    size_t maxFields,
    uint32_t* schedulerObjOut
) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3PhaseScopeClockProbe ||
        !snapshot || maxFields == 0 || !g_addr.schedulerObjectGlobal) {
        return 0;
    }

    if (!g_gameBase || g_addr.schedulerObjectGlobal < GHIDRA_BASE) {
        return 0;
    }

    uint8_t* schedulerGlobalPtr = reinterpret_cast<uint8_t*>(
        reinterpret_cast<uintptr_t>(g_gameBase) + (g_addr.schedulerObjectGlobal - GHIDRA_BASE)
    );

    uint32_t schedulerObj = 0;
    if (!ReadU32Safe(schedulerGlobalPtr, &schedulerObj) || schedulerObj == 0) {
        return 0;
    }

    if (schedulerObjOut) {
        *schedulerObjOut = schedulerObj;
    }

    int count = 0;
    for (uint32_t offset = g_ra3ClockProbeStartOffset;
         offset < g_ra3ClockProbeEndOffset && count < static_cast<int>(maxFields);
         offset += g_ra3ClockProbeStride) {
        uint32_t value = 0;
        if (ReadU32Safe(reinterpret_cast<uint8_t*>(schedulerObj + offset), &value)) {
            snapshot[count].offset = offset;
            snapshot[count].beforeValue = value;
            snapshot[count].valid = true;
            ++count;
        }
    }

    return count;
}

static void RecordRa3SchedulerClockFieldDeltas(
    const Ra3ClockFieldSnapshot* snapshot,
    int count,
    uint32_t schedulerObj,
    uintptr_t caller
) {
    if (!snapshot || count <= 0 || schedulerObj == 0) {
        return;
    }

    for (int i = 0; i < count; ++i) {
        if (!snapshot[i].valid) {
            continue;
        }

        uint32_t afterValue = 0;
        if (ReadU32Safe(reinterpret_cast<uint8_t*>(schedulerObj + snapshot[i].offset), &afterValue)) {
            RecordRa3ClockFieldProbe(
                schedulerObj,
                snapshot[i].offset,
                snapshot[i].beforeValue,
                afterValue,
                caller
            );
        }
    }
}

static void AppendAndResetRa3ClockFieldStats(char* out, size_t outSize, double scale) {
    if (!out || !outSize || !g_hookRa3PhaseScopeClockProbe) {
        return;
    }

    AppendText(out, outSize, " clockFields[");
    bool any = false;
    for (size_t i = 0; i < 16; ++i) {
        Ra3ClockFieldProbeStats& s = g_ra3ClockFieldProbes[i];
        LONG encodedOffset = InterlockedCompareExchange(&s.offsetPlusOne, 0, 0);
        LONG hits = InterlockedExchange(&s.hits, 0);
        LONG inPhase = InterlockedExchange(&s.inPhase1, 0);
        LONG allow = InterlockedExchange(&s.allowIntent, 0);
        LONG skip = InterlockedExchange(&s.skipIntent, 0);
        LONG outside = InterlockedExchange(&s.outsidePhase1, 0);
        LONG changed = InterlockedExchange(&s.changed, 0);
        LONG owner = InterlockedCompareExchange(&s.lastOwner, 0, 0);
        LONG beforeValue = InterlockedCompareExchange(&s.lastBefore, 0, 0);
        LONG afterValue = InterlockedCompareExchange(&s.lastAfter, 0, 0);
        LONG deltaValue = InterlockedCompareExchange(&s.lastDelta, 0, 0);

        if (encodedOffset == 0 && hits == 0) {
            continue;
        }

        if (any) {
            AppendText(out, outSize, ";");
        }

        uint32_t offset = encodedOffset > 0 ? static_cast<uint32_t>(encodedOffset - 1) : 0;
        AppendText(
            out,
            outSize,
            "+%02X=%.1f in=%.1f allow=%.1f skip=%.1f out=%.1f chg=%.1f owner=%08X last=%08X->%08X d=%08X",
            static_cast<unsigned>(offset),
            hits * scale,
            inPhase * scale,
            allow * scale,
            skip * scale,
            outside * scale,
            changed * scale,
            static_cast<unsigned>(owner),
            static_cast<unsigned>(beforeValue),
            static_cast<unsigned>(afterValue),
            static_cast<unsigned>(deltaValue)
        );

        char callerText[256]{};
        AppendAndResetTopBuckets(callerText, sizeof(callerText), " callers", s.callers, 8, true);
        AppendText(out, outSize, "%s", callerText);
        any = true;
    }

    if (!any) {
        AppendText(out, outSize, "none");
    }
    AppendText(out, outSize, "]");
}

static const char* Ra3Scheduler50SiteLabel(uint32_t siteId) {
    if (siteId < RA3_SCHED50_SITE_COUNT) {
        return g_ra3Scheduler50RwStats[siteId].label;
    }
    return "unknown";
}

static uintptr_t Ra3Scheduler50SiteVA(uint32_t siteId) {
    if (siteId < RA3_SCHED50_SITE_COUNT) {
        return g_ra3Scheduler50RwStats[siteId].ghidraVA;
    }
    return 0;
}

static void RecordRa3Scheduler50RwProbe(
    uint32_t siteId,
    bool isWrite,
    uint32_t owner,
    uint32_t oldValue,
    uint32_t newValue
) {
    if (!g_hookRa3Scheduler50RwProbe || siteId >= RA3_SCHED50_SITE_COUNT) {
        return;
    }

    if (g_uprisingTimingObserverRequested && g_uprisingEngineIdentityVerified) {
        if (siteId == RA3_SCHED50_PHASE_INCREMENT && isWrite) {
            InterlockedIncrement(&g_uprisingFrameWriterCount);
        } else if (siteId == RA3_SCHED50_TASK_COMPARE && !isWrite) {
            InterlockedIncrement(&g_uprisingTaskCompareCount);
        } else if (siteId == RA3_SCHED50_TASK_SCHEDULE && !isWrite) {
            InterlockedIncrement(&g_uprisingTaskScheduleCount);
        }
    }

    Ra3Scheduler50RwStats& s = g_ra3Scheduler50RwStats[siteId];
    if (isWrite) {
        InterlockedIncrement(&s.writes);
        InterlockedExchange(&s.lastOld, static_cast<LONG>(oldValue));
        InterlockedExchange(&s.lastNew, static_cast<LONG>(newValue));
    } else {
        InterlockedIncrement(&s.reads);
        InterlockedExchange(&s.lastValue, static_cast<LONG>(newValue));
    }

    if (g_inRa3Phase1Update) {
        InterlockedIncrement(&s.inPhase1);
        if (g_currentPhase1ShouldAdvanceGameLogic) {
            InterlockedIncrement(&s.allowIntent);
        } else {
            InterlockedIncrement(&s.skipIntent);
        }
    } else {
        InterlockedIncrement(&s.outsidePhase1);
    }

    LONG seq = InterlockedIncrement(&g_scheduler50RwSequence);
    if (g_logRa3Scheduler50RwProbe) {
        LONG slot = InterlockedIncrement(&g_scheduler50RwLogCount);
        if (slot <= g_maxScheduler50RwLogs) {
            Log(
                "ra3sched50 seq=%ld site=%s va=%08X op=%s owner=%08X value=%08X old=%08X new=%08X inPhase1=%d allowIntent=%d phase=%d",
                seq,
                Ra3Scheduler50SiteLabel(siteId),
                static_cast<unsigned>(Ra3Scheduler50SiteVA(siteId)),
                isWrite ? "write" : "read",
                owner,
                newValue,
                oldValue,
                newValue,
                g_inRa3Phase1Update ? 1 : 0,
                g_currentPhase1ShouldAdvanceGameLogic ? 1 : 0,
                g_currentRa3PhaseArg
            );
        }
    }
}

extern "C" __declspec(noinline)
void __stdcall LogRa3Scheduler50ReadProbe(uint32_t siteId, uint32_t owner, uint32_t value) {
    RecordRa3Scheduler50RwProbe(siteId, false, owner, value, value);
}

extern "C" __declspec(noinline)
void __stdcall LogRa3Scheduler50WriteDeltaProbe(uint32_t siteId, uint32_t owner, uint32_t deltaValue) {
    uint32_t newValue = 0;
    if (owner && ReadU32Safe(reinterpret_cast<uint8_t*>(owner + 0x50), &newValue)) {
        RecordRa3Scheduler50RwProbe(siteId, true, owner, newValue - deltaValue, newValue);
    }
}

static void AppendAndResetRa3Scheduler50RwStats(char* out, size_t outSize, double scale) {
    if (!out || !outSize || !g_hookRa3Scheduler50RwProbe) {
        return;
    }

    AppendText(out, outSize, " sched50rw[");
    for (int i = 0; i < RA3_SCHED50_SITE_COUNT; ++i) {
        Ra3Scheduler50RwStats& s = g_ra3Scheduler50RwStats[i];
        LONG reads = InterlockedExchange(&s.reads, 0);
        LONG writes = InterlockedExchange(&s.writes, 0);
        LONG inPhase = InterlockedExchange(&s.inPhase1, 0);
        LONG allow = InterlockedExchange(&s.allowIntent, 0);
        LONG skip = InterlockedExchange(&s.skipIntent, 0);
        LONG outside = InterlockedExchange(&s.outsidePhase1, 0);
        LONG oldValue = InterlockedCompareExchange(&s.lastOld, 0, 0);
        LONG newValue = InterlockedCompareExchange(&s.lastNew, 0, 0);
        LONG readValue = InterlockedCompareExchange(&s.lastValue, 0, 0);

        if (i > 0) {
            AppendText(out, outSize, ";");
        }

        AppendText(
            out,
            outSize,
            "%s r=%.1f w=%.1f in=%.1f allow=%.1f skip=%.1f out=%.1f lastRead=%08X lastWrite=%08X->%08X",
            s.label,
            reads * scale,
            writes * scale,
            inPhase * scale,
            allow * scale,
            skip * scale,
            outside * scale,
            static_cast<unsigned>(readValue),
            static_cast<unsigned>(oldValue),
            static_cast<unsigned>(newValue)
        );
    }
    AppendText(out, outSize, "]");
}

static void AppendAndResetRa3InnerProbeStats(char* out, size_t outSize, double scale) {
    if (!out || !outSize || !g_hookRa3InnerTiming) {
        return;
    }

    AppendText(out, outSize, " inner[");
    for (int i = 0; i < RA3_INNER_COUNT; ++i) {
        Ra3InnerProbeStats& s = g_ra3InnerProbes[i];
        LONG hits = InterlockedExchange(&s.hits, 0);
        LONG inPhase = InterlockedExchange(&s.inPhase1, 0);
        LONG allow = InterlockedExchange(&s.allowIntent, 0);
        LONG skip = InterlockedExchange(&s.skipIntent, 0);
        LONG outside = InterlockedExchange(&s.outsidePhase1, 0);
        LONG changed = InterlockedExchange(&s.changed, 0);
        LONG owner = InterlockedCompareExchange(&s.lastOwner, 0, 0);
        LONG beforeValue = InterlockedCompareExchange(&s.lastBefore, 0, 0);
        LONG afterValue = InterlockedCompareExchange(&s.lastAfter, 0, 0);
        LONG deltaValue = InterlockedCompareExchange(&s.lastDelta, 0, 0);
        LONG phaseHits[7]{};
        for (int phase = 1; phase <= 6; ++phase) {
            phaseHits[phase] = InterlockedExchange(&s.phaseHits[phase], 0);
        }
        LONG group1Hits = InterlockedExchange(&s.group1Hits, 0);
        LONG group4Hits = InterlockedExchange(&s.group4Hits, 0);
        LONG otherPhaseHits = InterlockedExchange(&s.otherPhaseHits, 0);
        LONG lastPhase = InterlockedCompareExchange(&s.lastPhase, 0, 0);
        LONG lastFrameGroup = InterlockedCompareExchange(&s.lastFrameGroup, 0, 0);

        if (i > 0) {
            AppendText(out, outSize, ";");
        }

        AppendText(
            out,
            outSize,
            "%s=%.1f in=%.1f allow=%.1f skip=%.1f out=%.1f"
            " p1=%.1f p2=%.1f p3=%.1f p4=%.1f p5=%.1f p6=%.1f"
            " g1=%.1f g4=%.1f other=%.1f chg=%.1f"
            " lastPhase=%ld lastGroup=%ld lastOwner=%08X last=%08X->%08X d=%08X",
            s.label,
            hits * scale,
            inPhase * scale,
            allow * scale,
            skip * scale,
            outside * scale,
            phaseHits[1] * scale,
            phaseHits[2] * scale,
            phaseHits[3] * scale,
            phaseHits[4] * scale,
            phaseHits[5] * scale,
            phaseHits[6] * scale,
            group1Hits * scale,
            group4Hits * scale,
            otherPhaseHits * scale,
            changed * scale,
            lastPhase,
            lastFrameGroup,
            static_cast<unsigned>(owner),
            static_cast<unsigned>(beforeValue),
            static_cast<unsigned>(afterValue),
            static_cast<unsigned>(deltaValue)
        );

        char callerText[256]{};
        AppendAndResetTopBuckets(callerText, sizeof(callerText), " callers", s.callers, 8, true);
        AppendText(out, outSize, "%s", callerText);

        char phaseCallerText[160]{};
        AppendAndResetTopBuckets(
            phaseCallerText,
            sizeof(phaseCallerText),
            " phaseCallers",
            s.phaseCallers,
            4,
            true
        );
        AppendText(out, outSize, "%s", phaseCallerText);
    }
    AppendText(out, outSize, "]");
}

static void AppendAndResetRa3Phase1ChildCallProbeStats(char* out, size_t outSize, double scale) {
    if (!out || !outSize || !g_hookRa3Phase1ChildCallProbe) {
        return;
    }

    Ra3Phase1ChildCallProbeStats& s = g_ra3Phase1ChildCallProbe;
    LONG hits = InterlockedExchange(&s.hits, 0);
    LONG inPhase = InterlockedExchange(&s.inPhase1, 0);
    LONG allow = InterlockedExchange(&s.allowIntent, 0);
    LONG skip = InterlockedExchange(&s.skipIntent, 0);
    LONG outside = InterlockedExchange(&s.outsidePhase1, 0);
    LONG phaseHits[7]{};
    for (int phase = 1; phase <= 6; ++phase) {
        phaseHits[phase] = InterlockedExchange(&s.phaseHits[phase], 0);
    }
    LONG group1Hits = InterlockedExchange(&s.group1Hits, 0);
    LONG group4Hits = InterlockedExchange(&s.group4Hits, 0);
    LONG otherPhaseHits = InterlockedExchange(&s.otherPhaseHits, 0);
    LONG lastPhase = InterlockedCompareExchange(&s.lastPhase, 0, 0);
    LONG lastFrameGroup = InterlockedCompareExchange(&s.lastFrameGroup, 0, 0);

    AppendText(
        out,
        outSize,
        " phase1child[index=%d call=%08X target=%08X hits=%.1f in=%.1f allow=%.1f skip=%.1f out=%.1f"
        " p1=%.1f p2=%.1f p3=%.1f p4=%.1f p5=%.1f p6=%.1f"
        " g1=%.1f g4=%.1f other=%.1f lastPhase=%ld lastGroup=%ld",
        g_ra3Phase1ChildCallProbeIndex,
        static_cast<unsigned>(g_phase1ChildCallProbeSite),
        static_cast<unsigned>(g_phase1ChildCallProbeTarget),
        hits * scale,
        inPhase * scale,
        allow * scale,
        skip * scale,
        outside * scale,
        phaseHits[1] * scale,
        phaseHits[2] * scale,
        phaseHits[3] * scale,
        phaseHits[4] * scale,
        phaseHits[5] * scale,
        phaseHits[6] * scale,
        group1Hits * scale,
        group4Hits * scale,
        otherPhaseHits * scale,
        lastPhase,
        lastFrameGroup
    );

    char phaseCallerText[160]{};
    AppendAndResetTopBuckets(
        phaseCallerText,
        sizeof(phaseCallerText),
        " phaseCallers",
        s.phaseCallers,
        4,
        true
    );
    AppendText(out, outSize, "%s", phaseCallerText);
    AppendText(out, outSize, "]");
}

static void AppendAndResetRa3B67A0ProbeStats(char* out, size_t outSize, double scale) {
    if (!out || !outSize || !g_hookRa3B67A0Probe) {
        return;
    }

    Ra3B67A0ProbeStats& s = g_ra3B67A0Probe;
    LONG hits = InterlockedExchange(&s.hits, 0);
    LONG inPhase = InterlockedExchange(&s.inPhase1, 0);
    LONG allow = InterlockedExchange(&s.allowIntent, 0);
    LONG skip = InterlockedExchange(&s.skipIntent, 0);
    LONG outside = InterlockedExchange(&s.outsidePhase1, 0);
    LONG phaseHits[7]{};
    for (int phase = 1; phase <= 6; ++phase) {
        phaseHits[phase] = InterlockedExchange(&s.phaseHits[phase], 0);
    }
    LONG group1Hits = InterlockedExchange(&s.group1Hits, 0);
    LONG group4Hits = InterlockedExchange(&s.group4Hits, 0);
    LONG otherPhaseHits = InterlockedExchange(&s.otherPhaseHits, 0);
    LONG lastThis = InterlockedCompareExchange(&s.lastThis, 0, 0);
    LONG lastArg = InterlockedCompareExchange(&s.lastArg, 0, 0);
    LONG lastScheduler50 = InterlockedCompareExchange(&s.lastScheduler50, 0, 0);
    LONG lastFlags80 = InterlockedCompareExchange(&s.lastFlags80, 0, 0);
    LONG lastFlags88 = InterlockedCompareExchange(&s.lastFlags88, 0, 0);
    LONG lastTimer468 = InterlockedCompareExchange(&s.lastTimer468, 0, 0);
    LONG lastTimer46C = InterlockedCompareExchange(&s.lastTimer46C, 0, 0);

    AppendText(
        out,
        outSize,
        " b67a0[hits=%.1f in=%.1f allow=%.1f skip=%.1f out=%.1f"
        " p1=%.1f p2=%.1f p3=%.1f p4=%.1f p5=%.1f p6=%.1f"
        " g1=%.1f g4=%.1f other=%.1f lastThis=%08X arg=%08X sched50=%08X flags80=%08X flags88=%08X t468=%08X t46c=%08X",
        hits * scale,
        inPhase * scale,
        allow * scale,
        skip * scale,
        outside * scale,
        phaseHits[1] * scale,
        phaseHits[2] * scale,
        phaseHits[3] * scale,
        phaseHits[4] * scale,
        phaseHits[5] * scale,
        phaseHits[6] * scale,
        group1Hits * scale,
        group4Hits * scale,
        otherPhaseHits * scale,
        static_cast<unsigned>(lastThis),
        static_cast<unsigned>(lastArg),
        static_cast<unsigned>(lastScheduler50),
        static_cast<unsigned>(lastFlags80),
        static_cast<unsigned>(lastFlags88),
        static_cast<unsigned>(lastTimer468),
        static_cast<unsigned>(lastTimer46C)
    );

    char phaseCallerText[160]{};
    AppendAndResetTopBuckets(
        phaseCallerText,
        sizeof(phaseCallerText),
        " phaseCallers",
        s.phaseCallers,
        4,
        true
    );
    AppendText(out, outSize, "%s", phaseCallerText);

    char objectText[256]{};
    AppendAndResetTopBuckets(objectText, sizeof(objectText), " objects", s.objects, 8, true);
    AppendText(out, outSize, "%s", objectText);

    if (g_hookRa3B67A0Subcalls) {
        AppendText(out, outSize, " subcalls[");
        for (int i = 0; i < RA3_B67_SUBCALL_COUNT; ++i) {
            Ra3B67A0SubcallStats& sub = g_ra3B67A0Subcalls[i];
            LONG subHits = InterlockedExchange(&sub.hits, 0);
            LONG subIn = InterlockedExchange(&sub.inPhase1, 0);
            LONG subAllow = InterlockedExchange(&sub.allowIntent, 0);
            LONG subSkip = InterlockedExchange(&sub.skipIntent, 0);
            LONG subOut = InterlockedExchange(&sub.outsidePhase1, 0);
            LONG subP1 = InterlockedExchange(&sub.phaseHits[1], 0);
            for (int phase = 2; phase <= 6; ++phase) {
                InterlockedExchange(&sub.phaseHits[phase], 0);
            }
            InterlockedExchange(&sub.group1Hits, 0);
            InterlockedExchange(&sub.group4Hits, 0);
            InterlockedExchange(&sub.otherPhaseHits, 0);
            LONG subThis = InterlockedCompareExchange(&sub.lastThis, 0, 0);
            LONG subArg = InterlockedCompareExchange(&sub.lastArg, 0, 0);
            if (i > 0) {
                AppendText(out, outSize, ";");
            }
            AppendText(
                out,
                outSize,
                "%s@%08X->%08X=%.1f in=%.1f allow=%.1f skip=%.1f out=%.1f p1=%.1f lastThis=%08X arg=%08X",
                sub.label,
                static_cast<unsigned>(sub.callVA),
                static_cast<unsigned>(sub.targetVA),
                subHits * scale,
                subIn * scale,
                subAllow * scale,
                subSkip * scale,
                subOut * scale,
                subP1 * scale,
                static_cast<unsigned>(subThis),
                static_cast<unsigned>(subArg)
            );
            char subObjectText[160]{};
            AppendAndResetTopBuckets(subObjectText, sizeof(subObjectText), " objects", sub.objects, 4, true);
            AppendText(out, outSize, "%s", subObjectText);
        }
        AppendText(out, outSize, "]");
    }

    AppendText(out, outSize, "]");
}

static void AppendAndResetRa3PendingTimedActionStats(char* out, size_t outSize, double scale) {
    if (!out || !outSize || !g_hookRa3PendingTimedAction) {
        return;
    }

    Ra3PendingTimedActionStats& s = g_ra3PendingTimedAction;
    LONG hits = InterlockedExchange(&s.hits, 0);
    LONG nonEmpty = InterlockedExchange(&s.nonEmptyObjects, 0);
    LONG decremented = InterlockedExchange(&s.nodesDecremented, 0);
    LONG expired = InterlockedExchange(&s.expiredNodes, 0);
    LONG callbacks = InterlockedExchange(&s.handlerCallbacks, 0);
    LONG applyPayload = InterlockedExchange(&s.call0079B840, 0);
    LONG visualRefresh = InterlockedExchange(&s.visualRefreshCalls, 0);
    LONG modeSet = InterlockedExchange(&s.modeBit0Set, 0);
    LONG modeClear = InterlockedExchange(&s.modeBit0Clear, 0);
    LONG inPhase = InterlockedExchange(&s.inPhase1, 0);
    LONG allow = InterlockedExchange(&s.allowIntent, 0);
    LONG skip = InterlockedExchange(&s.skipIntent, 0);
    LONG outside = InterlockedExchange(&s.outsidePhase1, 0);
    LONG phaseHits[7]{};
    for (int phase = 1; phase <= 6; ++phase) {
        phaseHits[phase] = InterlockedExchange(&s.phaseHits[phase], 0);
    }
    LONG group1Hits = InterlockedExchange(&s.group1Hits, 0);
    LONG group4Hits = InterlockedExchange(&s.group4Hits, 0);
    LONG otherPhaseHits = InterlockedExchange(&s.otherPhaseHits, 0);
    LONG lastOwner = InterlockedCompareExchange(&s.lastOwner, 0, 0);
    LONG lastNode = InterlockedCompareExchange(&s.lastNode, 0, 0);
    LONG lastPayload = InterlockedCompareExchange(&s.lastPayload, 0, 0);
    LONG lastHandler = InterlockedCompareExchange(&s.lastHandler, 0, 0);
    LONG lastCallbackTarget = InterlockedCompareExchange(&s.lastCallbackTarget, 0, 0);
    LONG lastAttachedSource = InterlockedCompareExchange(&s.lastAttachedSource, 0, 0);
    LONG lastFlags471 = InterlockedCompareExchange(&s.lastFlags471, 0, 0);
    LONG lastPayloadType = InterlockedCompareExchange(&s.lastPayloadType, 0, 0);

    AppendText(
        out,
        outSize,
        " pta[hits=%.1f nonEmpty=%.1f nodes=%.1f expired=%.1f callbacks=%.1f apply0079B840=%.1f visualRefresh=%.1f mode0=%.1f mode1=%.1f"
        " in=%.1f allow=%.1f skip=%.1f out=%.1f p1=%.1f p2=%.1f p3=%.1f p4=%.1f p5=%.1f p6=%.1f g1=%.1f g4=%.1f other=%.1f"
        " lastOwner=%08X node=%08X payload=%08X payloadType=%08X handler=%08X cbTarget=%08X attached=%08X flags471=%02X",
        hits * scale,
        nonEmpty * scale,
        decremented * scale,
        expired * scale,
        callbacks * scale,
        applyPayload * scale,
        visualRefresh * scale,
        modeClear * scale,
        modeSet * scale,
        inPhase * scale,
        allow * scale,
        skip * scale,
        outside * scale,
        phaseHits[1] * scale,
        phaseHits[2] * scale,
        phaseHits[3] * scale,
        phaseHits[4] * scale,
        phaseHits[5] * scale,
        phaseHits[6] * scale,
        group1Hits * scale,
        group4Hits * scale,
        otherPhaseHits * scale,
        static_cast<unsigned>(lastOwner),
        static_cast<unsigned>(lastNode),
        static_cast<unsigned>(lastPayload),
        static_cast<unsigned>(lastPayloadType),
        static_cast<unsigned>(lastHandler),
        static_cast<unsigned>(lastCallbackTarget),
        static_cast<unsigned>(lastAttachedSource),
        static_cast<unsigned>(lastFlags471 & 0xFF)
    );

    char ownerText[192]{};
    AppendAndResetTopBuckets(ownerText, sizeof(ownerText), " owners", s.owners, 8, true);
    AppendText(out, outSize, "%s", ownerText);

    char payloadText[192]{};
    AppendAndResetTopBuckets(payloadText, sizeof(payloadText), " payloadTypes", s.payloadTypes, 8, true);
    AppendText(out, outSize, "%s", payloadText);

    char handlerText[192]{};
    AppendAndResetTopBuckets(handlerText, sizeof(handlerText), " handlerTargets", s.handlerTargets, 8, true);
    AppendText(out, outSize, "%s", handlerText);

    AppendText(out, outSize, "]");
}

static void LogRa3RuntimeFlagFrequencyChange(
    const char* source,
    uint32_t subobjectPtr,
    uint32_t drawablePtr,
    uint32_t beforeFlags,
    uint32_t afterFlags,
    uintptr_t caller
) {
    if (!g_logRa3UpdateFrequency || !g_hookRa3RuntimeDrawableFlags || beforeFlags == afterFlags) {
        return;
    }

    LONG slot = InterlockedDecrement(&g_ra3RuntimeFlagChangeLogBudget);
    if (slot < 0) {
        return;
    }

    bool constructionActive = drawablePtr ? LiveObjectHasConstructionActive(drawablePtr) : false;
    Log(
        "ra3freq-flag-change source=%s object=%08X drawable=%08X caller=%08X old=%08X new=%08X changed=%08X constructionActive=%d",
        source,
        subobjectPtr,
        drawablePtr,
        static_cast<unsigned>(caller),
        beforeFlags,
        afterFlags,
        beforeFlags ^ afterFlags,
        constructionActive ? 1 : 0
    );
}

static void AppendAndResetRa3DurationConversionStats(char* out, size_t outSize, double scale) {
    if (!g_hookRa3DurationConversionProbe) return;
    auto& s = g_ra3DurationConversion;
    LONG hits = InterlockedExchange(&s.hits, 0);
    LONG scalarMin = InterlockedExchange(&s.scalarMinOrder, -1);
    LONG scalarMax = InterlockedExchange(&s.scalarMaxOrder, 0);
    LONG globalMin = InterlockedExchange(&s.globalMinOrder, -1);
    LONG globalMax = InterlockedExchange(&s.globalMaxOrder, 0);
    LONG templateMin = InterlockedExchange(&s.templateMinOrder, -1);
    LONG templateMax = InterlockedExchange(&s.templateMaxOrder, 0);
    LONG delayMin = InterlockedExchange(&s.delayMin, (std::numeric_limits<LONG>::max)());
    LONG delayMax = InterlockedExchange(&s.delayMax, (std::numeric_limits<LONG>::min)());
    uint32_t templateBits = static_cast<uint32_t>(InterlockedCompareExchange(&s.lastTemplateBits, 0, 0));
    uint32_t scalarBits = static_cast<uint32_t>(InterlockedCompareExchange(&s.lastScalarBits, 0, 0));
    uint32_t globalBits = static_cast<uint32_t>(InterlockedCompareExchange(&s.lastGlobalBits, 0, 0));
    float templateValue = 0.0f, scalarValue = 0.0f, globalValue = 0.0f;
    memcpy(&templateValue, &templateBits, 4);
    memcpy(&scalarValue, &scalarBits, 4);
    memcpy(&globalValue, &globalBits, 4);
    AppendText(out, outSize,
        " conv005111D8[calls=%.1f scalarMin=%g scalarMax=%g globalMin=%g globalMax=%g templateMin=%g templateMax=%g delayMin=%ld delayMax=%ld"
        " lastScalar=%g lastGlobal=%g lastTemplate=%g reconstructedProduct=%g lastDelay=%ld callerFrame=%ld phase=%ld",
        hits * scale,
        hits ? FloatFromOrderedBits(static_cast<uint32_t>(scalarMin)) : 0.0f,
        hits ? FloatFromOrderedBits(static_cast<uint32_t>(scalarMax)) : 0.0f,
        hits ? FloatFromOrderedBits(static_cast<uint32_t>(globalMin)) : 0.0f,
        hits ? FloatFromOrderedBits(static_cast<uint32_t>(globalMax)) : 0.0f,
        hits ? FloatFromOrderedBits(static_cast<uint32_t>(templateMin)) : 0.0f,
        hits ? FloatFromOrderedBits(static_cast<uint32_t>(templateMax)) : 0.0f,
        hits ? delayMin : 0, hits ? delayMax : 0,
        scalarValue, globalValue, templateValue,
        scalarValue * globalValue * templateValue,
        InterlockedCompareExchange(&s.lastDelay, 0, 0),
        InterlockedCompareExchange(&s.lastFrame, 0, 0),
        InterlockedCompareExchange(&s.lastPhase, 0, 0));
    AppendAndResetTopBuckets(out, outSize, " scalarBits", s.scalarBits, 8, true);
    AppendAndResetTopBuckets(out, outSize, " globalBits", s.globalBits, 8, true);
    AppendAndResetTopBuckets(out, outSize, " templateBits", s.templateBits, 8, true);
    AppendAndResetTopBuckets(out, outSize, " delays", s.delays, 16, true);
    AppendAndResetTopBuckets(out, outSize, " callers", s.callers, 8, true);
    AppendText(out, outSize, " overflow=%ld/%ld/%ld/%ld/%ld",
        InterlockedExchange(&s.scalarOverflow, 0),
        InterlockedExchange(&s.globalOverflow, 0),
        InterlockedExchange(&s.templateOverflow, 0),
        InterlockedExchange(&s.delayOverflow, 0),
        InterlockedExchange(&s.callerOverflow, 0));
    AppendText(out, outSize, "]");
}

#include "ra3_virtual_task_probe.inl"
#include "ra3_laser_freshness_probe.inl"

static void LogRa3UpdateFrequencyIfDue(bool force) {
    if (!g_logRa3UpdateFrequency) {
        return;
    }

    DWORD now = GetTickCount();
    DWORD interval = static_cast<DWORD>(g_logRa3UpdateFrequencyIntervalMs);
    if (!force && g_lastRa3UpdateFrequencyLogTick != 0 &&
        now - g_lastRa3UpdateFrequencyLogTick < interval) {
        return;
    }

    DWORD elapsed = g_lastRa3UpdateFrequencyLogTick
        ? now - g_lastRa3UpdateFrequencyLogTick
        : interval;
    if (elapsed < 1) {
        elapsed = 1;
    }
    g_lastRa3UpdateFrequencyLogTick = now;
    LogRa3VirtualTaskWindow(now);
    LogLaserFreshness(now);
    InterlockedExchange(&g_ra3RuntimeFlagChangeLogBudget, 12);

    LONG present = InterlockedExchange(&g_ra3PresentFrequencyCount, 0);
    LONG scheduler = InterlockedExchange(&g_ra3SchedulerFrameFrequencyCount, 0);
    LONG phase = InterlockedExchange(&g_ra3PhaseUpdateFrequencyCount, 0);
    LONG drawable = InterlockedExchange(&g_ra3DrawablePassFrequencyCount, 0);
    LONG dirty = InterlockedExchange(&g_ra3ObjectDirtyFrequencyCount, 0);
    LONG flagSet = InterlockedExchange(&g_ra3RuntimeFlagSetFrequencyCount, 0);
    LONG flagClear = InterlockedExchange(&g_ra3RuntimeFlagClearFrequencyCount, 0);
    LONG liveOne = InterlockedExchange(&g_ra3LiveConditionSetOneFrequencyCount, 0);
    LONG liveMask = InterlockedExchange(&g_ra3LiveConditionSetMaskFrequencyCount, 0);
    LONG phase1Original = InterlockedExchange(&g_phase1OriginalCallCount, 0);
    LONG phase1Allow = InterlockedExchange(&g_phase1AllowCount, 0);
    LONG phase1SkipIntent = InterlockedExchange(&g_phase1SkipIntentCount, 0);
    LONG phase1CadenceIndex = InterlockedCompareExchange(&g_phase1CadenceIndex, 0, 0);
    LONG rollbackAttempts = InterlockedExchange(&g_scheduler50RollbackAttemptCount, 0);
    LONG rollbackRestores = InterlockedExchange(&g_scheduler50RollbackRestoreCount, 0);
    LONG rollbackSkips = InterlockedExchange(&g_scheduler50RollbackSkipCount, 0);
    LONG rollbackNotSkipIntent = InterlockedExchange(&g_scheduler50RollbackSkipNotSkipIntentCount, 0);
    LONG rollbackBeforeZero = InterlockedExchange(&g_scheduler50RollbackSkipBeforeZeroCount, 0);
    LONG rollbackDeltaNotOne = InterlockedExchange(&g_scheduler50RollbackSkipDeltaNotOneCount, 0);
    LONG rollbackReadAfterFail = InterlockedExchange(&g_scheduler50RollbackSkipReadAfterFailCount, 0);
    LONG rollbackWriteFail = InterlockedExchange(&g_scheduler50RollbackSkipWriteFailCount, 0);

    double scale = 1000.0 / static_cast<double>(elapsed);
    if (g_uprisingTimingObserverRequested && g_uprisingEngineIdentityVerified) {
        LARGE_INTEGER qpcNow{};
        LARGE_INTEGER qpcFrequency = g_qpcFrequency;
        if (qpcFrequency.QuadPart <= 0) {
            QueryPerformanceFrequency(&qpcFrequency);
            g_qpcFrequency = qpcFrequency;
        }
        QueryPerformanceCounter(&qpcNow);

        uint32_t schedulerObject = 0;
        uint32_t logicalFrame = 0;
        const bool schedulerPointerValid = ReadU32Safe(VA(g_addr.schedulerObjectGlobal), &schedulerObject) && schedulerObject != 0;
        const bool logicalFrameValid = schedulerPointerValid &&
            ReadU32Safe(reinterpret_cast<uint8_t*>(schedulerObject + 0x50), &logicalFrame);
        uint32_t schedulerGate15c = 0, schedulerGateA8 = 0, schedulerGate2a = 0;
        const bool schedulerGate15cValid = schedulerPointerValid &&
            ReadU32Safe(reinterpret_cast<uint8_t*>(schedulerObject + 0x15c), &schedulerGate15c);
        const bool schedulerGateA8Valid = schedulerPointerValid &&
            ReadU32Safe(reinterpret_cast<uint8_t*>(schedulerObject + 0xa8), &schedulerGateA8);
        const bool schedulerGate2aValid = schedulerPointerValid &&
            ReadU32Safe(reinterpret_cast<uint8_t*>(schedulerObject + 0x2a), &schedulerGate2a);
        uint32_t engineStateObject = 0, engineStateRaw = 0;
        const bool engineStatePointerValid = ReadU32Safe(VA(0x00CFFF70), &engineStateObject) && engineStateObject != 0;
        const bool engineStateValid = engineStatePointerValid &&
            ReadU32Safe(reinterpret_cast<uint8_t*>(engineStateObject + 0x1b60), &engineStateRaw);

        double qpcElapsedSeconds = 0.0;
        bool qpcElapsedValid = false;
        if (g_uprisingObserverLastQpc > 0 && qpcNow.QuadPart > g_uprisingObserverLastQpc && qpcFrequency.QuadPart > 0) {
            qpcElapsedSeconds = static_cast<double>(qpcNow.QuadPart - g_uprisingObserverLastQpc) /
                static_cast<double>(qpcFrequency.QuadPart);
            qpcElapsedValid = qpcElapsedSeconds > 0.0;
        }

        uint32_t frameDelta = 0;
        bool frameDeltaValid = logicalFrameValid && g_uprisingObserverLastFrameValid && qpcElapsedValid;
        if (frameDeltaValid) {
            frameDelta = logicalFrame - g_uprisingObserverLastFrame;
        }

        LONG presentSuccess = InterlockedExchange(&g_uprisingPresentSuccessCount, 0);
        LONG presentAttempts = InterlockedExchange(&g_uprisingPresentAttemptCount, 0);
        LONG presentFailures = InterlockedExchange(&g_uprisingPresentFailureCount, 0);
        LONG presentDeviceAttempts = InterlockedExchange(&g_uprisingPresentDeviceAttemptCount, 0);
        LONG presentSwapChainAttempts = InterlockedExchange(&g_uprisingPresentSwapChainAttemptCount, 0);
        LONG presentDeviceExBaseAttempts = InterlockedExchange(&g_uprisingPresentDeviceExBaseAttemptCount, 0);
        LONG presentExAttempts = InterlockedExchange(&g_uprisingPresentExAttemptCount, 0);
        LONG endSceneCalls = InterlockedExchange(&g_uprisingEndSceneCount, 0);
        LONG presentLastFailureHr = InterlockedCompareExchange(&g_uprisingPresentLastFailureHr, 0, 0);
        LONG endScenePresentSlotTarget = InterlockedCompareExchange(&g_uprisingEndScenePresentSlotTarget, 0, 0);
        LONG endScenePresentSlotIsHook = InterlockedCompareExchange(&g_uprisingEndScenePresentSlotIsHook, 0, 0);
        LONG taskCompare = InterlockedExchange(&g_uprisingTaskCompareCount, 0);
        LONG taskSchedule = InterlockedExchange(&g_uprisingTaskScheduleCount, 0);
        LONG frameWrites = InterlockedExchange(&g_uprisingFrameWriterCount, 0);
        LONG phase1Calls = InterlockedExchange(&g_uprisingPhase1CallCount, 0);
        double schedulerHz = 0.0, phaseHz = 0.0, phase1Hz = 0.0, frameHz = 0.0;
        double writerHz = 0.0, compareHz = 0.0, scheduleHz = 0.0, presentHz = 0.0, presentAttemptHz = 0.0;
        double endSceneHz = 0.0;
        if (qpcElapsedValid) {
            const uint64_t elapsedQpc = static_cast<uint64_t>(qpcNow.QuadPart - g_uprisingObserverLastQpc);
            const uint64_t qpcFrequencyValue = static_cast<uint64_t>(qpcFrequency.QuadPart);
            uprising_timing::RateHz(static_cast<uint64_t>(scheduler), elapsedQpc, qpcFrequencyValue, &schedulerHz);
            uprising_timing::RateHz(static_cast<uint64_t>(phase), elapsedQpc, qpcFrequencyValue, &phaseHz);
            uprising_timing::RateHz(static_cast<uint64_t>(phase1Calls), elapsedQpc, qpcFrequencyValue, &phase1Hz);
            uprising_timing::RateHz(static_cast<uint64_t>(frameWrites), elapsedQpc, qpcFrequencyValue, &writerHz);
            uprising_timing::RateHz(static_cast<uint64_t>(taskCompare), elapsedQpc, qpcFrequencyValue, &compareHz);
            uprising_timing::RateHz(static_cast<uint64_t>(taskSchedule), elapsedQpc, qpcFrequencyValue, &scheduleHz);
            uprising_timing::RateHz(static_cast<uint64_t>(presentSuccess), elapsedQpc, qpcFrequencyValue, &presentHz);
            uprising_timing::RateHz(static_cast<uint64_t>(presentAttempts), elapsedQpc, qpcFrequencyValue, &presentAttemptHz);
            uprising_timing::RateHz(static_cast<uint64_t>(endSceneCalls), elapsedQpc, qpcFrequencyValue, &endSceneHz);
            if (frameDeltaValid) {
                uprising_timing::RateHz(static_cast<uint64_t>(frameDelta), elapsedQpc, qpcFrequencyValue, &frameHz);
            }
        }

        LONG phaseArgs[8]{};
        for (int i = 0; i < 8; ++i) {
            phaseArgs[i] = InterlockedExchange(&g_uprisingPhaseArgCounts[i], 0);
        }
        char phaseSequence[129]{};
        LONG phaseSequenceCount = InterlockedCompareExchange(&g_uprisingPhaseSequenceCount, 0, 0);
        LONG phaseSequenceStart = phaseSequenceCount > 128 ? phaseSequenceCount - 128 : 0;
        size_t phaseSequenceLength = static_cast<size_t>(phaseSequenceCount - phaseSequenceStart);
        for (size_t i = 0; i < phaseSequenceLength; ++i) {
            LONG sequenceIndex = phaseSequenceStart + static_cast<LONG>(i);
            LONG phaseValue = InterlockedCompareExchange(&g_uprisingPhaseSequence[sequenceIndex % 128], 0, 0);
            phaseSequence[i] = (phaseValue >= 0 && phaseValue <= 7) ? static_cast<char>('0' + phaseValue) : '?';
        }
        phaseSequence[phaseSequenceLength] = '\0';

        char schedulerGroups[1024]{};
        size_t schedulerGroupsLength = 0;
        LONG newestTraceCallId = InterlockedCompareExchange(&g_uprisingSchedulerTraceCallId, 0, 0);
        LONG lastReportedTraceCallId = InterlockedCompareExchange(&g_uprisingLastReportedSchedulerTraceCallId, 0, 0);
        LONG firstTraceCallId = (newestTraceCallId - lastReportedTraceCallId > kUprisingSchedulerTraceSlots)
            ? newestTraceCallId - kUprisingSchedulerTraceSlots + 1
            : lastReportedTraceCallId + 1;
        for (LONG callId = firstTraceCallId; callId <= newestTraceCallId; ++callId) {
            LONG traceIndex = (callId - 1) % kUprisingSchedulerTraceSlots;
            UprisingSchedulerTraceRecord& record = g_uprisingSchedulerTrace[traceIndex];
            if (InterlockedCompareExchange(&record.callId, 0, 0) != callId ||
                InterlockedCompareExchange(&record.complete, 0, 0) == 0) {
                continue;
            }
            LONG inputPhase = InterlockedCompareExchange(&record.inputPhase, 0, 0);
            LONG phaseCount = InterlockedCompareExchange(&record.phaseCount, 0, 0);
            uint32_t packedPhases = static_cast<uint32_t>(InterlockedCompareExchange(&record.packedPhases, 0, 0));
            char phases[12]{};
            size_t phaseTextLength = 0;
            for (LONG phaseIndex = 0; phaseIndex < phaseCount && phaseIndex < 8; ++phaseIndex) {
                uint32_t phaseValue = (packedPhases >> (phaseIndex * 4)) & 0x0Fu;
                if (phaseTextLength < sizeof(phases) - 1) {
                    phases[phaseTextLength++] = (phaseValue <= 7) ? static_cast<char>('0' + phaseValue) : '?';
                }
            }
            phases[phaseTextLength] = '\0';
            int written = _snprintf_s(schedulerGroups + schedulerGroupsLength,
                                      sizeof(schedulerGroups) - schedulerGroupsLength,
                                      _TRUNCATE, "%s%ld:%ld>%s", schedulerGroupsLength ? "," : "",
                                      callId, inputPhase, phases);
            if (written < 0 || static_cast<size_t>(written) >= sizeof(schedulerGroups) - schedulerGroupsLength) {
                schedulerGroupsLength = sizeof(schedulerGroups) - 1;
                break;
            }
            schedulerGroupsLength += static_cast<size_t>(written);
        }
        if (schedulerGroupsLength == 0) {
            schedulerGroups[0] = '-';
            schedulerGroups[1] = '\0';
        }
        InterlockedExchange(&g_uprisingLastReportedSchedulerTraceCallId, newestTraceCallId);
        const char* frameState = !frameDeltaValid ? "INVALID" : (frameDelta == 0 ? "STATIONARY" : "ADVANCED");

        Log("UPRISING timing observer window qpcSeconds=%s%.4f identity=SHA256:%s hooks=%s schedulerCalls=%.2f/s phaseCalls=%.2f/s phase1Calls=%.2f/s phaseArgs[0..7]=%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld phaseSeqLast128=%s schedulerGroups=%s frameState=%s frameFrom=%s%08X frameTo=%s%08X frameDelta=%s%lu logicalFrameRate=%s%.2f/s frameWriterSites=%.2f/s taskEligibilityReads=%.2f/s taskRescheduleReads=%.2f/s presentAttempts=%.2f/s presentSuccess=%.2f/s presentFailures=%.2f/s presentRoutes(device=%ld swapChain=%ld deviceExPresent=%ld presentEx=%ld) endSceneCalls=%.2f/s devicePresentSlotAtEndScene=0x%08lX devicePresentHookAtEndScene=%ld lastPresentFailureHr=0x%08lX presentExQueryHr=0x%08lX presentExHook=%ld presentExSharesBaseVtable=%ld presentedFrames=UNVERIFIED schedulerPtr=%s%08X schedulerGate15c=%s%08X schedulerGateA8=%s%02X schedulerGate2a=%s%02X engineStateRaw=%s%08X",
            qpcElapsedValid ? "" : "invalid/",
            qpcElapsedSeconds,
            "B1DA83EFD229570BAB9DE3A14E48B2D1E6128E302BD52384858FA8A413AE330B",
            g_uprisingObserverInstallOk ? "INSTALLED" : "PARTIAL_OR_FAILED",
            schedulerHz,
            phaseHz,
            phase1Hz,
            phaseArgs[0], phaseArgs[1], phaseArgs[2], phaseArgs[3],
            phaseArgs[4], phaseArgs[5], phaseArgs[6], phaseArgs[7],
            phaseSequence,
            schedulerGroups,
            frameState,
            frameDeltaValid ? "" : "invalid/",
            static_cast<unsigned>(g_uprisingObserverLastFrame),
            logicalFrameValid ? "" : "invalid/",
            static_cast<unsigned>(logicalFrame),
            frameDeltaValid ? "" : "invalid/",
            static_cast<unsigned long>(frameDelta),
            frameDeltaValid ? "" : "invalid/",
            frameHz,
            writerHz,
            compareHz,
            scheduleHz,
            presentAttemptHz,
            presentHz,
            qpcElapsedValid ? static_cast<double>(presentFailures) / qpcElapsedSeconds : 0.0,
            presentDeviceAttempts,
            presentSwapChainAttempts,
            presentDeviceExBaseAttempts,
            presentExAttempts,
            endSceneHz,
            static_cast<unsigned long>(endScenePresentSlotTarget),
            endScenePresentSlotIsHook,
            static_cast<unsigned long>(presentLastFailureHr),
            static_cast<unsigned long>(InterlockedCompareExchange(&g_uprisingPresentExQueryResult, 0, 0)),
            InterlockedCompareExchange(&g_uprisingPresentExHookInstalled, 0, 0),
            InterlockedCompareExchange(&g_uprisingPresentExSharesBaseVtable, 0, 0),
            schedulerPointerValid ? "" : "invalid/",
            static_cast<unsigned>(schedulerObject),
            schedulerGate15cValid ? "" : "invalid/",
            static_cast<unsigned>(schedulerGate15c),
            schedulerGateA8Valid ? "" : "invalid/",
            static_cast<unsigned>(schedulerGateA8 & 0xff),
            schedulerGate2aValid ? "" : "invalid/",
            static_cast<unsigned>(schedulerGate2a & 0xff),
            engineStateValid ? "" : "invalid/",
            static_cast<unsigned>(engineStateRaw));

        g_uprisingObserverLastQpc = qpcNow.QuadPart;
        if (logicalFrameValid) {
            g_uprisingObserverLastFrame = logicalFrame;
            g_uprisingObserverLastFrameValid = 1;
        } else {
            g_uprisingObserverLastFrameValid = 0;
        }
    }

    char buckets[16384]{};
    AppendAndResetTopBuckets(buckets, sizeof(buckets), "schedulerFrames", g_ra3SchedulerFrameBuckets, 16, false);
    AppendAndResetTopBuckets(buckets, sizeof(buckets), "schedulerCallers", g_ra3SchedulerCallerBuckets, 16, true);
    AppendAndResetTopBuckets(buckets, sizeof(buckets), "phaseArgs", g_ra3PhaseBuckets, 8, false);
    AppendAndResetTopBuckets(buckets, sizeof(buckets), "phaseCallers", g_ra3PhaseCallerBuckets, 16, true);
    AppendAndResetTopBuckets(buckets, sizeof(buckets), "dirtyCallers", g_ra3ObjectDirtyCallerBuckets, 16, true);
    AppendAndResetTopBuckets(buckets, sizeof(buckets), "flagCallers", g_ra3RuntimeFlagCallerBuckets, 16, true);
    AppendAndResetTopBuckets(buckets, sizeof(buckets), "liveCallers", g_ra3LiveConditionCallerBuckets, 16, true);
    AppendAndResetRa3ClockFieldStats(buckets, sizeof(buckets), scale);
    AppendAndResetRa3Scheduler50RwStats(buckets, sizeof(buckets), scale);
    AppendAndResetRa3InnerProbeStats(buckets, sizeof(buckets), scale);
    AppendAndResetRa3Phase1ChildCallProbeStats(buckets, sizeof(buckets), scale);
    AppendAndResetRa3B67A0ProbeStats(buckets, sizeof(buckets), scale);
    AppendAndResetRa3PendingTimedActionStats(buckets, sizeof(buckets), scale);
    AppendAndResetRa3DurationConversionStats(buckets, sizeof(buckets), scale);

    Log(
        "ra3freq elapsedMs=%lu present=%.1f scheduler006482E0=%.1f phase005274C0=%.1f drawable00648540=%.1f dirty00733CF0=%.1f flagSet007416E0=%.1f flagClear00741800=%.1f liveSet00733D90=%.1f liveMask00733E20=%.1f phase1Original=%.1f phase1AllowIntent=%.1f phase1SkipIntent=%.1f phase1CadenceIndex=%ld scheduler50Rollback[attempts=%.1f restores=%.1f skips=%.1f notSkip=%.1f beforeZero=%.1f deltaNot1=%.1f readFail=%.1f writeFail=%.1f] hooks[scheduler=%d phase=%d drawable=%d dirty=%d flags=%d live=%d clock=%d sched50rw=%d inner=%d phaseTrace=%d]%s",
        static_cast<unsigned long>(elapsed),
        present * scale,
        scheduler * scale,
        phase * scale,
        drawable * scale,
        dirty * scale,
        flagSet * scale,
        flagClear * scale,
        liveOne * scale,
        liveMask * scale,
        phase1Original * scale,
        phase1Allow * scale,
        phase1SkipIntent * scale,
        phase1CadenceIndex,
        rollbackAttempts * scale,
        rollbackRestores * scale,
        rollbackSkips * scale,
        rollbackNotSkipIntent * scale,
        rollbackBeforeZero * scale,
        rollbackDeltaNotOne * scale,
        rollbackReadAfterFail * scale,
        rollbackWriteFail * scale,
        g_hookRa3SchedulerFrame,
        g_hookRa3PhaseUpdate,
        g_hookRa3DrawablePass,
        g_hookRa3ObjectDirty,
        g_hookRa3RuntimeDrawableFlags,
        g_hookRa3LiveConditionSetters,
        g_hookRa3PhaseScopeClockProbe,
        g_hookRa3Scheduler50RwProbe,
        g_hookRa3InnerTiming,
        g_logRa3SchedulerPhaseTrace,
        buckets
    );
}

static int NormalizeFpsPreset(int value) {
#ifdef RA3FPS_D3DX9_29_PROXY
    if (value == 120 || value == 144) {
        return 60;
    }
#endif
    if (value == 30 || value == 60 || value == 120 || value == 144) {
        return value;
    }
    return 60;
}

static int ParseDiagnostic120Mode() {
    char mode[64]{};
    IniString("diagnostic_120_mode", "raw", mode, sizeof(mode));

    if (_stricmp(mode, "raw") == 0) {
        return MODE_120_RAW;
    }
    if (_stricmp(mode, "scaled_entry") == 0) {
        return MODE_120_SCALED_ENTRY;
    }
    if (_stricmp(mode, "split_plus_culling") == 0) {
        return MODE_120_SPLIT_PLUS_CULLING;
    }
    if (_stricmp(mode, "cadence_scheduler") == 0) {
        return MODE_120_CADENCE_SCHEDULER;
    }
    if (_stricmp(mode, "phase1_cadence") == 0 || _stricmp(mode, "logic_cadence") == 0) {
        return MODE_120_PHASE1_CADENCE;
    }
    if (_stricmp(mode, "phase1_clock_gate") == 0 || _stricmp(mode, "clock_gate") == 0) {
        return MODE_120_PHASE1_CLOCK_GATE;
    }
    return MODE_120_RAW;
}

static int MessageBoxFpsChoice(int fallback) {
#ifdef RA3FPS_D3DX9_29_PROXY
    int result = MessageBoxA(
        nullptr,
        "Choose FPS preset for this SAGE Overdrive launch:\n\n"
        "Yes = 60 FPS\n"
        "No = 30 FPS\n"
        "Cancel = INI fallback, with 120/144 mapped to 60",
        "SAGE Overdrive",
        MB_ICONQUESTION | MB_YESNOCANCEL | MB_TOPMOST | MB_SETFOREGROUND
    );
#else
    int result = MessageBoxA(
        nullptr,
        "Choose FPS preset for this SAGE Overdrive launch:\n\n"
        "Yes = 60 FPS\n"
        "No = 30 FPS\n"
        "Cancel = INI fallback, including 120/144 experimental",
        "SAGE Overdrive",
        MB_ICONQUESTION | MB_YESNOCANCEL | MB_TOPMOST | MB_SETFOREGROUND
    );
#endif

    if (result == IDYES) {
        return 60;
    }
    if (result == IDNO) {
        return 30;
    }
    if (result == IDCANCEL) {
        return fallback;
    }
    return fallback;
}

static void QuoteArg(const char* src, char* out, size_t outSize) {
    strcpy_s(out, outSize, "\"");
    strncat_s(out, outSize, src, _TRUNCATE);
    strcat_s(out, outSize, "\"");
}

static bool WriteTkinterChooserScript(char* scriptPath, size_t scriptPathSize) {
    char temp[MAX_PATH]{};
    if (!GetTempPathA(MAX_PATH, temp)) {
        return false;
    }

    sprintf_s(scriptPath, scriptPathSize, "%soverdrive_fps_chooser.py", temp);

    FILE* f = nullptr;
    fopen_s(&f, scriptPath, "w");
    if (!f) {
        return false;
    }

    fputs(
        "import sys\n"
        "import tkinter as tk\n"
        "\n"
        "out_path = sys.argv[1]\n"
        "fallback = sys.argv[2] if len(sys.argv) > 2 else '60'\n"
        "\n"
        "def choose(value):\n"
        "    with open(out_path, 'w', encoding='ascii') as f:\n"
        "        f.write(str(value))\n"
        "    root.destroy()\n"
        "\n"
        "root = tk.Tk()\n"
        "root.title('SAGE Overdrive')\n"
        "root.resizable(False, False)\n"
        "root.attributes('-topmost', True)\n"
        "root.protocol('WM_DELETE_WINDOW', lambda: choose(fallback))\n"
        "\n"
        "frame = tk.Frame(root, padx=18, pady=16)\n"
        "frame.pack(fill='both', expand=True)\n"
        "tk.Label(frame, text='Choose FPS preset', font=('Segoe UI', 12, 'bold')).pack(anchor='w')\n"
#ifdef RA3FPS_D3DX9_29_PROXY
        "tk.Label(frame, text='120 FPS is disabled for C&C3/KW while timing is under investigation.',\n"
        "         font=('Segoe UI', 9), wraplength=320, justify='left').pack(anchor='w', pady=(4, 14))\n"
        "\n"
        "buttons = tk.Frame(frame)\n"
        "buttons.pack(fill='x')\n"
        "for text, value in [('30 FPS', '30'), ('60 FPS', '60')]:\n"
        "    tk.Button(buttons, text=text, width=20, command=lambda v=value: choose(v)).pack(fill='x', pady=3)\n"
        "tk.Button(buttons, text='Use INI default (' + fallback + ' FPS)', width=20,\n"
        "          command=lambda: choose(fallback)).pack(fill='x', pady=(10, 0))\n"
#else
        "tk.Label(frame, text='120/144 FPS use the fast-client profile. Use 60 FPS as the fallback.',\n"
        "         font=('Segoe UI', 9), wraplength=320, justify='left').pack(anchor='w', pady=(4, 14))\n"
        "\n"
        "buttons = tk.Frame(frame)\n"
        "buttons.pack(fill='x')\n"
        "for text, value in [('30 FPS', '30'), ('60 FPS', '60'), ('120 FPS', '120'), ('144 FPS', '144')]:\n"
        "    tk.Button(buttons, text=text, width=20, command=lambda v=value: choose(v)).pack(fill='x', pady=3)\n"
        "tk.Button(buttons, text='Use INI default (' + fallback + ' FPS)', width=20,\n"
        "          command=lambda: choose(fallback)).pack(fill='x', pady=(10, 0))\n"
#endif
        "\n"
        "root.update_idletasks()\n"
        "w, h = root.winfo_width(), root.winfo_height()\n"
        "x = (root.winfo_screenwidth() // 2) - (w // 2)\n"
        "y = (root.winfo_screenheight() // 2) - (h // 2)\n"
        "root.geometry(f'+{x}+{y}')\n"
        "root.mainloop()\n",
        f
    );

    fclose(f);
    return true;
}

static bool RunChooserCommand(const char* commandLine, DWORD timeoutMs) {
    char mutableCmd[2048]{};
    strcpy_s(mutableCmd, commandLine);

    STARTUPINFOA si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof(si);

    if (!CreateProcessA(nullptr, mutableCmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }

    DWORD wait = WaitForSingleObject(pi.hProcess, timeoutMs);
    if (wait == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return false;
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return wait == WAIT_OBJECT_0 && exitCode == 0;
}

static void ShowTkinterUnavailablePopup() {
    MessageBoxA(
        nullptr,
        "SAGE Overdrive could not open the Tkinter FPS chooser because Python with Tkinter is not installed or is not available on PATH.\n\n"
        "Install Python with Tkinter support, or set use_tkinter_popup=0 in overdrive.ini to use the native Windows chooser.",
        "SAGE Overdrive",
        MB_OK | MB_ICONERROR | MB_SETFOREGROUND
    );
}

static int TkinterFpsChoice(int fallback) {
    char scriptPath[MAX_PATH]{};
    char outPath[MAX_PATH]{};
    char temp[MAX_PATH]{};

    if (!GetTempPathA(MAX_PATH, temp) || !WriteTkinterChooserScript(scriptPath, sizeof(scriptPath))) {
        Log("tkinter chooser: could not create script");
        return MessageBoxFpsChoice(fallback);
    }

    sprintf_s(outPath, "%soverdrive_fps_choice_%lu.txt", temp, GetCurrentProcessId());
    DeleteFileA(outPath);

    char qScript[MAX_PATH + 4]{};
    char qOut[MAX_PATH + 4]{};
    QuoteArg(scriptPath, qScript, sizeof(qScript));
    QuoteArg(outPath, qOut, sizeof(qOut));

    char command[2048]{};
    bool launched = false;

    sprintf_s(command, "pythonw.exe %s %s %d", qScript, qOut, fallback);
    launched = RunChooserCommand(command, 60000);

    if (!launched) {
        sprintf_s(command, "pyw.exe -3 %s %s %d", qScript, qOut, fallback);
        launched = RunChooserCommand(command, 60000);
    }

    if (!launched) {
        sprintf_s(command, "python.exe %s %s %d", qScript, qOut, fallback);
        launched = RunChooserCommand(command, 60000);
    }

    if (!launched) {
        Log("tkinter chooser: python/tk launch failed, falling back to native message box");
        ShowTkinterUnavailablePopup();
        DeleteFileA(outPath);
        return MessageBoxFpsChoice(fallback);
    }

    char text[32]{};
    FILE* f = nullptr;
    fopen_s(&f, outPath, "r");
    if (f) {
        fgets(text, sizeof(text), f);
        fclose(f);
    }

    DeleteFileA(outPath);

    int chosen = atoi(text);
    chosen = NormalizeFpsPreset(chosen);
    Log("tkinter chooser: fallback=%d chosen=%d raw=%s", fallback, chosen, text);
    return chosen;
}

static int ChooseFpsPreset() {
    int fallback = NormalizeFpsPreset(IniInt("fps_preset", 60));

    if (!IniInt("show_fps_popup", 1)) {
        return fallback;
    }

    if (IniInt("use_tkinter_popup", 1)) {
        return TkinterFpsChoice(fallback);
    }

    HMODULE comctl = LoadLibraryA("comctl32.dll");
    if (!comctl) {
        return MessageBoxFpsChoice(fallback);
    }

    auto taskDialogIndirect = reinterpret_cast<TaskDialogIndirectFn>(
        GetProcAddress(comctl, "TaskDialogIndirect")
    );

    if (!taskDialogIndirect) {
        FreeLibrary(comctl);
        return MessageBoxFpsChoice(fallback);
    }

#ifdef RA3FPS_D3DX9_29_PROXY
    TASKDIALOG_BUTTON buttons[] = {
        { 30, L"30 FPS" },
        { 60, L"60 FPS" },
    };
#else
    TASKDIALOG_BUTTON buttons[] = {
        { 30, L"30 FPS" },
        { 60, L"60 FPS" },
        { 120, L"120 FPS" },
        { 144, L"144 FPS" },
    };
#endif

    TASKDIALOGCONFIG cfg{};
    cfg.cbSize = sizeof(cfg);
    cfg.hInstance = g_thisDll;
    cfg.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
    cfg.pszWindowTitle =
#ifdef RA3FPS_D3DX9_29_PROXY
        L"SAGE Overdrive";
#else
        L"SAGE Overdrive";
#endif
    cfg.pszMainInstruction = L"Choose FPS preset";
    cfg.pszContent =
#ifdef RA3FPS_D3DX9_29_PROXY
        L"120 FPS is disabled for C&C3/KW while timing is under investigation.";
#else
        L"120/144 FPS use the fast-client profile with 15-Hz logical gameplay.";
#endif
    cfg.cButtons = ARRAYSIZE(buttons);
    cfg.pButtons = buttons;
    cfg.nDefaultButton = fallback;

    int button = fallback;
    HRESULT hr = taskDialogIndirect(&cfg, &button, nullptr, nullptr);
    FreeLibrary(comctl);

    if (FAILED(hr) || button == 0) {
        return MessageBoxFpsChoice(fallback);
    }

    return NormalizeFpsPreset(button);
}

static uint8_t* VA(uintptr_t ghidraVA) {
    return reinterpret_cast<uint8_t*>(
        reinterpret_cast<uintptr_t>(g_gameBase) + (ghidraVA - GHIDRA_BASE)
    );
}

static bool ReadBytesSafe(uint8_t* p, uint8_t* out, size_t len) {
    __try {
        memcpy(out, p, len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool BytesEqual(uint8_t* p, const uint8_t* expected, size_t len) {
    __try {
        return memcmp(p, expected, len) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool IsUprisingProfile() {
    return g_addr.engineFamily == ENGINE_RA3 &&
        g_addr.gameLogicUpdateFunc == 0x005274C0 &&
        g_addr.phase1FrameIncrement == 0x00527578 &&
        g_addr.schedulerObjectGlobal == 0x00CF5C18 &&
        g_addr.localFrameLimiterCap == 0x0065B4D7;
}

static bool Sha256File(const char* path, char* hexOut, size_t hexOutSize) {
    if (!path || !hexOut || hexOutSize < 65) {
        return false;
    }
    hexOut[0] = '\0';

    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    HANDLE file = INVALID_HANDLE_VALUE;
    bool ok = false;
    BYTE digest[32]{};
    DWORD digestSize = sizeof(digest);

    if (!CryptAcquireContextA(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) ||
        !CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash)) {
        goto cleanup;
    }

    file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        goto cleanup;
    }

    for (;;) {
        BYTE buffer[64 * 1024];
        DWORD bytesRead = 0;
        if (!ReadFile(file, buffer, sizeof(buffer), &bytesRead, nullptr)) {
            goto cleanup;
        }
        if (bytesRead == 0) {
            break;
        }
        if (!CryptHashData(hash, buffer, bytesRead, 0)) {
            goto cleanup;
        }
    }

    if (!CryptGetHashParam(hash, HP_HASHVAL, digest, &digestSize, 0) || digestSize != sizeof(digest)) {
        goto cleanup;
    }
    for (size_t i = 0; i < sizeof(digest); ++i) {
        sprintf_s(hexOut + i * 2, hexOutSize - i * 2, "%02X", digest[i]);
    }
    ok = true;

cleanup:
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (hash) CryptDestroyHash(hash);
    if (provider) CryptReleaseContext(provider, 0);
    if (!ok) hexOut[0] = '\0';
    return ok;
}

static bool VerifyUprising11EngineIdentity() {
    if (!IsUprisingProfile() || !g_gameBase) {
        Log("UPRISING identity rejected: active profile/address map is not Uprising 1.1");
        return false;
    }

    char modulePath[MAX_PATH]{};
    DWORD pathLength = GetModuleFileNameA(g_gameBase, modulePath, MAX_PATH);
    if (pathLength == 0 || pathLength >= MAX_PATH) {
        Log("UPRISING identity rejected: loaded module path unavailable err=%lu", GetLastError());
        return false;
    }
    const char* basename = strrchr(modulePath, '\\');
    basename = basename ? basename + 1 : modulePath;
    if (_stricmp(basename, "ra3ep1_1.1.game") != 0) {
        Log("UPRISING identity rejected: unexpected loaded module '%s'", basename);
        return false;
    }

    char digest[65]{};
    static const char expectedSha256[] = "B1DA83EFD229570BAB9DE3A14E48B2D1E6128E302BD52384858FA8A413AE330B";
    if (!Sha256File(modulePath, digest, sizeof(digest)) || _stricmp(digest, expectedSha256) != 0) {
        Log("UPRISING identity rejected: SHA-256 mismatch or read failure path='%s' sha256=%s", modulePath, digest[0] ? digest : "unavailable");
        return false;
    }

    IMAGE_DOS_HEADER dos{};
    DWORD peSignature = 0;
    IMAGE_FILE_HEADER fileHeader{};
    IMAGE_OPTIONAL_HEADER32 optionalHeader{};
    uint8_t* base = reinterpret_cast<uint8_t*>(g_gameBase);
    if (!ReadBytesSafe(base, reinterpret_cast<uint8_t*>(&dos), sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew <= 0 || dos.e_lfanew > 0x100000 ||
        !ReadBytesSafe(base + dos.e_lfanew, reinterpret_cast<uint8_t*>(&peSignature), sizeof(peSignature)) ||
        peSignature != IMAGE_NT_SIGNATURE ||
        !ReadBytesSafe(base + dos.e_lfanew + sizeof(DWORD), reinterpret_cast<uint8_t*>(&fileHeader), sizeof(fileHeader)) ||
        !ReadBytesSafe(base + dos.e_lfanew + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER), reinterpret_cast<uint8_t*>(&optionalHeader), sizeof(optionalHeader)) ||
        fileHeader.Machine != IMAGE_FILE_MACHINE_I386 || optionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
        optionalHeader.ImageBase != 0x00400000 || optionalHeader.SizeOfImage != 0x00D1E000) {
        Log("UPRISING identity rejected: loaded PE headers do not match verified x86 image layout");
        return false;
    }

    Log("UPRISING identity verified: path='%s' sha256=%s imageBase=%08lX imageSize=%08lX",
        modulePath, digest, static_cast<unsigned long>(optionalHeader.ImageBase), static_cast<unsigned long>(optionalHeader.SizeOfImage));
    return true;
}

static bool WriteBytes(uint8_t* dst, const void* src, size_t len, const char* label) {
    DWORD oldProtect = 0;

    __try {
        if (!VirtualProtect(dst, len, PAGE_EXECUTE_READWRITE, &oldProtect)) {
            Log("%s: VirtualProtect failed at %p err=%lu", label, dst, GetLastError());
            return false;
        }

        memcpy(dst, src, len);

        DWORD ignore = 0;
        VirtualProtect(dst, len, oldProtect, &ignore);
        FlushInstructionCache(GetCurrentProcess(), dst, len);

        Log("%s: wrote %zu bytes at %p", label, len, dst);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("%s: exception writing %p", label, dst);
        return false;
    }
}

static bool IsWritableMemoryProtect(DWORD protect) {
    if (protect & (PAGE_GUARD | PAGE_NOACCESS)) {
        return false;
    }

    DWORD baseProtect = protect & 0xFF;
    return baseProtect == PAGE_READWRITE ||
        baseProtect == PAGE_WRITECOPY ||
        baseProtect == PAGE_EXECUTE_READWRITE ||
        baseProtect == PAGE_EXECUTE_WRITECOPY;
}

static bool IsCommittedReadableAddress(const void* p, size_t len) {
    if (!p || len == 0) {
        return false;
    }

    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0) {
        return false;
    }

    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
        return false;
    }

    uintptr_t start = reinterpret_cast<uintptr_t>(p);
    uintptr_t end = start + len;
    uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return end >= start && end <= regionEnd;
}

static bool ReadU32Safe(uint8_t* p, uint32_t* out) {
    if (!p || !out || !IsCommittedReadableAddress(p, sizeof(uint32_t))) {
        return false;
    }

    __try {
        memcpy(out, p, sizeof(uint32_t));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool ReadF32Safe(uint8_t* p, float* out) {
    if (!p || !out || !IsCommittedReadableAddress(p, sizeof(float))) {
        return false;
    }

    __try {
        memcpy(out, p, sizeof(float));
        return std::isfinite(*out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool WriteU32Safe(uint8_t* p, uint32_t value) {
    if (!p || !IsCommittedReadableAddress(p, sizeof(uint32_t))) {
        return false;
    }

    DWORD oldProtect = 0;
    if (!VirtualProtect(p, sizeof(uint32_t), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        return false;
    }

    bool ok = false;
    __try {
        memcpy(p, &value, sizeof(value));
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }

    DWORD ignored = 0;
    VirtualProtect(p, sizeof(uint32_t), oldProtect, &ignored);
    FlushInstructionCache(GetCurrentProcess(), p, sizeof(uint32_t));
    return ok;
}

static bool ReadF32PtrSafe(uint8_t* p, float* out) {
    if (!p || !out || !IsCommittedReadableAddress(p, sizeof(float))) {
        return false;
    }

    __try {
        memcpy(out, p, sizeof(float));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool IsPlausibleCameraAngle(float v) {
    return std::isfinite(v) && v >= -720.0f && v <= 720.0f;
}

static bool IsPlausibleCameraScalar(float v) {
    return std::isfinite(v) && v >= -0.01f && v <= 200.0f;
}

static int PatchInfiniteZoomCameraSettingsRegion(uint8_t* base, size_t len, const char* label) {
    if (!base || len < sizeof(float) * 8) {
        return 0;
    }

    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(base, &mbi, sizeof(mbi)) == 0 ||
        mbi.State != MEM_COMMIT ||
        (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
        return 0;
    }

    uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    uintptr_t start = reinterpret_cast<uintptr_t>(base);
    if (regionEnd <= start) {
        return 0;
    }

    size_t regionAvailable = static_cast<size_t>(regionEnd - start);
    if (len > regionAvailable) {
        len = regionAvailable;
    }
    if (len < sizeof(float) * 8) {
        return 0;
    }

    float target = static_cast<float>(g_infiniteZoomMaxHeight);
    float candidateMin = static_cast<float>(g_infiniteZoomCandidateMin);
    float candidateMax = static_cast<float>(g_infiniteZoomCandidateMax);
    int changed = 0;

    for (size_t off = 0; off + sizeof(float) * 8 <= len; off += sizeof(float)) {
        if (g_infiniteZoomMaxWritesPerScan > 0 &&
            changed >= g_infiniteZoomMaxWritesPerScan) {
            break;
        }

        float values[8]{};
        bool ok = true;
        for (int i = 0; i < 8; ++i) {
            if (!ReadF32PtrSafe(base + off + i * sizeof(float), &values[i])) {
                ok = false;
                break;
            }
        }
        if (!ok) {
            continue;
        }

        float minHeight = values[0];
        float maxHeight = values[1];
        float pitch = values[2];
        float yaw = values[3];
        float scrollScalar = values[4];
        float smoothness = values[5];
        float groundMin = values[6];
        float groundMax = values[7];

        if (!std::isfinite(minHeight) ||
            !std::isfinite(maxHeight) ||
            !std::isfinite(groundMin) ||
            !std::isfinite(groundMax) ||
            minHeight < 0.0f ||
            minHeight > maxHeight ||
            maxHeight < candidateMin ||
            maxHeight > candidateMax ||
            maxHeight >= target ||
            !IsPlausibleCameraAngle(pitch) ||
            !IsPlausibleCameraAngle(yaw) ||
            !IsPlausibleCameraScalar(scrollScalar) ||
            !IsPlausibleCameraScalar(smoothness) ||
            groundMin < -500.0f ||
            groundMax < groundMin ||
            groundMax > candidateMax) {
            continue;
        }

        uint8_t* maxHeightAt = base + off + sizeof(float);
        if (WriteBytes(maxHeightAt, &target, sizeof(target), "infinite zoom cameraMaxHeight field")) {
            ++changed;
            LONG total = InterlockedIncrement(&g_infiniteZoomPatchCount);
            Log("infinite zoom: %s camera settings at +0x%zx maxHeight %.3f -> %.3f total=%ld",
                label,
                off,
                maxHeight,
                target,
                total);
        }

        if (groundMax < target) {
            uint8_t* groundMaxAt = base + off + sizeof(float) * 7;
            if (WriteBytes(groundMaxAt, &target, sizeof(target), "infinite zoom cameraGroundMaxHeight field")) {
                ++changed;
                LONG total = InterlockedIncrement(&g_infiniteZoomPatchCount);
                Log("infinite zoom: %s camera settings at +0x%zx groundMax %.3f -> %.3f total=%ld",
                    label,
                    off,
                    groundMax,
                    target,
                    total);
            }
        }
    }

    return changed;
}

static int PatchInfiniteZoomAllCameraFloats(uint8_t* base, size_t len, const char* label) {
    if (!base || len < sizeof(float)) {
        return 0;
    }

    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(base, &mbi, sizeof(mbi)) == 0 ||
        mbi.State != MEM_COMMIT ||
        (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
        return 0;
    }

    uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    uintptr_t start = reinterpret_cast<uintptr_t>(base);
    if (regionEnd <= start) {
        return 0;
    }

    size_t regionAvailable = static_cast<size_t>(regionEnd - start);
    if (len > regionAvailable) {
        len = regionAvailable;
    }

    float target = static_cast<float>(g_infiniteZoomMaxHeight);
    float patchMin = static_cast<float>(g_infiniteZoomAllFloatMin);
    float patchMax = static_cast<float>(g_infiniteZoomAllFloatMax);
    int changed = 0;

    for (size_t off = 0; off + sizeof(float) <= len; off += sizeof(float)) {
        if (g_infiniteZoomMaxWritesPerScan > 0 &&
            changed >= g_infiniteZoomMaxWritesPerScan) {
            break;
        }

        float value = 0.0f;
        if (!ReadF32PtrSafe(base + off, &value)) {
            continue;
        }

        if (!std::isfinite(value) || value < patchMin || value > patchMax || value >= target) {
            continue;
        }

        if (WriteBytes(base + off, &target, sizeof(target), "infinite zoom camera manager float")) {
            ++changed;
            LONG total = InterlockedIncrement(&g_infiniteZoomPatchCount);
            LONG logCount = InterlockedIncrement(&g_infiniteZoomFloatLogCount);
            if (logCount <= g_maxInfiniteZoomFloatLogs) {
                Log("infinite zoom: %s float +0x%zx %.3f -> %.3f total=%ld",
                    label,
                    off,
                    value,
                    target,
                    total);
            }
        }
    }

    return changed;
}

static void LogInfiniteZoomCameraState(uint8_t* manager) {
    if (!g_logInfiniteZoomCameraState || !manager) {
        return;
    }

    uint32_t vtable = 0;
    if (!ReadU32Safe(manager, &vtable)) {
        return;
    }

    float values[12]{};
    for (int i = 0; i < 12; ++i) {
        ReadF32PtrSafe(manager + i * sizeof(float), &values[i]);
    }

    Log("infinite zoom: camera manager=%p vtable=%08X floats[0..11]=%.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f",
        manager,
        vtable,
        values[0], values[1], values[2], values[3],
        values[4], values[5], values[6], values[7],
        values[8], values[9], values[10], values[11]);

    size_t pointerStart = static_cast<size_t>(g_infiniteZoomPointerFieldStart >= 0 ? g_infiniteZoomPointerFieldStart : 0x80);
    size_t pointerEnd = static_cast<size_t>(g_infiniteZoomPointerFieldEnd > g_infiniteZoomPointerFieldStart
        ? g_infiniteZoomPointerFieldEnd
        : 0x400);
    pointerStart = (pointerStart + 3) & ~static_cast<size_t>(3);
    pointerEnd &= ~static_cast<size_t>(3);

    int loggedPointers = 0;
    for (size_t off = pointerStart; off < pointerEnd && loggedPointers < g_infiniteZoomMaxPointerRegions; off += 4) {
        uint32_t ptr = 0;
        if (!ReadU32Safe(manager + off, &ptr) || ptr == 0) {
            continue;
        }

        uint32_t ptrValue0 = 0;
        float f0 = 0.0f;
        float f1 = 0.0f;
        float f2 = 0.0f;
        if (ReadU32Safe(reinterpret_cast<uint8_t*>(ptr), &ptrValue0)) {
            ReadF32PtrSafe(reinterpret_cast<uint8_t*>(ptr), &f0);
            ReadF32PtrSafe(reinterpret_cast<uint8_t*>(ptr) + 4, &f1);
            ReadF32PtrSafe(reinterpret_cast<uint8_t*>(ptr) + 8, &f2);
            Log("infinite zoom: manager pointer +0x%zx -> %08X first=%08X floats=%.3f %.3f %.3f",
                off,
                ptr,
                ptrValue0,
                f0,
                f1,
                f2);
            ++loggedPointers;
        }
    }
}

static int PatchInfiniteZoomCameraManagerFields() {
    if (!g_patchInfiniteZoom || !g_infiniteZoomPatchManagerFields || !g_addr.cameraManagerGlobal) {
        return 0;
    }

    uint32_t cameraManager = 0;
    if (!ReadU32Safe(VA(g_addr.cameraManagerGlobal), &cameraManager) || cameraManager == 0) {
        return 0;
    }

    uint8_t* manager = reinterpret_cast<uint8_t*>(cameraManager);
    int changed = 0;

    LogInfiniteZoomCameraState(manager);

    size_t managerScan = static_cast<size_t>(
        g_infiniteZoomManagerScanBytes > 0 ? g_infiniteZoomManagerScanBytes : 0x2000);
    changed += PatchInfiniteZoomCameraSettingsRegion(manager, managerScan, "camera-manager");
    if (g_infiniteZoomPatchAllManagerFloats) {
        changed += PatchInfiniteZoomAllCameraFloats(manager, managerScan, "camera-manager");
    }

    size_t pointerStart = static_cast<size_t>(g_infiniteZoomPointerFieldStart >= 0 ? g_infiniteZoomPointerFieldStart : 0x80);
    size_t pointerEnd = static_cast<size_t>(g_infiniteZoomPointerFieldEnd > g_infiniteZoomPointerFieldStart
        ? g_infiniteZoomPointerFieldEnd
        : 0x400);
    pointerStart = (pointerStart + 3) & ~static_cast<size_t>(3);
    pointerEnd &= ~static_cast<size_t>(3);

    int pointerRegions = 0;
    for (size_t off = pointerStart; off < pointerEnd && pointerRegions < g_infiniteZoomMaxPointerRegions; off += 4) {
        uint32_t ptr = 0;
        if (!ReadU32Safe(manager + off, &ptr) || ptr == 0) {
            continue;
        }

        uint8_t* region = reinterpret_cast<uint8_t*>(ptr);
        if (!IsCommittedReadableAddress(region, sizeof(float) * 8)) {
            continue;
        }

        size_t scanBytes = static_cast<size_t>(
            g_infiniteZoomPointerScanBytes > 0 ? g_infiniteZoomPointerScanBytes : 0x4000);
        char label[64]{};
        sprintf_s(label, "camera-manager pointer +0x%zx", off);
        changed += PatchInfiniteZoomCameraSettingsRegion(region, scanBytes, label);
        if (g_infiniteZoomPatchAllManagerFloats) {
            changed += PatchInfiniteZoomAllCameraFloats(region, scanBytes, label);
        }
        ++pointerRegions;
    }

    if (changed) {
        Log("infinite zoom: camera manager scan changed=%d manager=%p", changed, manager);
    }
    return changed;
}

static int PatchInfiniteZoomCandidates(uint8_t* scanBase, uint8_t* scanEnd, uint8_t* match) {
    if (!scanBase || !scanEnd || scanEnd <= scanBase || !match) {
        return 0;
    }

    uintptr_t start = reinterpret_cast<uintptr_t>(match);
    uintptr_t low = reinterpret_cast<uintptr_t>(scanBase);
    uintptr_t high = reinterpret_cast<uintptr_t>(scanEnd);
    uintptr_t radius = static_cast<uintptr_t>(g_infiniteZoomScanRadius > 0 ? g_infiniteZoomScanRadius : 768);

    if (start > low + radius) {
        low = start - radius;
    }
    high = (start + radius < high) ? start + radius : high;
    low = (low + 3) & ~static_cast<uintptr_t>(3);

    float target = static_cast<float>(g_infiniteZoomMaxHeight);
    float candidateMin = static_cast<float>(g_infiniteZoomCandidateMin);
    float candidateMax = static_cast<float>(g_infiniteZoomCandidateMax);
    int changed = 0;

    for (uintptr_t at = low; at + sizeof(float) <= high; at += sizeof(float)) {
        if (g_infiniteZoomMaxWritesPerScan > 0 &&
            changed >= g_infiniteZoomMaxWritesPerScan) {
            break;
        }

        float value = 0.0f;
        __try {
            memcpy(&value, reinterpret_cast<void*>(at), sizeof(value));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            continue;
        }

        if (!std::isfinite(value) || value < candidateMin || value > candidateMax || value >= target) {
            continue;
        }

        if (WriteBytes(reinterpret_cast<uint8_t*>(at), &target, sizeof(target), "infinite zoom camera height")) {
            ++changed;
            LONG total = InterlockedIncrement(&g_infiniteZoomPatchCount);
            Log("infinite zoom: cameraMaxHeight candidate %.3f -> %.3f at %p total=%ld",
                value,
                target,
                reinterpret_cast<void*>(at),
                total);
        }
    }

    return changed;
}

static int PatchInfiniteZoomMemory(bool forceScan) {
    if (!g_patchInfiniteZoom || g_addr.engineFamily != ENGINE_RA3) {
        return 0;
    }

    DWORD now = GetTickCount();
    if (!forceScan &&
        g_lastInfiniteZoomScanTick != 0 &&
        now - g_lastInfiniteZoomScanTick < static_cast<DWORD>(g_infiniteZoomRescanMs)) {
        return 0;
    }
    g_lastInfiniteZoomScanTick = now;

    int managerChanged = PatchInfiniteZoomCameraManagerFields();
    if (managerChanged) {
        return managerChanged;
    }

    static const char needle[] = "cameraMaxHeight";
    const size_t needleLen = sizeof(needle) - 1;

    SYSTEM_INFO si{};
    GetSystemInfo(&si);

    uint8_t* address = reinterpret_cast<uint8_t*>(si.lpMinimumApplicationAddress);
    uint8_t* maxAddress = reinterpret_cast<uint8_t*>(si.lpMaximumApplicationAddress);
    int changed = 0;

    while (address < maxAddress) {
        MEMORY_BASIC_INFORMATION mbi{};
        SIZE_T query = VirtualQuery(address, &mbi, sizeof(mbi));
        if (query == 0) {
            address += 0x10000;
            continue;
        }

        uint8_t* regionBase = reinterpret_cast<uint8_t*>(mbi.BaseAddress);
        uint8_t* regionEnd = regionBase + mbi.RegionSize;

        if (mbi.State == MEM_COMMIT &&
            IsWritableMemoryProtect(mbi.Protect) &&
            mbi.RegionSize >= needleLen) {
            __try {
                for (uint8_t* p = regionBase; p + needleLen <= regionEnd; ++p) {
                    if (memcmp(p, needle, needleLen) != 0) {
                        continue;
                    }

                    changed += PatchInfiniteZoomCandidates(regionBase, regionEnd, p);
                    if (g_infiniteZoomMaxWritesPerScan > 0 &&
                        changed >= g_infiniteZoomMaxWritesPerScan) {
                        break;
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                Log("infinite zoom: exception scanning region %p-%p", regionBase, regionEnd);
            }
        }

        if (g_infiniteZoomMaxWritesPerScan > 0 &&
            changed >= g_infiniteZoomMaxWritesPerScan) {
            break;
        }

        address = regionEnd > address ? regionEnd : address + 0x10000;
    }

    if (changed || forceScan) {
        Log("infinite zoom: scan complete changed=%d targetHeight=%d", changed, g_infiniteZoomMaxHeight);
    }
    return changed;
}

static float ReadF32(uintptr_t ghidraVA, float fallback) {
    float value = fallback;
    __try {
        value = *reinterpret_cast<float*>(VA(ghidraVA));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("ReadF32 exception at %p", VA(ghidraVA));
    }
    return value;
}

static bool Rel32Fits(uint8_t* src, void* dst) {
    intptr_t rel = reinterpret_cast<uint8_t*>(dst) - (src + 5);
    return rel >= INT32_MIN && rel <= INT32_MAX;
}

static bool WriteJmp(uint8_t* src, void* dst, size_t overwriteLen, const char* label) {
    if (!src || !dst || overwriteLen < 5) {
        Log("%s: invalid jump parameters", label);
        return false;
    }

    if (!Rel32Fits(src, dst)) {
        Log("%s: rel32 target too far src=%p dst=%p", label, src, dst);
        return false;
    }

    uint8_t patch[32]{};
    if (overwriteLen > sizeof(patch)) {
        Log("%s: overwrite too long: %zu", label, overwriteLen);
        return false;
    }

    patch[0] = 0xE9;
    *reinterpret_cast<int32_t*>(&patch[1]) =
        static_cast<int32_t>(reinterpret_cast<uint8_t*>(dst) - (src + 5));

    for (size_t i = 5; i < overwriteLen; ++i) {
        patch[i] = 0x90;
    }

    return WriteBytes(src, patch, overwriteLen, label);
}

static bool CreateTrampoline(uint8_t* target, void* hook, size_t len, const char* label, void** originalOut) {
    if (!target || !hook || !originalOut || len < 5) {
        return false;
    }

    if (target[0] == 0xE9) {
        Log("%s: target already JMP patched", label);
        return true;
    }

    uint8_t* tramp = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, len + 5, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );

    if (!tramp) {
        Log("%s: trampoline alloc failed err=%lu", label, GetLastError());
        return false;
    }

    memcpy(tramp, target, len);

    uint8_t* back = tramp + len;
    back[0] = 0xE9;
    *reinterpret_cast<int32_t*>(back + 1) =
        static_cast<int32_t>((target + len) - (back + 5));

    FlushInstructionCache(GetCurrentProcess(), tramp, len + 5);

    if (!WriteJmp(target, hook, len, label)) {
        VirtualFree(tramp, 0, MEM_RELEASE);
        return false;
    }

    *originalOut = tramp;
    Log("%s: installed target=%p hook=%p trampoline=%p", label, target, hook, tramp);
    return true;
}

static void EnableHighResolutionTimer() {
    static LONG done = 0;
    if (InterlockedCompareExchange(&done, 1, 0) != 0) {
        return;
    }

    HMODULE winmm = LoadLibraryA("winmm.dll");
    if (!winmm) {
        return;
    }

    auto timeBeginPeriodFn = reinterpret_cast<TimeBeginPeriodFn>(
        GetProcAddress(winmm, "timeBeginPeriod")
    );
    if (timeBeginPeriodFn) {
        timeBeginPeriodFn(1);
        Log("present frame gate: requested 1ms timer resolution");
    }
}

static void PresentFrameGate() {
    SageOverlayPollConfigReload(nullptr);
    if (InterlockedCompareExchange(&g_presentationVsyncEnabled, 0, 0)) {
        return;
    }
    if (!InterlockedCompareExchange(&g_presentFrameGate, 0, 0)) {
        return;
    }

    int fps = g_presentFrameGateFps;
    if (fps < 30) {
        fps = 30;
    }
    if (fps > 240) {
        fps = 240;
    }

    if (!g_qpcFrequency.QuadPart) {
        QueryPerformanceFrequency(&g_qpcFrequency);
    }

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);

    LONGLONG interval = g_qpcFrequency.QuadPart / fps;
    if (interval <= 0) {
        return;
    }

    if (g_nextPresentQpc == 0 || now.QuadPart > g_nextPresentQpc + interval * 4) {
        g_nextPresentQpc = now.QuadPart + interval;
    }

    while (now.QuadPart < g_nextPresentQpc) {
        LONGLONG remaining = g_nextPresentQpc - now.QuadPart;
        DWORD ms = static_cast<DWORD>((remaining * 1000) / g_qpcFrequency.QuadPart);
        if (ms > 1) {
            Sleep(ms - 1);
        } else {
            Sleep(0);
        }
        QueryPerformanceCounter(&now);
    }

    g_nextPresentQpc += interval;
    InterlockedIncrement(&g_presentCallCount);
}

static void PresentSyncObserve(IDirect3DDevice9* device, IDirect3DSwapChain9* swapChain, HRESULT hr) {
    if (!InterlockedCompareExchange(&g_presentSyncDiagnostics, 0, 0)) {
        return;
    }

    LARGE_INTEGER now{};
    if (g_qpcFrequency.QuadPart <= 0 && !QueryPerformanceFrequency(&g_qpcFrequency)) {
        return;
    }
    if (!QueryPerformanceCounter(&now) || g_qpcFrequency.QuadPart <= 0) {
        return;
    }

    LONGLONG previous = InterlockedExchange64(&g_presentSyncLastQpc.QuadPart, now.QuadPart);
    if (previous > 0 && SUCCEEDED(hr)) {
        LONGLONG interval = now.QuadPart - previous;
        InterlockedIncrement(&g_presentSyncCallCount);
        InterlockedAdd64(&g_presentSyncIntervalTotal, interval);
        LONGLONG minValue = InterlockedCompareExchange64(&g_presentSyncIntervalMin, 0, 0);
        while (interval < minValue && InterlockedCompareExchange64(&g_presentSyncIntervalMin, interval, minValue) != minValue) {
            minValue = InterlockedCompareExchange64(&g_presentSyncIntervalMin, 0, 0);
        }
        LONGLONG maxValue = InterlockedCompareExchange64(&g_presentSyncIntervalMax, 0, 0);
        while (interval > maxValue && InterlockedCompareExchange64(&g_presentSyncIntervalMax, interval, maxValue) != maxValue) {
            maxValue = InterlockedCompareExchange64(&g_presentSyncIntervalMax, 0, 0);
        }
    }

    LONG calls = InterlockedIncrement(&g_presentSyncRasterSamples);
    if ((device || swapChain) && (calls % 120) == 0) {
        IDirect3DDevice9* rasterDevice = device;
        if (!rasterDevice && swapChain) {
            swapChain->GetDevice(&rasterDevice);
        }
        D3DRASTER_STATUS status{};
        if (rasterDevice && SUCCEEDED(rasterDevice->GetRasterStatus(0, &status))) {
            InterlockedExchange(&g_presentSyncLastInVBlank, status.InVBlank ? 1 : 0);
            InterlockedExchange(&g_presentSyncLastScanLine, static_cast<LONG>(status.ScanLine));
        }
        if (rasterDevice && rasterDevice != device) {
            rasterDevice->Release();
        }
    }

    DWORD tick = GetTickCount();
    LONG logTick = InterlockedCompareExchange(&g_presentSyncLogTick, 0, 0);
    if (!logTick) {
        InterlockedCompareExchange(&g_presentSyncLogTick, static_cast<LONG>(tick), 0);
        return;
    }
    DWORD elapsed = tick - static_cast<DWORD>(logTick);
    if (elapsed < 2000 || InterlockedCompareExchange(&g_presentSyncLogTick, static_cast<LONG>(tick), logTick) != logTick) {
        return;
    }

    LONG count = InterlockedExchange(&g_presentSyncCallCount, 0);
    LONG deviceRoutes = InterlockedExchange(&g_presentSyncDeviceRouteCount, 0);
    LONG swapChainRoutes = InterlockedExchange(&g_presentSyncSwapChainRouteCount, 0);
    LONG resets = InterlockedExchange(&g_presentSyncResetCount, 0);
    LONGLONG total = InterlockedExchange64(&g_presentSyncIntervalTotal, 0);
    LONGLONG minTicks = InterlockedExchange64(&g_presentSyncIntervalMin, std::numeric_limits<LONGLONG>::max());
    LONGLONG maxTicks = InterlockedExchange64(&g_presentSyncIntervalMax, 0);
    double scaleMs = 1000.0 / static_cast<double>(g_qpcFrequency.QuadPart);
    double rate = count > 0 ? count * 1000.0 / elapsed : 0.0;
    double meanMs = count > 0 ? static_cast<double>(total) * scaleMs / count : 0.0;
    double minMs = minTicks != std::numeric_limits<LONGLONG>::max() ? minTicks * scaleMs : 0.0;
    double maxMs = maxTicks * scaleMs;
    Log("presentSync rate=%.2fHz meanInterval=%.3fms min=%.3fms max=%.3fms displayHz=%ld requestedVsync=%ld active=%ld supported=0x%08lX actualInterval=0x%08lX routes(device=%ld swapChain=%ld) resets=%ld raster(inVBlank=%ld scanLine=%ld)",
        rate, meanMs, minMs, maxMs,
        InterlockedCompareExchange(&g_presentSyncDisplayHz, 0, 0),
        InterlockedCompareExchange(&g_presentationVsyncEnabled, 0, 0),
        InterlockedCompareExchange(&g_presentSyncActive, 0, 0),
        static_cast<unsigned long>(InterlockedCompareExchange(&g_presentSyncSupportedIntervals, 0, 0)),
        static_cast<unsigned long>(InterlockedCompareExchange(&g_presentSyncActualInterval, 0, 0)),
        deviceRoutes,
        swapChainRoutes,
        resets,
        InterlockedCompareExchange(&g_presentSyncLastInVBlank, -1, -1),
        InterlockedCompareExchange(&g_presentSyncLastScanLine, -1, -1));
}

static bool PatchDevicePresent(IDirect3DDevice9* device);

static void RecordRa3UnitTypeIconDevice(IDirect3DDevice9* device);

HRESULT STDMETHODCALLTYPE Hook_DevicePresent(IDirect3DDevice9* self, const RECT* src, const RECT* dst,
                                             HWND overrideWindow, const RGNDATA* dirtyRegion) {
    const bool topLevel = g_presentDispatchDepth++ == 0;
    if (topLevel) {
        PresentFrameGate();
        InterlockedIncrement(&g_ra3PresentFrequencyCount);
        InterlockedIncrement(&g_presentSyncDeviceRouteCount);
        if (g_uprisingPresentRouteObserverRequested && g_uprisingEngineIdentityVerified) {
            InterlockedIncrement(&g_uprisingPresentAttemptCount);
            InterlockedIncrement(&g_uprisingPresentDeviceAttemptCount);
        }
    }
    if (topLevel && !IsUprisingProfile()) { RecordRa3UnitTypeIconDevice(self); SageOverlayDraw(self); }
    HRESULT hr = g_originalDevicePresent(self, src, dst, overrideWindow, dirtyRegion);
    if (topLevel) {
        if (!IsUprisingProfile()) SageOverlayMeasurePresent(SUCCEEDED(hr));
        if ((g_uprisingTimingObserverRequested || g_uprisingPresentRouteObserverRequested) &&
            g_uprisingEngineIdentityVerified && SUCCEEDED(hr)) {
            InterlockedIncrement(&g_uprisingPresentSuccessCount);
        }
        if (g_uprisingPresentRouteObserverRequested && g_uprisingEngineIdentityVerified && FAILED(hr)) {
            InterlockedIncrement(&g_uprisingPresentFailureCount);
            InterlockedExchange(&g_uprisingPresentLastFailureHr, static_cast<LONG>(hr));
        }
        PresentSyncObserve(self, nullptr, hr);
    }

    if (topLevel && SUCCEEDED(hr) && InterlockedCompareExchange(&g_duplicatePresent60, 0, 0)) {
        PresentFrameGate();
        InterlockedIncrement(&g_ra3PresentFrequencyCount);
        HRESULT duplicateHr = g_originalDevicePresent(self, src, dst, overrideWindow, dirtyRegion);
        PresentSyncObserve(self, nullptr, duplicateHr);
        if (FAILED(duplicateHr)) {
            Log("duplicate present 60: second Present failed hr=0x%08lX", static_cast<unsigned long>(duplicateHr));
        }
    }

    --g_presentDispatchDepth;
    return hr;
}

HRESULT STDMETHODCALLTYPE Hook_SwapChainPresent(IDirect3DSwapChain9* self, const RECT* src, const RECT* dst,
                                                HWND overrideWindow, DWORD flags) {
    const bool topLevel = g_presentDispatchDepth++ == 0;
    if (topLevel) {
        PresentFrameGate();
        InterlockedIncrement(&g_ra3PresentFrequencyCount);
        InterlockedIncrement(&g_presentSyncSwapChainRouteCount);
        if (g_uprisingPresentRouteObserverRequested && g_uprisingEngineIdentityVerified) {
            InterlockedIncrement(&g_uprisingPresentAttemptCount);
            InterlockedIncrement(&g_uprisingPresentSwapChainAttemptCount);
        }
    }
    if (topLevel && !IsUprisingProfile()) {
        IDirect3DDevice9* device=nullptr;
        if (SUCCEEDED(self->GetDevice(&device)) && device) { RecordRa3UnitTypeIconDevice(device); SageOverlayDraw(device); device->Release(); }
    }
    HRESULT hr = g_originalSwapChainPresent(self, src, dst, overrideWindow, flags);
    if (topLevel) {
        if (!IsUprisingProfile()) SageOverlayMeasurePresent(SUCCEEDED(hr));
        if ((g_uprisingTimingObserverRequested || g_uprisingPresentRouteObserverRequested) &&
            g_uprisingEngineIdentityVerified && SUCCEEDED(hr)) {
            InterlockedIncrement(&g_uprisingPresentSuccessCount);
        }
        if (g_uprisingPresentRouteObserverRequested && g_uprisingEngineIdentityVerified && FAILED(hr)) {
            InterlockedIncrement(&g_uprisingPresentFailureCount);
            InterlockedExchange(&g_uprisingPresentLastFailureHr, static_cast<LONG>(hr));
        }
        PresentSyncObserve(nullptr, self, hr);
    }
    if (topLevel && SUCCEEDED(hr) && InterlockedCompareExchange(&g_duplicatePresent60, 0, 0)) {
        PresentFrameGate();
        InterlockedIncrement(&g_ra3PresentFrequencyCount);
        HRESULT duplicateHr = g_originalSwapChainPresent(self, src, dst, overrideWindow, flags);
        PresentSyncObserve(nullptr, self, duplicateHr);
        if (FAILED(duplicateHr)) {
            Log("duplicate present 60: swap-chain second Present failed hr=0x%08lX", static_cast<unsigned long>(duplicateHr));
        }
    }
    --g_presentDispatchDepth;
    return hr;
}

static HRESULT STDMETHODCALLTYPE Hook_DevicePresentEx(void* self, const RECT* src, const RECT* dst,
                                                       HWND overrideWindow, const RGNDATA* dirtyRegion,
                                                       DWORD flags) {
    const bool topLevel = g_presentDispatchDepth++ == 0;
    if (topLevel && g_uprisingPresentRouteObserverRequested && g_uprisingEngineIdentityVerified) {
        InterlockedIncrement(&g_uprisingPresentAttemptCount);
        InterlockedIncrement(&g_uprisingPresentExAttemptCount);
    }
    if(topLevel && !IsUprisingProfile()) SageOverlayDraw(reinterpret_cast<IDirect3DDevice9*>(self));
    HRESULT hr = g_originalDevicePresentEx(self, src, dst, overrideWindow, dirtyRegion, flags);
    if(topLevel && !IsUprisingProfile()) SageOverlayMeasurePresent(SUCCEEDED(hr));
    if (topLevel && g_uprisingPresentRouteObserverRequested && g_uprisingEngineIdentityVerified) {
        if (SUCCEEDED(hr)) {
            InterlockedIncrement(&g_uprisingPresentSuccessCount);
        } else {
            InterlockedIncrement(&g_uprisingPresentFailureCount);
            InterlockedExchange(&g_uprisingPresentLastFailureHr, static_cast<LONG>(hr));
        }
    }
    --g_presentDispatchDepth;
    return hr;
}

// IDirect3DDevice9Ex inherits the ordinary Present slot as well as adding
// PresentEx. Some engines query the Ex interface but still call Present.
// Observe both entry points so a successful QI with zero PresentEx calls is
// not mistaken for a non-Ex presentation path.
static HRESULT STDMETHODCALLTYPE Hook_DeviceExPresent(void* self, const RECT* src, const RECT* dst,
                                                       HWND overrideWindow, const RGNDATA* dirtyRegion) {
    const bool topLevel = g_presentDispatchDepth++ == 0;
    if (topLevel && g_uprisingPresentRouteObserverRequested && g_uprisingEngineIdentityVerified) {
        InterlockedIncrement(&g_uprisingPresentAttemptCount);
        InterlockedIncrement(&g_uprisingPresentDeviceExBaseAttemptCount);
    }
    if(topLevel && !IsUprisingProfile()) SageOverlayDraw(reinterpret_cast<IDirect3DDevice9*>(self));
    HRESULT hr = g_originalDeviceExPresent(reinterpret_cast<IDirect3DDevice9*>(self),
                                          src, dst, overrideWindow, dirtyRegion);
    if(topLevel && !IsUprisingProfile()) SageOverlayMeasurePresent(SUCCEEDED(hr));
    if (topLevel && g_uprisingPresentRouteObserverRequested && g_uprisingEngineIdentityVerified) {
        if (SUCCEEDED(hr)) {
            InterlockedIncrement(&g_uprisingPresentSuccessCount);
        } else {
            InterlockedIncrement(&g_uprisingPresentFailureCount);
            InterlockedExchange(&g_uprisingPresentLastFailureHr, static_cast<LONG>(hr));
        }
    }
    --g_presentDispatchDepth;
    return hr;
}

static HRESULT STDMETHODCALLTYPE Hook_DeviceEndScene(IDirect3DDevice9* self) {
    if (g_uprisingPresentRouteObserverRequested && g_uprisingEngineIdentityVerified) {
        InterlockedIncrement(&g_uprisingEndSceneCount);
        uint32_t vtableAddress = 0;
        uint32_t presentTarget = 0;
        bool valid = ReadU32Safe(reinterpret_cast<uint8_t*>(self), &vtableAddress) && vtableAddress != 0 &&
            ReadU32Safe(reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(vtableAddress + 17 * sizeof(uint32_t))),
                        &presentTarget);
        if (valid) {
            InterlockedExchange(&g_uprisingEndScenePresentSlotTarget, static_cast<LONG>(presentTarget));
            InterlockedExchange(&g_uprisingEndScenePresentSlotIsHook,
                presentTarget == static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&Hook_DevicePresent)) ? 1 : 0);
        } else {
            InterlockedExchange(&g_uprisingEndScenePresentSlotTarget, 0);
            InterlockedExchange(&g_uprisingEndScenePresentSlotIsHook, -1);
        }
    }
    return g_originalDeviceEndScene(self);
}

HRESULT STDMETHODCALLTYPE Hook_DeviceReset(IDirect3DDevice9* self, D3DPRESENT_PARAMETERS* parameters) {
    const bool vsyncWasActive = InterlockedCompareExchange(&g_presentationVsyncEnabled, 0, 0) != 0;
    D3DPRESENT_PARAMETERS originalParameters{};
    const bool haveParameters = parameters != nullptr;
    if (haveParameters) {
        originalParameters = *parameters;
    }

    D3DCAPS9 caps{};
    DWORD supportedIntervals = 0;
    if (SUCCEEDED(self->GetDeviceCaps(&caps))) {
        supportedIntervals = caps.PresentationIntervals;
    }
    UINT selectedInterval = haveParameters ? originalParameters.PresentationInterval : 0;
    const bool applyVsync = haveParameters && ra3present::SelectVsyncInterval(
        vsyncWasActive, supportedIntervals, originalParameters.PresentationInterval, &selectedInterval);
    if (applyVsync) {
        parameters->PresentationInterval = selectedInterval;
    }

    HRESULT hr = g_originalDeviceReset(self, parameters);
    bool active = SUCCEEDED(hr) && applyVsync;
    if (FAILED(hr) && applyVsync && haveParameters) {
        Log("PRESENT SYNC RESET FALLBACK: forced interval Reset failed hr=0x%08lX; retrying original parameters",
            static_cast<unsigned long>(hr));
        *parameters = originalParameters;
        hr = g_originalDeviceReset(self, parameters);
        active = false;
    }

    if (SUCCEEDED(hr) && haveParameters) {
        InterlockedExchange(&g_presentationVsyncEnabled, active ? 1 : 0);
        InterlockedExchange(&g_presentSyncActive, active ? 1 : 0);
        InterlockedExchange(&g_presentSyncSupportedIntervals, static_cast<LONG>(supportedIntervals));
        InterlockedExchange(&g_presentSyncActualInterval, static_cast<LONG>(parameters->PresentationInterval));
        InterlockedIncrement(&g_presentSyncResetCount);
        Log("PRESENT SYNC RESET hr=0x%08lX requestedVsync=%ld supported=0x%08lX interval=0x%08lX active=%ld",
            static_cast<unsigned long>(hr), vsyncWasActive ? 1 : 0,
            static_cast<unsigned long>(supportedIntervals),
            static_cast<unsigned long>(parameters->PresentationInterval), active ? 1 : 0);
        PatchDevicePresent(self);
    }
    return hr;
}

static bool PatchVtableSlot(void** vtable, size_t slot, void* hook, void** original,
                            const char* label) {
    if (!vtable) {
        return false;
    }
    if (vtable[slot] == hook) {
        return true;
    }
    if (*original && vtable[slot] != *original) {
        Log("%s: unexpected vtable target=%p expected=%p", label, vtable[slot], *original);
    }
    DWORD oldProtect = 0;
    if (!VirtualProtect(&vtable[slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        Log("%s: VirtualProtect failed err=%lu", label, GetLastError());
        return false;
    }
    if (!*original) {
        *original = vtable[slot];
    }
    vtable[slot] = hook;
    DWORD ignore = 0;
    VirtualProtect(&vtable[slot], sizeof(void*), oldProtect, &ignore);
    FlushInstructionCache(GetCurrentProcess(), &vtable[slot], sizeof(void*));
    Log("%s: patched vtable=%p slot=%zu original=%p hook=%p", label, vtable, slot, *original, hook);
    return true;
}

static bool PatchSwapChainPresent(IDirect3DSwapChain9* swapChain) {
    if (!swapChain) {
        return false;
    }
    void*** object = reinterpret_cast<void***>(swapChain);
    void* original = reinterpret_cast<void*>(g_originalSwapChainPresent);
    const bool patched = PatchVtableSlot(*object, 3, reinterpret_cast<void*>(&Hook_SwapChainPresent),
                                        &original, "swap-chain Present");
    g_originalSwapChainPresent = reinterpret_cast<SwapChainPresentFn>(original);
    return patched;
}

static bool PatchUprisingPresentExObserver(IDirect3DDevice9* device) {
    if (!device || !g_uprisingPresentRouteObserverRequested || !g_uprisingEngineIdentityVerified ||
        !IsUprisingProfile()) {
        return false;
    }

    void* exInterface = nullptr;
    const HRESULT queryHr = device->QueryInterface(IID_IDirect3DDevice9Ex_SAGE, &exInterface);
    InterlockedExchange(&g_uprisingPresentExQueryResult, static_cast<LONG>(queryHr));
    if (FAILED(queryHr) || !exInterface) {
        Log("UPRISING PresentEx route probe: IDirect3DDevice9Ex QueryInterface returned hr=0x%08lX; no Ex hook installed",
            static_cast<unsigned long>(queryHr));
        return false;
    }

    void*** object = reinterpret_cast<void***>(exInterface);
    void*** baseObject = reinterpret_cast<void***>(device);
    const bool sharesBaseVtable = object && baseObject && *object == *baseObject;
    InterlockedExchange(&g_uprisingPresentExSharesBaseVtable, sharesBaseVtable ? 1 : 0);
    bool patchedPresent = sharesBaseVtable;
    if (!sharesBaseVtable) {
        void* originalPresent = reinterpret_cast<void*>(g_originalDeviceExPresent);
        patchedPresent = PatchVtableSlot(*object, 17, reinterpret_cast<void*>(&Hook_DeviceExPresent),
                                        &originalPresent, "Uprising IDirect3DDevice9Ex::Present observer");
        g_originalDeviceExPresent = reinterpret_cast<DevicePresentFn>(originalPresent);
    }
    void* original = reinterpret_cast<void*>(g_originalDevicePresentEx);
    const bool patchedEx = PatchVtableSlot(*object, 121, reinterpret_cast<void*>(&Hook_DevicePresentEx),
                                           &original, "Uprising IDirect3DDevice9Ex::PresentEx observer");
    g_originalDevicePresentEx = reinterpret_cast<DevicePresentExFn>(original);
    const bool patched = patchedPresent && patchedEx;
    InterlockedExchange(&g_uprisingPresentExHookInstalled, patched ? 1 : -1);
    reinterpret_cast<IUnknown*>(exInterface)->Release();
    Log("UPRISING D3D9Ex route probe: QI succeeded, vtableSharedWithBase=%d inherited Present slot=17 hook=%s, PresentEx slot=121 hook=%s",
        sharesBaseVtable ? 1 : 0, patchedPresent ? (sharesBaseVtable ? "SHARED_BASE_HOOK" : "INSTALLED") : "FAILED",
        patchedEx ? "INSTALLED" : "FAILED");
    return patched;
}

static bool PatchDevicePresent(IDirect3DDevice9* device) {
    if (!device) {
        return false;
    }

    void*** object = reinterpret_cast<void***>(device);
    void** vtable = *object;
    void* originalPresent = reinterpret_cast<void*>(g_originalDevicePresent);
    void* originalReset = reinterpret_cast<void*>(g_originalDeviceReset);
    bool patchedPresent = PatchVtableSlot(vtable, 17, reinterpret_cast<void*>(&Hook_DevicePresent),
                                         &originalPresent, "device Present");
    bool patchedReset = PatchVtableSlot(vtable, 16, reinterpret_cast<void*>(&Hook_DeviceReset),
                                       &originalReset, "device Reset");
    bool patchedEndScene = false;
    if (g_uprisingPresentRouteObserverRequested && g_uprisingEngineIdentityVerified && IsUprisingProfile()) {
        void* originalEndScene = reinterpret_cast<void*>(g_originalDeviceEndScene);
        patchedEndScene = PatchVtableSlot(vtable, 42, reinterpret_cast<void*>(&Hook_DeviceEndScene),
                                         &originalEndScene, "Uprising EndScene observer");
        g_originalDeviceEndScene = reinterpret_cast<DeviceEndSceneFn>(originalEndScene);
    }
    g_originalDevicePresent = reinterpret_cast<DevicePresentFn>(originalPresent);
    g_originalDeviceReset = reinterpret_cast<DeviceResetFn>(originalReset);

    // Remember the live device so an opt-in setting enabled after device
    // creation can attach its narrowly scoped hooks without restarting.
    RecordRa3UnitTypeIconDevice(device);

    IDirect3DSwapChain9* swapChain = nullptr;
    bool patchedSwapChain = false;
    if (SUCCEEDED(device->GetSwapChain(0, &swapChain)) && swapChain) {
        patchedSwapChain = PatchSwapChainPresent(swapChain);
        swapChain->Release();
    }

    EnableHighResolutionTimer();
    Log("present hooks device=%p vtable=%p devicePresent=%d deviceReset=%d swapChainPresent=%d endScene=%d",
        device,
        vtable,
        patchedPresent ? 1 : 0,
        patchedReset ? 1 : 0,
        patchedSwapChain ? 1 : 0,
        patchedEndScene ? 1 : 0);
    return patchedPresent && patchedReset && patchedSwapChain;
}

class D3D9Proxy final : public IDirect3D9 {
public:
    explicit D3D9Proxy(IDirect3D9* real) : m_real(real), m_refs(1) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override {
        if (!ppvObj) {
            return E_POINTER;
        }
        if (IsEqualGUID(riid, IID_IUnknown) || IsEqualGUID(riid, IID_IDirect3D9_Local)) {
            *ppvObj = static_cast<IDirect3D9*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(InterlockedIncrement(&m_refs));
    }

    ULONG STDMETHODCALLTYPE Release() override {
        LONG refs = InterlockedDecrement(&m_refs);
        if (refs == 0) {
            IDirect3D9* real = m_real;
            m_real = nullptr;
            if (real) {
                real->Release();
            }
            delete this;
            return 0;
        }
        return static_cast<ULONG>(refs);
    }

    HRESULT STDMETHODCALLTYPE RegisterSoftwareDevice(void* pInitializeFunction) override {
        return m_real->RegisterSoftwareDevice(pInitializeFunction);
    }

    UINT STDMETHODCALLTYPE GetAdapterCount() override {
        return m_real->GetAdapterCount();
    }

    HRESULT STDMETHODCALLTYPE GetAdapterIdentifier(UINT Adapter, DWORD Flags, D3DADAPTER_IDENTIFIER9* pIdentifier) override {
        return m_real->GetAdapterIdentifier(Adapter, Flags, pIdentifier);
    }

    UINT STDMETHODCALLTYPE GetAdapterModeCount(UINT Adapter, D3DFORMAT Format) override {
        return m_real->GetAdapterModeCount(Adapter, Format);
    }

    HRESULT STDMETHODCALLTYPE EnumAdapterModes(UINT Adapter, D3DFORMAT Format, UINT Mode, D3DDISPLAYMODE* pMode) override {
        return m_real->EnumAdapterModes(Adapter, Format, Mode, pMode);
    }

    HRESULT STDMETHODCALLTYPE GetAdapterDisplayMode(UINT Adapter, D3DDISPLAYMODE* pMode) override {
        return m_real->GetAdapterDisplayMode(Adapter, pMode);
    }

    HRESULT STDMETHODCALLTYPE CheckDeviceType(UINT Adapter, D3DDEVTYPE DevType, D3DFORMAT AdapterFormat,
                                             D3DFORMAT BackBufferFormat, BOOL bWindowed) override {
        return m_real->CheckDeviceType(Adapter, DevType, AdapterFormat, BackBufferFormat, bWindowed);
    }

    HRESULT STDMETHODCALLTYPE CheckDeviceFormat(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat,
                                               DWORD Usage, D3DRESOURCETYPE RType, D3DFORMAT CheckFormat) override {
        return m_real->CheckDeviceFormat(Adapter, DeviceType, AdapterFormat, Usage, RType, CheckFormat);
    }

    HRESULT STDMETHODCALLTYPE CheckDeviceMultiSampleType(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT SurfaceFormat,
                                                        BOOL Windowed, D3DMULTISAMPLE_TYPE MultiSampleType,
                                                        DWORD* pQualityLevels) override {
        return m_real->CheckDeviceMultiSampleType(
            Adapter, DeviceType, SurfaceFormat, Windowed, MultiSampleType, pQualityLevels);
    }

    HRESULT STDMETHODCALLTYPE CheckDepthStencilMatch(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat,
                                                    D3DFORMAT RenderTargetFormat,
                                                    D3DFORMAT DepthStencilFormat) override {
        return m_real->CheckDepthStencilMatch(
            Adapter, DeviceType, AdapterFormat, RenderTargetFormat, DepthStencilFormat);
    }

    HRESULT STDMETHODCALLTYPE CheckDeviceFormatConversion(UINT Adapter, D3DDEVTYPE DeviceType,
                                                         D3DFORMAT SourceFormat,
                                                         D3DFORMAT TargetFormat) override {
        return m_real->CheckDeviceFormatConversion(Adapter, DeviceType, SourceFormat, TargetFormat);
    }

    HRESULT STDMETHODCALLTYPE GetDeviceCaps(UINT Adapter, D3DDEVTYPE DeviceType, D3DCAPS9* pCaps) override {
        return m_real->GetDeviceCaps(Adapter, DeviceType, pCaps);
    }

    HMONITOR STDMETHODCALLTYPE GetAdapterMonitor(UINT Adapter) override {
        return m_real->GetAdapterMonitor(Adapter);
    }

    HRESULT STDMETHODCALLTYPE CreateDevice(UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow,
                                          DWORD BehaviorFlags,
                                          D3DPRESENT_PARAMETERS* pPresentationParameters,
                                          IDirect3DDevice9** ppReturnedDeviceInterface) override {
        InitPaths();
        g_uprisingPresentRouteObserverRequested = IsUprisingProfile() &&
            IniInt("uprising_present_route_observer", 0) != 0;
        const LONG requestVsync = IniInt("ra3_presentation_vsync", 0) ? 1 : 0;
        InterlockedExchange(&g_presentationVsyncEnabled, 0);
        InterlockedExchange(&g_presentSyncDiagnostics, IniInt("ra3_present_sync_log", 0) ? 1 : 0);

        D3DCAPS9 caps{};
        HRESULT capsHr = m_real->GetDeviceCaps(Adapter, DeviceType, &caps);
        const DWORD supportedIntervals = SUCCEEDED(capsHr) ? caps.PresentationIntervals : 0;
        InterlockedExchange(&g_presentSyncSupportedIntervals, static_cast<LONG>(supportedIntervals));

        D3DDISPLAYMODE displayMode{};
        HRESULT modeHr = m_real->GetAdapterDisplayMode(Adapter, &displayMode);
        const UINT displayHz = SUCCEEDED(modeHr) ? displayMode.RefreshRate : 0;
        InterlockedExchange(&g_presentSyncDisplayHz, static_cast<LONG>(displayHz));

        D3DPRESENT_PARAMETERS originalParameters{};
        const bool haveParameters = pPresentationParameters != nullptr;
        if (haveParameters) {
            originalParameters = *pPresentationParameters;
        }
        UINT selectedInterval = haveParameters ? originalParameters.PresentationInterval : 0;
        const bool intervalChanged = haveParameters && ra3present::SelectVsyncInterval(
            requestVsync != 0,
            supportedIntervals,
            originalParameters.PresentationInterval,
            &selectedInterval);
        if (intervalChanged) {
            pPresentationParameters->PresentationInterval = selectedInterval;
        }

        Log("==================================================");
        Log("PRESENT SYNC CONFIG build=present-sync-2026-10-06-v1 ini=%s", g_iniPath);
        Log("vsyncRequested=%ld supportedIntervals=0x%08lX adapterMode=%ux%u@%uHz windowed=%u swapEffect=%u requestedInterval=0x%08lX selectedInterval=0x%08lX gate=%ld gateFps=%d",
            requestVsync,
            static_cast<unsigned long>(supportedIntervals),
            SUCCEEDED(modeHr) ? displayMode.Width : 0,
            SUCCEEDED(modeHr) ? displayMode.Height : 0,
            displayHz,
            haveParameters ? originalParameters.Windowed : 0,
            haveParameters ? originalParameters.SwapEffect : 0,
            haveParameters ? static_cast<unsigned long>(originalParameters.PresentationInterval) : 0,
            static_cast<unsigned long>(selectedInterval),
            InterlockedCompareExchange(&g_presentFrameGate, 0, 0),
            g_presentFrameGateFps);
        if (!requestVsync) {
            Log("PRESENT SYNC MODE: CONTROL / using application interval");
        } else if (!intervalChanged) {
            Log("PRESENT SYNC WARNING: vsync requested but D3DPRESENT_INTERVAL_ONE unsupported; application interval retained");
        } else {
            Log("PRESENT SYNC MODE: VSYNC / D3DPRESENT_INTERVAL_ONE requested");
        }

        HRESULT hr = m_real->CreateDevice(
            Adapter,
            DeviceType,
            hFocusWindow,
            BehaviorFlags,
            pPresentationParameters,
            ppReturnedDeviceInterface);

        bool usedForcedVsync = intervalChanged;
        if (FAILED(hr) && intervalChanged && haveParameters) {
            Log("PRESENT SYNC FALLBACK: forced interval CreateDevice failed hr=0x%08lX; retrying original parameters",
                static_cast<unsigned long>(hr));
            *pPresentationParameters = originalParameters;
            usedForcedVsync = false;
            hr = m_real->CreateDevice(
                Adapter,
                DeviceType,
                hFocusWindow,
                BehaviorFlags,
                pPresentationParameters,
                ppReturnedDeviceInterface);
        }

        const bool activeVsync = SUCCEEDED(hr) && usedForcedVsync;
        InterlockedExchange(&g_presentSyncActive, activeVsync ? 1 : 0);
        InterlockedExchange(&g_presentationVsyncEnabled, activeVsync ? 1 : 0);
        D3DPRESENT_PARAMETERS actualParameters{};
        bool haveActualParameters = false;
        if (SUCCEEDED(hr) && ppReturnedDeviceInterface && *ppReturnedDeviceInterface) {
            IDirect3DSwapChain9* swapChain = nullptr;
            if (SUCCEEDED((*ppReturnedDeviceInterface)->GetSwapChain(0, &swapChain)) && swapChain) {
                haveActualParameters = SUCCEEDED(swapChain->GetPresentParameters(&actualParameters));
                swapChain->Release();
            }
        }
        const UINT actualInterval = haveActualParameters
            ? actualParameters.PresentationInterval
            : (haveParameters ? pPresentationParameters->PresentationInterval : 0);
        InterlockedExchange(&g_presentSyncActualInterval, static_cast<LONG>(actualInterval));

        Log("Direct3D9::CreateDevice hr=0x%08lX device=%p presentGate=%ld fps=%d requestedInterval=0x%08lX actualInterval=0x%08lX activeVsync=%ld",
            static_cast<unsigned long>(hr),
            ppReturnedDeviceInterface ? *ppReturnedDeviceInterface : nullptr,
            InterlockedCompareExchange(&g_presentFrameGate, 0, 0),
            g_presentFrameGateFps,
            static_cast<unsigned long>(selectedInterval),
            static_cast<unsigned long>(actualInterval),
            InterlockedCompareExchange(&g_presentSyncActive, 0, 0));

        if (SUCCEEDED(hr) && ppReturnedDeviceInterface && *ppReturnedDeviceInterface) {
            SageOverlayOnDeviceCreated(hFocusWindow,*ppReturnedDeviceInterface);
            PatchDevicePresent(*ppReturnedDeviceInterface);
            if (g_uprisingPresentRouteObserverRequested) {
                const bool identityOk = g_uprisingEngineIdentityVerified ||
                    (g_gameBase != nullptr && VerifyUprising11EngineIdentity());
                if (identityOk) {
                    g_uprisingEngineIdentityVerified = 1;
                    PatchUprisingPresentExObserver(*ppReturnedDeviceInterface);
                } else {
                    InterlockedExchange(&g_uprisingPresentExQueryResult, static_cast<LONG>(E_ACCESSDENIED));
                    Log("UPRISING PresentEx route probe refused: exact 1.1 engine identity was not verifiable at device creation");
                }
            }
        }

        return hr;
    }

private:
    IDirect3D9* m_real;
    LONG m_refs;
};

static HMODULE FindGameModule() {
    struct ModuleCandidate {
        const char* moduleName;
        const GameAddressProfile* profile;
    };

    const ModuleCandidate modules[] = {
        { "ra3ep1_1.1.game", &kUprisingProfile },
        { "RA3EP1.exe", &kUprisingProfile },
        { "ra3ep1.exe", &kUprisingProfile },
        { "RA3_1.13.game", &kBaseRa3Profile },
        { "ra3_1.13.game", &kBaseRa3Profile },
        { "RA3.exe", &kBaseRa3Profile },
        { "ra3.exe", &kBaseRa3Profile },
        { "cnc3game.dat", &kCnc3Profile },
        { "cnc3game.exe", &kCnc3Profile },
        { "CNC3.exe", &kCnc3Profile },
        { "cnc3ep1.dat", &kKanesWrathProfile },
        { "cnc3ep1.exe", &kKanesWrathProfile },
        { "CNC3EP1.exe", &kKanesWrathProfile },
        { nullptr, nullptr }
    };

    for (int i = 0; modules[i].moduleName; ++i) {
        HMODULE mod = GetModuleHandleA(modules[i].moduleName);
        if (mod) {
            g_gameBase = mod;
            g_addr = *modules[i].profile;
            g_gameProfileName = g_addr.name;

            uint8_t bytes[6]{};
            if (ReadBytesSafe(VA(g_addr.localFrameLimiterCap), bytes, sizeof(bytes))) {
                if ((bytes[0] == 0x8B && (bytes[1] == 0x35 || bytes[1] == 0x3D)) ||
                    bytes[0] == 0xBE ||
                    bytes[0] == 0xBF) {
                    Log("Found game module %s profile=%s base=%p", modules[i].moduleName, g_addr.name, mod);
                    return mod;
                }
            }
        }
    }

    HMODULE mainMod = GetModuleHandleA(nullptr);
    if (mainMod) {
        g_gameBase = mainMod;
        const GameAddressProfile* profiles[] = {
            &kUprisingProfile,
            &kBaseRa3Profile,
            &kCnc3Profile,
            &kKanesWrathProfile
        };
        for (const GameAddressProfile* profile : profiles) {
            g_addr = *profile;
            g_gameProfileName = g_addr.name;
            uint8_t bytes[6]{};
            if (ReadBytesSafe(VA(g_addr.localFrameLimiterCap), bytes, sizeof(bytes))) {
                if ((bytes[0] == 0x8B && (bytes[1] == 0x35 || bytes[1] == 0x3D)) ||
                    bytes[0] == 0xBE ||
                    bytes[0] == 0xBF) {
                    Log("Found game module as main exe profile=%s base=%p", g_addr.name, mainMod);
                    return mainMod;
                }
            }
        }
    }

    g_gameBase = nullptr;
    return nullptr;
}

static bool PreflightUprisingTimingObserver() {
    if (!g_uprisingEngineIdentityVerified || !IsUprisingProfile()) {
        Log("UPRISING observer preflight failed: verified Uprising identity/profile required");
        return false;
    }

    uint8_t schedulerExpected[] = { 0x53, 0x55, 0x56, 0x8B, 0x74, 0x24, 0x10 };
    uint8_t phaseExpected[] = { 0x83, 0xEC, 0x2C, 0x53, 0x55, 0x56 };
    uint8_t writerExpected[] = { 0x01, 0x6F, 0x50, 0x51, 0xD9, 0x1C, 0x24 };
    uint8_t compareExpected[] = {
        0xA1, 0, 0, 0, 0, 0x3B, 0x50, 0x50
    };
    uint8_t scheduleExpected[] = {
        0x8B, 0x0D, 0, 0, 0, 0, 0x8B, 0x41, 0x50
    };
    *reinterpret_cast<uint32_t*>(&compareExpected[1]) = static_cast<uint32_t>(g_addr.schedulerObjectGlobal);
    *reinterpret_cast<uint32_t*>(&scheduleExpected[2]) = static_cast<uint32_t>(g_addr.schedulerObjectGlobal);

    struct Site { uintptr_t va; const uint8_t* bytes; size_t len; const char* label; };
    const Site sites[] = {
        { g_addr.schedulerFrameFunc, schedulerExpected, sizeof(schedulerExpected), "scheduler entry" },
        { g_addr.gameLogicUpdateFunc, phaseExpected, sizeof(phaseExpected), "phase update entry" },
        { g_addr.phase1FrameIncrement, writerExpected, sizeof(writerExpected), "logical frame writer" },
        { g_addr.taskFrameCompareRead, compareExpected, sizeof(compareExpected), "task eligibility read" },
        { g_addr.taskFrameScheduleRead, scheduleExpected, sizeof(scheduleExpected), "task reschedule read" }
    };

    for (const Site& site : sites) {
        uint8_t actual[16]{};
        if (!site.va || !ReadBytesSafe(VA(site.va), actual, site.len) ||
            memcmp(actual, site.bytes, site.len) != 0) {
            Log("UPRISING observer preflight failed at %08X (%s); no observer hooks installed",
                static_cast<unsigned>(site.va), site.label);
            return false;
        }
    }
    Log("UPRISING observer preflight passed: scheduler=%08X phase=%08X writer=%08X taskCompare=%08X taskSchedule=%08X",
        static_cast<unsigned>(g_addr.schedulerFrameFunc),
        static_cast<unsigned>(g_addr.gameLogicUpdateFunc),
        static_cast<unsigned>(g_addr.phase1FrameIncrement),
        static_cast<unsigned>(g_addr.taskFrameCompareRead),
        static_cast<unsigned>(g_addr.taskFrameScheduleRead));
    return true;
}

static void ConfigureUprisingTimingObserver() {
    g_uprisingTimingObserverRequested = IniInt("uprising_timing_observer", 0) != 0;
    g_uprisingPresentRouteObserverRequested = IsUprisingProfile() &&
        IniInt("uprising_present_route_observer", 0) != 0;
    if (IsUprisingProfile() && (g_uprisingTimingObserverRequested || g_uprisingPresentRouteObserverRequested)) {
        Log("UPRISING observer build=render-phase-observer-2026-10-13-v4 ini=%s timing=%d presentRoute=%d",
            g_iniPath, g_uprisingTimingObserverRequested, g_uprisingPresentRouteObserverRequested);
    }
    if (!IsUprisingProfile()) {
        g_uprisingObserverInstallOk = 0;
        return;
    }

    if (IniInt("uprising_experimental_dual_clock_30hz", 0)) {
        Log("UPRISING 30-Hz dual-clock REFUSED: no validated behavior-changing Uprising clock hook is included in this build");
    }
    if (!g_uprisingTimingObserverRequested) {
        g_uprisingObserverInstallOk = 0;
        if (g_uprisingPresentRouteObserverRequested) {
            Log("UPRISING Present route observer requested; D3D9 route hook status is reported separately");
        }
        return;
    }

    if (InterlockedCompareExchange(&g_uprisingIdentityChecked, 1, 0) == 0) {
        g_uprisingEngineIdentityVerified = VerifyUprising11EngineIdentity() ? 1 : 0;
    }
    if (!g_uprisingEngineIdentityVerified) {
        g_uprisingObserverInstallOk = 0;
        g_hookRa3SchedulerFrame = 0;
        g_hookRa3PhaseUpdate = 0;
        g_hookRa3Scheduler50RwProbe = 0;
        g_logRa3UpdateFrequency = 0;
        Log("UPRISING timing observer REFUSED: identity or signature preflight failed; no observer hooks installed");
        return;
    }

    LONG preflightState = InterlockedCompareExchange(&g_uprisingObserverPreflightState, 0, 0);
    if (preflightState == 0) {
        const bool passed = PreflightUprisingTimingObserver();
        InterlockedExchange(&g_uprisingObserverPreflightState, passed ? 1 : -1);
        preflightState = passed ? 1 : -1;
    }
    if (preflightState != 1) {
        g_uprisingObserverInstallOk = 0;
        g_hookRa3SchedulerFrame = 0;
        g_hookRa3PhaseUpdate = 0;
        g_hookRa3Scheduler50RwProbe = 0;
        g_logRa3UpdateFrequency = 0;
        Log("UPRISING timing observer REFUSED: identity or signature preflight failed; no observer hooks installed");
        return;
    }

    // Reuse the existing, instruction-preserving frequency wrappers and
    // +0x50 read/write probes, but only after exact Uprising 1.1 validation.
    g_logRa3UpdateFrequency = 1;
    g_logRa3UpdateFrequencyIntervalMs = 1000;
    g_hookRa3SchedulerFrame = 1;
    g_hookRa3PhaseUpdate = 1;
    g_hookRa3Scheduler50RwProbe = 1;
    g_logRa3Scheduler50RwProbe = 0;
    g_ra3Scheduler50RwStats[RA3_SCHED50_PHASE_INCREMENT].label = "frameWriter00527578";
    g_ra3Scheduler50RwStats[RA3_SCHED50_PHASE_INCREMENT].ghidraVA = g_addr.phase1FrameIncrement;
    g_ra3Scheduler50RwStats[RA3_SCHED50_TASK_COMPARE].label = "taskEligibility00527A21";
    g_ra3Scheduler50RwStats[RA3_SCHED50_TASK_COMPARE].ghidraVA = g_addr.taskFrameCompareRead;
    g_ra3Scheduler50RwStats[RA3_SCHED50_TASK_SCHEDULE].label = "taskReschedule00527AC1";
    g_ra3Scheduler50RwStats[RA3_SCHED50_TASK_SCHEDULE].ghidraVA = g_addr.taskFrameScheduleRead;
    Log("UPRISING timing observer requested: QPC summaries will separate scheduler, phase, frame, task-compare, task-reschedule, and successful Present call rates");
}

static bool PatchLocalMovToImm(uintptr_t ghidraVA, int value, const char* label) {
    if (!ghidraVA) {
        return false;
    }

    uint8_t* at = VA(ghidraVA);

    uint8_t immOpcode = 0;
    if (at[0] == 0x8B) {
        switch (at[1]) {
        case 0x05: immOpcode = 0xB8; break; // eax
        case 0x0D: immOpcode = 0xB9; break; // ecx
        case 0x15: immOpcode = 0xBA; break; // edx
        case 0x1D: immOpcode = 0xBB; break; // ebx
        case 0x2D: immOpcode = 0xBD; break; // ebp
        case 0x35: immOpcode = 0xBE; break; // esi
        case 0x3D: immOpcode = 0xBF; break; // edi
        default: break;
        }
    } else if (at[0] >= 0xB8 && at[0] <= 0xBF) {
        immOpcode = at[0];
    }

    if (!immOpcode) {
        uint8_t got[6]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("%s: expected mov r32,[abs] or mov r32,imm mismatch got=%02X %02X %02X %02X %02X %02X",
            label, got[0], got[1], got[2], got[3], got[4], got[5]);
        return false;
    }

    uint8_t patch[] = {
        immOpcode,
        static_cast<uint8_t>(value & 0xff),
        static_cast<uint8_t>((value >> 8) & 0xff),
        static_cast<uint8_t>((value >> 16) & 0xff),
        static_cast<uint8_t>((value >> 24) & 0xff),
        0x90
    };

    if (BytesEqual(at, patch, sizeof(patch))) {
        return true;
    }

    return WriteBytes(at, patch, sizeof(patch), label);
}

static bool PatchFrameLimiterCap(int cap) {
    return PatchLocalMovToImm(g_addr.localFrameLimiterCap, cap, "frame limiter cap patch");
}

static bool PatchFrameLimiterMin(int minValue) {
    return PatchLocalMovToImm(g_addr.localFrameLimiterMin, minValue, "frame limiter min patch");
}

static bool PatchLocalWaitScale(int perMille) {
    uint8_t* at = VA(g_addr.localWaitScaleInstr);

    if (perMille <= 0) {
        perMille = 1000;
    }

    float original = ReadF32(g_addr.originalWaitScale, 1.0f);
    g_waitScaleValue = original * (static_cast<float>(perMille) / 1000.0f);

    uint8_t patch[] = {
        0xD8, 0x0D,
        0, 0, 0, 0
    };
    *reinterpret_cast<uint32_t*>(&patch[2]) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_waitScaleValue));

    if (at[0] != 0xD8 || at[1] != 0x0D) {
        uint8_t got[6]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("wait scale: expected fmul mismatch got=%02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5]);
        return false;
    }

    Log("wait scale: original=%g patched=%g perMille=%d", original, g_waitScaleValue, perMille);
    return WriteBytes(at, patch, sizeof(patch), "wait scale patch");
}

static bool PatchCnc3WaitNumeratorScale(int perMille) {
    if (!g_addr.localWaitScaleInstr || !g_addr.originalWaitScale) {
        return false;
    }

    uint8_t* at = VA(g_addr.localWaitScaleInstr);

    if (perMille <= 0) {
        perMille = 1000;
    }

    // The KW wait-scale global is zero-filled when the module is first mapped
    // and is populated later by engine initialization. The proxy thread can
    // discover cnc3ep1.dat before that initialization completes. Never turn
    // that transient zero into the divisor used by the live wait loop; leave
    // the code untouched and let the watchdog retry on its next pass.
    float original = ReadF32(g_addr.originalWaitScale, 0.0f);
    if (!std::isfinite(original) || original <= 0.000001f) {
        static LONG deferLogged = 0;
        if (InterlockedCompareExchange(&deferLogged, 1, 0) == 0) {
            Log("C&C3 wait numerator deferred: source global %08X is not initialized (value=%g); wait instruction left vanilla",
                static_cast<unsigned>(g_addr.originalWaitScale), original);
        }
        return false;
    }

    g_waitScaleValue = original * (static_cast<float>(perMille) / 1000.0f);
    if (!std::isfinite(g_waitScaleValue) || g_waitScaleValue <= 0.000001f) {
        Log("C&C3 wait numerator refused: computed divisor invalid (source=%g scale=%d result=%g); wait instruction left vanilla",
            original, perMille, g_waitScaleValue);
        return false;
    }

    uint8_t patch[] = {
        0xD8, 0x3D,
        0, 0, 0, 0
    };
    *reinterpret_cast<uint32_t*>(&patch[2]) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_waitScaleValue));

    uint8_t got[6]{};
    ReadBytesSafe(at, got, sizeof(got));
    if (BytesEqual(got, patch, sizeof(patch))) {
        return true;
    }

    // Exact Kane's Wrath 1.03 / C&C3 1.10 wait-divisor operand signature.
    // The supported profiles carry distinct operands, so compare against the
    // profile's original operand and refuse any unrelated instruction.
    uint32_t expectedOperand = static_cast<uint32_t>(g_addr.originalWaitScale);
    uint32_t actualOperand = 0;
    memcpy(&actualOperand, &got[2], sizeof(actualOperand));
    if (got[0] != 0xD8 || got[1] != 0x3D || actualOperand != expectedOperand) {
        Log("C&C3 wait numerator: signature mismatch at %08X expected=D8 3D %02X %02X %02X %02X got=%02X %02X %02X %02X %02X %02X; site left unchanged",
            static_cast<unsigned>(g_addr.localWaitScaleInstr),
            static_cast<unsigned>(expectedOperand & 0xff),
            static_cast<unsigned>((expectedOperand >> 8) & 0xff),
            static_cast<unsigned>((expectedOperand >> 16) & 0xff),
            static_cast<unsigned>((expectedOperand >> 24) & 0xff),
            got[0], got[1], got[2], got[3], got[4], got[5]);
        return false;
    }

    Log("C&C3 wait numerator: original=%g patched=%g perMille=%d", original, g_waitScaleValue, perMille);
    return WriteBytes(at, patch, sizeof(patch), "C&C3 wait numerator patch");
}

static bool PatchLocalTimestepScale(int perMille) {
    uint8_t* at = VA(g_addr.localTimestepScaleInstr);

    if (perMille <= 0) {
        perMille = 1000;
    }

    float original = ReadF32(g_addr.originalTimestepScale, 1.0f);
    g_timestepScaleValue = original * (static_cast<float>(perMille) / 1000.0f);

    uint8_t patch[] = {
        0xF3, 0x0F, 0x59, 0x05,
        0, 0, 0, 0
    };
    *reinterpret_cast<uint32_t*>(&patch[4]) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_timestepScaleValue));

    if (at[0] != 0xF3 || at[1] != 0x0F || at[2] != 0x59 || at[3] != 0x05) {
        uint8_t got[8]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("timestep scale: expected mulss mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7]);
        return false;
    }

    Log("timestep scale: original=%g patched=%g perMille=%d", original, g_timestepScaleValue, perMille);
    if (BytesEqual(at, patch, sizeof(patch))) {
        return true;
    }
    return WriteBytes(at, patch, sizeof(patch), "timestep scale patch");
}

static bool PatchGameplayConversionFloat(uintptr_t ghidraVA, float expected, float replacement, const char* label) {
    if (!ghidraVA) {
        Log("%s: skipped, no profile address", label);
        return false;
    }

    float current = ReadF32(ghidraVA, std::numeric_limits<float>::quiet_NaN());
    if (!std::isfinite(current)) {
        Log("%s: current value is not finite at %08X", label, static_cast<unsigned>(ghidraVA));
        return false;
    }

    if (std::fabs(current - replacement) < 0.000001f) {
        return true;
    }

    if (std::fabs(current - expected) > 0.0005f) {
        Log("%s: expected %g at %08X but found %g; refusing conversion patch",
            label, expected, static_cast<unsigned>(ghidraVA), current);
        return false;
    }

    if (WriteBytes(VA(ghidraVA), &replacement, sizeof(replacement), label)) {
        InterlockedIncrement(&g_gameplayConversionPatchCount);
        Log("%s: %g -> %g at %08X", label, current, replacement, static_cast<unsigned>(ghidraVA));
        return true;
    }

    return false;
}

static bool PatchManualSpeedFloat(uintptr_t ghidraVA, float expected, float replacement, bool expectedAny, const char* label) {
    if (!ghidraVA) {
        return false;
    }

    if (ghidraVA < GHIDRA_BASE) {
        Log("%s: %08X is not a Ghidra VA; use the game's 00400000-based address", label, static_cast<unsigned>(ghidraVA));
        return false;
    }

    if (!std::isfinite(replacement)) {
        Log("%s: replacement is not finite", label);
        return false;
    }

    uint8_t* at = VA(ghidraVA);
    float current = 0.0f;
    if (!ReadF32PtrSafe(at, &current) || !std::isfinite(current)) {
        Log("%s: current value is not readable/finite at %08X", label, static_cast<unsigned>(ghidraVA));
        return false;
    }

    if (std::fabs(current - replacement) < 0.000001f) {
        return true;
    }

    if (!expectedAny && std::fabs(current - expected) > 0.0005f) {
        Log("%s: expected %g at %08X but found %g; refusing manual float patch",
            label, expected, static_cast<unsigned>(ghidraVA), current);
        return false;
    }

    if (WriteBytes(at, &replacement, sizeof(replacement), label)) {
        Log("%s: %g -> %g at %08X%s",
            label,
            current,
            replacement,
            static_cast<unsigned>(ghidraVA),
            expectedAny ? " (expected_any)" : "");
        return true;
    }

    return false;
}

static void Patch60GameplayConversionConstants() {
    if (!g_gameBase) {
        return;
    }

    if (g_addr.engineFamily != ENGINE_RA3 || g_selectedFpsPreset != 60) {
        return;
    }

    int targetFps = g_gameplayConversionTargetFps;
    if (targetFps < 30) {
        targetFps = 30;
    }
    if (targetFps > 240) {
        targetFps = 240;
    }

    float durationFramesPerMsec = static_cast<float>(targetFps) / 1000.0f;
    float secondsPerLogicFrame = 1.0f / static_cast<float>(targetFps);

    Log("60 gameplay conversion constants: targetFps=%d duration=%d velocity=%d logicFps=%d",
        targetFps,
        g_patchGameplayDurationConversion,
        g_patchGameplayVelocityConversion,
        g_patchGameplayLogicFpsConstant);

    if (g_patchGameplayDurationConversion) {
        PatchGameplayConversionFloat(
            g_addr.durationFramesPerMsecConst,
            0.03f,
            durationFramesPerMsec,
            "gameplay duration conversion patch");
    }

    if (g_patchGameplayVelocityConversion) {
        PatchGameplayConversionFloat(
            g_addr.secondsPerLogicFrameConst,
            1.0f / 30.0f,
            secondsPerLogicFrame,
            "gameplay velocity conversion patch");
    }

    if (g_patchGameplayLogicFpsConstant) {
        PatchGameplayConversionFloat(
            g_addr.logicFramesPerSecondConst,
            30.0f,
            static_cast<float>(targetFps),
            "gameplay logic fps constant patch");
    }
}

static void LoadGameplayConversionConfig() {
    g_patch60GameplayConversionConstants = IniInt("patch_60_gameplay_conversion_constants", 0);
    g_gameplayConversionTargetFps = IniInt("gameplay_conversion_target_fps", 60);
    g_patchGameplayDurationConversion = IniInt("patch_gameplay_duration_conversion", 1);
    g_patchGameplayVelocityConversion = IniInt("patch_gameplay_velocity_conversion", 1);
    g_patchGameplayLogicFpsConstant = IniInt("patch_gameplay_logic_fps_constant", 1);

    char mode[64]{};
    IniString("speed_fix_experiment", "none", mode, sizeof(mode));
    if (_stricmp(mode, "conversion_60") == 0) {
        g_patch60GameplayConversionConstants = 1;
        g_gameplayConversionTargetFps = 60;
        g_patchGameplayDurationConversion = 1;
        g_patchGameplayVelocityConversion = 1;
        g_patchGameplayLogicFpsConstant = 1;
    }
}

static void ApplyManualFloatSpeedFixPatches() {
    if (!g_patchManualFloatSpeedFix) {
        return;
    }

    if (g_addr.engineFamily != ENGINE_RA3 || g_selectedFpsPreset != 60) {
        Log("manual float speed fix: skipped profile=%s preset=%d", g_gameProfileName, g_selectedFpsPreset);
        return;
    }

    int count = g_manualFloatSpeedPatchCount;
    if (count < 0) {
        count = 0;
    }
    if (count > 16) {
        count = 16;
    }

    for (int i = 0; i < count; ++i) {
        char key[64]{};
        sprintf_s(key, "manual_float_patch%d_addr", i);
        uintptr_t addr = static_cast<uintptr_t>(IniU32(key, 0));
        if (!addr) {
            continue;
        }

        sprintf_s(key, "manual_float_patch%d_expected", i);
        float expected = IniFloat(key, 0.0f);

        sprintf_s(key, "manual_float_patch%d_expected_any", i);
        bool expectedAny = IniInt(key, 0) != 0;

        sprintf_s(key, "manual_float_patch%d_value", i);
        float value = IniFloat(key, 0.0f);

        char label[96]{};
        sprintf_s(label, "manual float speed patch %d", i);
        PatchManualSpeedFloat(addr, expected, value, expectedAny, label);
    }
}

static void RestoreGameplayConversionConstantsIfDisabled() {
    if (!g_gameBase) {
        return;
    }

    if (g_addr.engineFamily != ENGINE_RA3) {
        return;
    }

    if (g_selectedFpsPreset == 60 && g_patch60GameplayConversionConstants) {
        return;
    }

    PatchGameplayConversionFloat(
        g_addr.durationFramesPerMsecConst,
        0.06f,
        0.03f,
        "gameplay duration conversion restore");
    PatchGameplayConversionFloat(
        g_addr.secondsPerLogicFrameConst,
        1.0f / 60.0f,
        1.0f / 30.0f,
        "gameplay velocity conversion restore");
    PatchGameplayConversionFloat(
        g_addr.logicFramesPerSecondConst,
        60.0f,
        30.0f,
        "gameplay logic fps constant restore");
}

static bool Patch60VisualAnimationTimestep(int perMille) {
    if (InterlockedCompareExchange(&g_visualAnimationTimestepPatched, 0, 0)) {
        return true;
    }

    if (g_addr.engineFamily != ENGINE_RA3 || g_selectedFpsPreset != 60) {
        Log("60 visual animation timestep: skipped profile=%s preset=%d", g_gameProfileName, g_selectedFpsPreset);
        return false;
    }

    if (perMille < 250) {
        perMille = 250;
    }
    if (perMille > 1000) {
        perMille = 1000;
    }

    Log("60 visual animation timestep: applying perMille=%d", perMille);
    bool patched = PatchLocalTimestepScale(perMille);
    if (patched) {
        InterlockedExchange(&g_visualAnimationTimestepPatched, 1);
    }
    return patched;
}

static bool Patch60RuntimeRenderElapsedScale(int perMille) {
    if (InterlockedCompareExchange(&g_runtimeRenderElapsedScalePatched, 0, 0)) {
        return true;
    }

    if (g_addr.engineFamily != ENGINE_RA3 || g_selectedFpsPreset != 60 || !g_addr.renderElapsedSubInstr) {
        Log(
            "60 runtime render elapsed scale: skipped profile=%s preset=%d target=%08X",
            g_gameProfileName,
            g_selectedFpsPreset,
            static_cast<unsigned>(g_addr.renderElapsedSubInstr)
        );
        return false;
    }

    if (perMille < 100) {
        perMille = 100;
    }
    if (perMille > 1000) {
        perMille = 1000;
    }

    g_runtimeRenderElapsedScalePerMille = perMille;
    g_runtimeRenderElapsedScaleValue = static_cast<float>(perMille) / 1000.0f;

    uint8_t* target = VA(g_addr.renderElapsedSubInstr);
    uint8_t expected[] = { 0xF3, 0x0F, 0x5C, 0x46, 0x50 }; // subss xmm0,[esi+50h]
    if (target[0] == 0xE9) {
        InterlockedExchange(&g_runtimeRenderElapsedScalePatched, 1);
        return true;
    }
    if (!BytesEqual(target, expected, sizeof(expected))) {
        uint8_t got[5]{};
        ReadBytesSafe(target, got, sizeof(got));
        Log(
            "60 runtime render elapsed scale: expected mismatch got=%02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4]
        );
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("60 runtime render elapsed scale: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0xFF; // inc dword ptr [&g_runtimeRenderElapsedScaleHitCount]
    *p++ = 0x05;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_runtimeRenderElapsedScaleHitCount));
    p += 4;

    memcpy(p, expected, sizeof(expected));
    p += sizeof(expected);

    *p++ = 0xF3; // mulss xmm0,[&g_runtimeRenderElapsedScaleValue]
    *p++ = 0x0F;
    *p++ = 0x59;
    *p++ = 0x05;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_runtimeRenderElapsedScaleValue));
    p += 4;

    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) =
        static_cast<int32_t>((target + sizeof(expected)) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, p - cave);

    Log(
        "60 runtime render elapsed scale: applying perMille=%d value=%g target=%p cave=%p",
        perMille,
        g_runtimeRenderElapsedScaleValue,
        target,
        cave
    );

    if (!WriteJmp(target, cave, sizeof(expected), "60 runtime render elapsed scale patch")) {
        VirtualFree(cave, 0, MEM_RELEASE);
        return false;
    }

    InterlockedExchange(&g_runtimeRenderElapsedScalePatched, 1);
    return true;
}

void __fastcall HookSchedulerFrame(void* self, void*, int frame) {
    int scaled = frame;
    int scale = g_schedulerFrameArgScalePerMille;
    uintptr_t schedulerCaller = 0;
    LONG previousUprisingTraceIndex = g_uprisingCurrentSchedulerTraceIndex;
    LONG uprisingTraceIndex = -1;
    LONG uprisingTraceCallId = 0;

    if (g_uprisingTimingObserverRequested && g_uprisingEngineIdentityVerified) {
        uprisingTraceCallId = InterlockedIncrement(&g_uprisingSchedulerTraceCallId);
        uprisingTraceIndex = (uprisingTraceCallId - 1) % kUprisingSchedulerTraceSlots;
        UprisingSchedulerTraceRecord& record = g_uprisingSchedulerTrace[uprisingTraceIndex];
        InterlockedExchange(&record.complete, 0);
        InterlockedExchange(&record.callId, 0);
        InterlockedExchange(&record.inputPhase, frame);
        InterlockedExchange(&record.phaseCount, 0);
        InterlockedExchange(&record.packedPhases, 0);
        InterlockedExchange(&record.callId, uprisingTraceCallId);
        g_uprisingCurrentSchedulerTraceIndex = uprisingTraceIndex;
    }

    InterlockedIncrement(&g_schedulerCallCount);
    if (g_hookRa3SchedulerFrame || g_logRa3SchedulerPhaseTrace) {
        schedulerCaller = RA3_HOOK_RETURN_ADDRESS_VA();
    }
    if (g_hookRa3SchedulerFrame) {
        InterlockedIncrement(&g_ra3SchedulerFrameFrequencyCount);
        RecordRa3FrequencyBucket(g_ra3SchedulerFrameBuckets, 16, static_cast<uintptr_t>(frame));
        RecordRa3FrequencyBucket(g_ra3SchedulerCallerBuckets, 16, schedulerCaller);
    }
    g_lastSchedulerFrame = frame;

    if (scale > 0 && scale != 1000 && frame > 1) {
        int64_t v = static_cast<int64_t>(frame) * scale;
        scaled = static_cast<int>((v + 999) / 1000);
        if (scaled < 1) {
            scaled = 1;
        }
    }

    g_lastVirtualSchedulerFrame = scaled;
    if (g_logRa3SchedulerPhaseTrace) {
        LONG slot = InterlockedIncrement(&g_ra3SchedulerPhaseTraceLogCount);
        if (slot <= g_maxRa3SchedulerPhaseTraceLogs) {
            LONG seq = InterlockedIncrement(&g_ra3SchedulerPhaseTraceSequence);
            BeginRa3SchedulerPhaseTrace(seq, schedulerCaller, frame, scaled);
        }
    }

    g_originalSchedulerFrame(self, scaled);

    if (uprisingTraceIndex >= 0) {
        UprisingSchedulerTraceRecord& record = g_uprisingSchedulerTrace[uprisingTraceIndex];
        if (InterlockedCompareExchange(&record.callId, 0, 0) == uprisingTraceCallId) {
            InterlockedExchange(&record.complete, 1);
        }
        g_uprisingCurrentSchedulerTraceIndex = previousUprisingTraceIndex;
    }

    EndRa3SchedulerPhaseTrace();
}

static bool HookSchedulerFrameArgScale(int perMille) {
    if (g_originalSchedulerFrame) {
        g_schedulerFrameArgScalePerMille = perMille;
        return true;
    }

    if (perMille <= 0) {
        perMille = 1000;
    }

    g_schedulerFrameArgScalePerMille = perMille;

    uint8_t* target = VA(g_addr.schedulerFrameFunc);
    uint8_t expected[] = {
        0x53,
        0x55,
        0x56,
        0x8B, 0x74, 0x24, 0x10
    };

    if (!BytesEqual(target, expected, sizeof(expected))) {
        uint8_t got[7]{};
        ReadBytesSafe(target, got, sizeof(got));
        Log("scheduler frame arg scale: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6]);
        return false;
    }

    return CreateTrampoline(
        target,
        reinterpret_cast<void*>(&HookSchedulerFrame),
        sizeof(expected),
        "scheduler frame arg scale hook",
        reinterpret_cast<void**>(&g_originalSchedulerFrame)
    );
}

extern "C" __declspec(noinline)
int __stdcall VirtualizeSchedulerFrameFor120(int frame) {
    InterlockedIncrement(&g_splitSchedulerCallCount);
    int previousIncoming = g_lastSchedulerFrame;
    g_lastSchedulerFrame = frame;

    int scale = g_schedulerFrameArgScalePerMille;
    if (scale <= 0) {
        scale = 1000;
    }

    if (frame <= 1 || frame < previousIncoming) {
        g_lastVirtualSchedulerFrame = frame;
        return frame;
    }

    int scaled = frame;
    if (scale != 1000) {
        int64_t v = static_cast<int64_t>(frame) * scale;
        scaled = static_cast<int>((v + 999) / 1000);
        if (scaled < 1) {
            scaled = 1;
        }
    }

    if (scaled < g_lastVirtualSchedulerFrame && frame >= previousIncoming) {
        scaled = g_lastVirtualSchedulerFrame;
    }

    g_lastVirtualSchedulerFrame = scaled;
    return scaled;
}

static bool WriteSchedulerSplitCave(uintptr_t patchVA, const uint8_t* expected, size_t expectedLen,
                                    bool includeExtraCount, const char* label) {
    uint8_t* at = VA(patchVA);

    if (at[0] == 0xE9) {
        Log("%s: already patched", label);
        return true;
    }

    if (!BytesEqual(at, expected, expectedLen)) {
        uint8_t got[20]{};
        size_t gotLen = expectedLen < sizeof(got) ? expectedLen : sizeof(got);
        ReadBytesSafe(at, got, gotLen);
        Log("%s: expected mismatch first=%02X %02X %02X %02X", label, got[0], got[1], got[2], got[3]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 96, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("%s: cave alloc failed err=%lu", label, GetLastError());
        return false;
    }

    uint8_t* p = cave;

    if (includeExtraCount) {
        *p++ = 0x01; // add [ebp+58h], ebx
        *p++ = 0x5D;
        *p++ = 0x58;
    }

    *p++ = 0x56; // push esi
    *p++ = 0xB8; // mov eax, &VirtualizeSchedulerFrameFor120
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&VirtualizeSchedulerFrameFor120));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x50; // push eax

    *p++ = 0x8B; // mov ecx,[00CF5C18]
    *p++ = 0x0D;
    *reinterpret_cast<uint32_t*>(p) = 0x00CF5C18;
    p += 4;
    *p++ = 0x8B; // mov edx,[ecx]
    *p++ = 0x11;
    *p++ = 0x8B; // mov eax,[edx+34h]
    *p++ = 0x42;
    *p++ = 0x34;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;

    *p++ = 0xE9; // jmp back
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + expectedLen) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("%s: cave=%p len=%zu", label, cave, expectedLen);
    return WriteJmp(at, cave, expectedLen, label);
}

static bool PatchSchedulerSplitFor120() {
    uint8_t primaryExpected[] = {
        0x8B, 0x0D, 0x18, 0x5C, 0xCF, 0x00,
        0x8B, 0x11,
        0x8B, 0x42, 0x34,
        0x56,
        0xFF, 0xD0
    };

    uint8_t extraExpected[] = {
        0x01, 0x5D, 0x58,
        0x8B, 0x0D, 0x18, 0x5C, 0xCF, 0x00,
        0x8B, 0x11,
        0x8B, 0x42, 0x34,
        0x56,
        0xFF, 0xD0
    };

    bool a = WriteSchedulerSplitCave(
        VA_SCHEDULER_PRIMARY_UPDATE_CALL,
        primaryExpected,
        sizeof(primaryExpected),
        false,
        "120 split scheduler primary update"
    );

    bool b = WriteSchedulerSplitCave(
        VA_SCHEDULER_EXTRA_UPDATE_CALL,
        extraExpected,
        sizeof(extraExpected),
        true,
        "120 split scheduler extra update"
    );

    return a && b;
}

extern "C" __declspec(noinline)
int __stdcall ShouldRunSchedulerUpdateFor120() {
    if (g_cadenceGameplayOnly) {
        DWORD now = GetTickCount();
        DWORD lastSignal = g_lastGameplaySignalTick;
        LONG signals = InterlockedCompareExchange(&g_cadenceGameplaySignalCount, 0, 0);
        int threshold = g_cadenceGameplaySignalThreshold;
        int timeoutMs = g_cadenceGameplaySignalTimeoutMs;

        if (threshold < 1) {
            threshold = 1;
        }
        if (timeoutMs < 100) {
            timeoutMs = 100;
        }

        bool armed = signals >= threshold && lastSignal != 0 && (now - lastSignal) <= static_cast<DWORD>(timeoutMs);
        InterlockedExchange(&g_cadenceGameplayArmed, armed ? 1 : 0);

        if (!armed) {
            InterlockedIncrement(&g_cadenceSchedulerCallCount);
            return 1;
        }
    }

    int denominator = g_schedulerUpdateDenominator;
    if (denominator < 1) {
        denominator = 1;
    }
    if (denominator > 1000) {
        denominator = 1000;
    }

    int numerator = g_schedulerUpdateNumerator;
    if (numerator < 0) {
        numerator = 0;
    }
    if (numerator > denominator) {
        numerator = denominator;
    }

    LONG c = InterlockedIncrement(&g_schedulerCadenceCounter) - 1;
    bool run = (numerator >= denominator) || ((c % denominator) < numerator);
    if (run) {
        InterlockedIncrement(&g_cadenceSchedulerCallCount);
        return 1;
    }

    InterlockedIncrement(&g_cadenceSchedulerSkipCount);
    return 0;
}

extern "C" __declspec(noinline)
int __stdcall ShouldRunCnc3SimulationUpdate() {
    InterlockedIncrement(&g_cnc3SimCallCount);

    if (!g_cnc3SimCadenceEnabled) {
        InterlockedIncrement(&g_cnc3SimRunCount);
        return 1;
    }

    int denominator = g_cnc3SimUpdateDenominator;
    if (denominator < 1) {
        denominator = 1;
    }
    if (denominator > 1000) {
        denominator = 1000;
    }

    int numerator = g_cnc3SimUpdateNumerator;
    if (numerator < 0) {
        numerator = 0;
    }
    if (numerator > denominator) {
        numerator = denominator;
    }

    LONG c = InterlockedIncrement(&g_cnc3SimCadenceCounter) - 1;
    bool run = (numerator >= denominator) || ((c % denominator) < numerator);
    if (run) {
        InterlockedIncrement(&g_cnc3SimRunCount);
        return 1;
    }

    InterlockedIncrement(&g_cnc3SimSkipCount);
    return 0;
}

static bool WriteCnc3SimulationCadenceCave(uintptr_t patchVA, const char* label) {
    if (!patchVA || !g_addr.schedulerObjectGlobal) {
        return false;
    }

    uint8_t* at = VA(patchVA);
    uint8_t expected[] = {
        0x8B, 0x0D, 0, 0, 0, 0,
        0x8B, 0x01,
        0x57,
        0xFF, 0x50, 0x34
    };
    *reinterpret_cast<uint32_t*>(&expected[2]) = static_cast<uint32_t>(g_addr.schedulerObjectGlobal);

    if (at[0] == 0xE9) {
        Log("%s: already patched", label);
        return true;
    }

    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[16]{};
        ReadBytesSafe(at, got, sizeof(expected));
        Log("%s: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            label,
            got[0], got[1], got[2], got[3], got[4], got[5],
            got[6], got[7], got[8], got[9], got[10], got[11]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("%s: cave alloc failed err=%lu", label, GetLastError());
        return false;
    }

    uint8_t* p = cave;

    *p++ = 0xB8; // mov eax, &ShouldRunCnc3SimulationUpdate
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&ShouldRunCnc3SimulationUpdate));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x85; // test eax,eax
    *p++ = 0xC0;
    *p++ = 0x0F; // jz skip
    *p++ = 0x84;
    uint8_t* jzRel = p;
    p += 4;

    *p++ = 0x8B; // mov ecx,[schedulerObjectGlobal]
    *p++ = 0x0D;
    *reinterpret_cast<uint32_t*>(p) = static_cast<uint32_t>(g_addr.schedulerObjectGlobal);
    p += 4;
    *p++ = 0x8B; // mov eax,[ecx]
    *p++ = 0x01;
    *p++ = 0x57; // push edi
    *p++ = 0xFF; // call dword ptr [eax+34h]
    *p++ = 0x50;
    *p++ = 0x34;

    uint8_t* skip = p;
    *reinterpret_cast<int32_t*>(jzRel) = static_cast<int32_t>(skip - (jzRel + 4));

    *p++ = 0xE9; // jmp back
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("%s: cave=%p cadence=%d/%d",
        label,
        cave,
        g_cnc3SimUpdateNumerator,
        g_cnc3SimUpdateDenominator);
    return WriteJmp(at, cave, sizeof(expected), label);
}

static bool PatchCnc3SimulationCadence() {
    bool a = WriteCnc3SimulationCadenceCave(
        g_addr.schedulerPrimaryUpdateCall,
        "C&C3 simulation cadence primary update"
    );

    bool b = WriteCnc3SimulationCadenceCave(
        g_addr.schedulerExtraUpdateCall,
        "C&C3 simulation cadence extra update"
    );

    return a && b;
}

extern "C" __declspec(noinline)
int __stdcall ShouldRunPhase1LogicFor120() {
    if (g_cadenceGameplayOnly) {
        DWORD now = GetTickCount();
        DWORD lastSignal = g_lastGameplaySignalTick;
        LONG signals = InterlockedCompareExchange(&g_cadenceGameplaySignalCount, 0, 0);
        int threshold = g_cadenceGameplaySignalThreshold;
        int timeoutMs = g_cadenceGameplaySignalTimeoutMs;

        if (threshold < 1) {
            threshold = 1;
        }
        if (timeoutMs < 100) {
            timeoutMs = 100;
        }

        bool armed = signals >= threshold && lastSignal != 0 && (now - lastSignal) <= static_cast<DWORD>(timeoutMs);
        InterlockedExchange(&g_cadenceGameplayArmed, armed ? 1 : 0);

        if (!armed) {
            InterlockedIncrement(&g_phase1LogicRunCount);
            return 1;
        }
    }

    int denominator = g_phase1UpdateDenominator;
    if (denominator < 1) {
        denominator = 1;
    }
    if (denominator > 1000) {
        denominator = 1000;
    }

    int numerator = g_phase1UpdateNumerator;
    if (numerator < 0) {
        numerator = 0;
    }
    if (numerator > denominator) {
        numerator = denominator;
    }

    bool run = numerator >= denominator;
    if (!run && numerator > 0) {
        LONG accumulator = InterlockedExchangeAdd(&g_phase1CadenceAccumulator, numerator) + numerator;
        if (accumulator >= denominator) {
            InterlockedExchangeAdd(&g_phase1CadenceAccumulator, -denominator);
            run = true;
        }
    }

    if (run) {
        InterlockedIncrement(&g_phase1LogicRunCount);
        return 1;
    }

    InterlockedIncrement(&g_phase1LogicDowngradeCount);
    return 0;
}

void __fastcall Hook_GameLogicUpdate(void* self, void*, int phase) {
    int effectivePhase = phase;
    uintptr_t phaseCaller = 0;

    if (g_uprisingTimingObserverRequested && g_uprisingEngineIdentityVerified) {
        const int phaseBucket = uprising_timing::PhaseArgumentBucket(phase);
        if (phaseBucket >= 0) {
            InterlockedIncrement(&g_uprisingPhaseArgCounts[phaseBucket]);
        }
        LONG traceIndex = g_uprisingCurrentSchedulerTraceIndex;
        if (traceIndex >= 0 && traceIndex < kUprisingSchedulerTraceSlots) {
            UprisingSchedulerTraceRecord& record = g_uprisingSchedulerTrace[traceIndex];
            LONG phaseIndex = InterlockedIncrement(&record.phaseCount) - 1;
            if (phaseIndex >= 0 && phaseIndex < 8 && phase >= 0 && phase <= 7) {
                InterlockedExchangeAdd(&record.packedPhases, static_cast<LONG>(phase << (phaseIndex * 4)));
            }
        }
        LONG sequenceIndex = InterlockedIncrement(&g_uprisingPhaseSequenceCount) - 1;
        InterlockedExchange(&g_uprisingPhaseSequence[sequenceIndex % 128], phase);
        if (phase == 1) {
            InterlockedIncrement(&g_uprisingPhase1CallCount);
        }
    }

    if (g_hookRa3PhaseUpdate || g_hookRa3PhaseScopeClockProbe ||
        g_logRa3SchedulerPhaseTrace || g_hookRa3InnerTiming) {
        phaseCaller = RA3_HOOK_RETURN_ADDRESS_VA();
    }

    if (g_hookRa3PhaseUpdate) {
        InterlockedIncrement(&g_ra3PhaseUpdateFrequencyCount);
        RecordRa3FrequencyBucket(g_ra3PhaseBuckets, 8, static_cast<uintptr_t>(phase));
        RecordRa3FrequencyBucket(g_ra3PhaseCallerBuckets, 16, phaseCaller);
    }
    RecordRa3SchedulerPhaseTracePhase(phase, phaseCaller);

    bool use60Cadence =
        g_selectedFpsPreset == 60 &&
        g_patch60GameLogicCadence &&
        phase == 1;

    if (use60Cadence) {
        InterlockedIncrement(&g_phase1LogicCallCount);
        InterlockedIncrement(&g_phase1CadenceIndex);

        bool shouldAdvance = ShouldRunPhase1LogicFor120() != 0;
        if (shouldAdvance) {
            InterlockedIncrement(&g_phase1AllowCount);
        } else {
            InterlockedIncrement(&g_phase1SkipIntentCount);
        }

        bool previousInPhase1 = g_inRa3Phase1Update;
        bool previousShouldAdvance = g_currentPhase1ShouldAdvanceGameLogic;
        int previousPhaseArg = g_currentRa3PhaseArg;
        uintptr_t previousPhaseCaller = g_currentRa3PhaseCaller;
        int previousFrameGroup = g_currentRa3FrameGroup;
        g_inRa3Phase1Update = true;
        g_currentPhase1ShouldAdvanceGameLogic = shouldAdvance;
        g_currentRa3PhaseArg = phase;
        g_currentRa3PhaseCaller = phaseCaller;
        g_currentRa3FrameGroup = Ra3FrameGroupForPhase(phase);

        Ra3ClockFieldSnapshot clockSnapshot[16]{};
        uint32_t clockSchedulerObj = 0;
        int clockSnapshotCount = CaptureRa3SchedulerClockFieldSnapshot(
            clockSnapshot,
            16,
            &clockSchedulerObj
        );

        uint32_t scheduler50RollbackObj = 0;
        uint32_t scheduler50Before = 0;
        bool scheduler50RollbackValid = false;
        if (g_patchRa3Scheduler50Rollback && g_addr.schedulerObjectGlobal) {
            if (ReadU32Safe(VA(g_addr.schedulerObjectGlobal), &scheduler50RollbackObj) &&
                scheduler50RollbackObj &&
                ReadU32Safe(reinterpret_cast<uint8_t*>(scheduler50RollbackObj + 0x50), &scheduler50Before)) {
                scheduler50RollbackValid = true;
            }
        }

        g_lastVirtualSchedulerFrame = phase;
        g_originalGameLogicUpdate(self, phase);
        InterlockedIncrement(&g_phase1OriginalCallCount);

        if (g_patchRa3Scheduler50Rollback && scheduler50RollbackValid) {
            uint32_t scheduler50After = 0;
            bool restored = false;
            bool readAfter = ReadU32Safe(
                reinterpret_cast<uint8_t*>(scheduler50RollbackObj + 0x50),
                &scheduler50After
            );
            const char* rollbackReason = "restore";
            InterlockedIncrement(&g_scheduler50RollbackAttemptCount);
            if (!readAfter) {
                rollbackReason = "read_after_fail";
                InterlockedIncrement(&g_scheduler50RollbackSkipReadAfterFailCount);
            } else if (g_currentPhase1ShouldAdvanceGameLogic) {
                rollbackReason = "not_skip_intent";
                InterlockedIncrement(&g_scheduler50RollbackSkipNotSkipIntentCount);
            } else if (scheduler50Before == 0) {
                rollbackReason = "before_zero";
                InterlockedIncrement(&g_scheduler50RollbackSkipBeforeZeroCount);
            } else if (scheduler50After != scheduler50Before + 1) {
                rollbackReason = "delta_not_1";
                InterlockedIncrement(&g_scheduler50RollbackSkipDeltaNotOneCount);
            } else {
                restored = WriteU32Safe(
                    reinterpret_cast<uint8_t*>(scheduler50RollbackObj + 0x50),
                    scheduler50Before
                );
                if (!restored) {
                    rollbackReason = "write_fail";
                    InterlockedIncrement(&g_scheduler50RollbackSkipWriteFailCount);
                }
            }

            if (restored) {
                InterlockedIncrement(&g_scheduler50RollbackRestoreCount);
            } else {
                InterlockedIncrement(&g_scheduler50RollbackSkipCount);
            }

            if (g_logRa3Scheduler50Rollback) {
                LONG slot = InterlockedIncrement(&g_scheduler50RollbackLogCount);
                if (slot <= g_maxScheduler50RollbackLogs) {
                    Log(
                        "ra3sched50-rollback owner=%08X before=%08X after=%08X restored=%d readAfter=%d allowIntent=%d phase=%d reason=%s",
                        scheduler50RollbackObj,
                        scheduler50Before,
                        scheduler50After,
                        restored ? 1 : 0,
                        readAfter ? 1 : 0,
                        g_currentPhase1ShouldAdvanceGameLogic ? 1 : 0,
                        phase,
                        rollbackReason
                    );
                }
            }
        }

        RecordRa3SchedulerClockFieldDeltas(
            clockSnapshot,
            clockSnapshotCount,
            clockSchedulerObj,
            phaseCaller
        );

        g_currentPhase1ShouldAdvanceGameLogic = previousShouldAdvance;
        g_inRa3Phase1Update = previousInPhase1;
        g_currentRa3PhaseArg = previousPhaseArg;
        g_currentRa3PhaseCaller = previousPhaseCaller;
        g_currentRa3FrameGroup = previousFrameGroup;
        return;
    }

    if (g_selectedFpsPreset == 120 && g_diag120Mode == MODE_120_PHASE1_CLOCK_GATE && phase == 1) {
        InterlockedIncrement(&g_phase1LogicCallCount);
    } else if (g_selectedFpsPreset == 120 && g_diag120Mode == MODE_120_PHASE1_CADENCE && phase == 1) {
        InterlockedIncrement(&g_phase1LogicCallCount);
        if (!ShouldRunPhase1LogicFor120()) {
            if (g_phase1SkipInsteadOfDowngrade) {
                g_lastVirtualSchedulerFrame = -1;
                return;
            }
            effectivePhase = 0;
        }
    }

    g_lastVirtualSchedulerFrame = effectivePhase;
    bool previousInPhase1 = g_inRa3Phase1Update;
    bool previousShouldAdvance = g_currentPhase1ShouldAdvanceGameLogic;
    int previousPhaseArg = g_currentRa3PhaseArg;
    uintptr_t previousPhaseCaller = g_currentRa3PhaseCaller;
    int previousFrameGroup = g_currentRa3FrameGroup;
    g_inRa3Phase1Update = (effectivePhase == 1);
    g_currentPhase1ShouldAdvanceGameLogic = true;
    g_currentRa3PhaseArg = effectivePhase;
    g_currentRa3PhaseCaller = phaseCaller;
    g_currentRa3FrameGroup = Ra3FrameGroupForPhase(effectivePhase);
    g_originalGameLogicUpdate(self, effectivePhase);
    g_currentPhase1ShouldAdvanceGameLogic = previousShouldAdvance;
    g_inRa3Phase1Update = previousInPhase1;
    g_currentRa3PhaseArg = previousPhaseArg;
    g_currentRa3PhaseCaller = previousPhaseCaller;
    g_currentRa3FrameGroup = previousFrameGroup;
}

extern "C" __declspec(noinline)
int __stdcall ShouldAdvancePhase1ClockFor120() {
    if ((g_selectedFpsPreset == 120 && g_diag120Mode == MODE_120_PHASE1_CLOCK_GATE) ||
        (g_selectedFpsPreset == 60 && g_patch60Phase1ClockGate)) {
        InterlockedIncrement(&g_phase1LogicCallCount);
        return ShouldRunPhase1LogicFor120();
    }

    InterlockedIncrement(&g_phase1LogicRunCount);
    return 1;
}

static bool PatchPhase1ClockGateFor120() {
    if (!g_addr.phase1FrameIncrement) {
        Log("120 phase1 clock gate: no phase1 increment address for profile=%s", g_gameProfileName);
        return false;
    }

    uint8_t* at = VA(g_addr.phase1FrameIncrement);

    if (at[0] == 0xE9) {
        Log("120 phase1 clock gate: already patched");
        return true;
    }

    uint8_t expected[] = {
        0x01, 0x6F, 0x50,       // add [edi+50h], ebp
        0x51,                   // push ecx
        0xD9, 0x1C, 0x24        // fstp dword ptr [esp]
    };

    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[7]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("120 phase1 clock gate: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("120 phase1 clock gate: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x50; // push eax
    *p++ = 0x51; // push ecx
    *p++ = 0x52; // push edx
    *p++ = 0xB8; // mov eax, &ShouldAdvancePhase1ClockFor120
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&ShouldAdvancePhase1ClockFor120));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0xA3; // mov [&g_phase1ClockGateDecision], eax
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_phase1ClockGateDecision));
    p += 4;
    *p++ = 0x5A; // pop edx
    *p++ = 0x59; // pop ecx
    *p++ = 0x58; // pop eax
    *p++ = 0x83; // cmp dword ptr [&g_phase1ClockGateDecision], 0
    *p++ = 0x3D;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_phase1ClockGateDecision));
    p += 4;
    *p++ = 0x00;
    *p++ = 0x74; // jz use_zero_timestep
    uint8_t* jzRel = p++;

    *p++ = 0x01; // add [edi+50h], ebp
    *p++ = 0x6F;
    *p++ = 0x50;
    *p++ = 0xEB; // jmp push_timestep
    uint8_t* jmpPushRel = p++;

    uint8_t* useZeroTimestep = p;
    *jzRel = static_cast<uint8_t>(useZeroTimestep - (jzRel + 1));

    if (g_phase1ClockGateZeroTimestep) {
        *p++ = 0xDD; // fstp st(0) ; discard the FLD1 from the original path
        *p++ = 0xD8;
        *p++ = 0xD9; // fldz
        *p++ = 0xEE;
    }

    uint8_t* pushTimestep = p;
    *jmpPushRel = static_cast<uint8_t>(pushTimestep - (jmpPushRel + 1));

    *p++ = 0x51; // push ecx
    *p++ = 0xD9; // fstp dword ptr [esp]
    *p++ = 0x1C;
    *p++ = 0x24;

    *p++ = 0xE9; // jmp back
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("120 phase1 clock gate: cave=%p cadence=%d/%d zeroTimestep=%d",
        cave,
        g_phase1UpdateNumerator,
        g_phase1UpdateDenominator,
        g_phase1ClockGateZeroTimestep);
    return WriteJmp(at, cave, sizeof(expected), "120 phase1 clock gate");
}

static bool Patch60Phase1TimestepScale(int perMille) {
    if (g_addr.engineFamily != ENGINE_RA3 || g_selectedFpsPreset != 60 || !g_addr.phase1FrameIncrement) {
        Log("60 phase1 timestep scale: skipped profile=%s preset=%d target=%08X",
            g_gameProfileName,
            g_selectedFpsPreset,
            static_cast<unsigned>(g_addr.phase1FrameIncrement));
        return false;
    }

    if (perMille < 100) {
        perMille = 100;
    }
    if (perMille > 2000) {
        perMille = 2000;
    }
    g_phase1TimestepScaleValue = static_cast<float>(perMille) / 1000.0f;

    if (InterlockedCompareExchange(&g_phase1TimestepScalePatched, 0, 0)) {
        return true;
    }

    uint8_t* at = VA(g_addr.phase1FrameIncrement) - 2;
    uint8_t expected[] = {
        0xD9, 0xE8,       // fld1
        0x01, 0x6F, 0x50, // add [edi+50h], ebp
        0x51              // push ecx
    };

    if (at[0] == 0xE9) {
        InterlockedExchange(&g_phase1TimestepScalePatched, 1);
        return true;
    }

    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[6]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("60 phase1 timestep scale: expected mismatch got=%02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("60 phase1 timestep scale: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0xD9; // fld dword ptr [&g_phase1TimestepScaleValue]
    *p++ = 0x05;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_phase1TimestepScaleValue));
    p += 4;
    *p++ = 0x01; // add [edi+50h], ebp
    *p++ = 0x6F;
    *p++ = 0x50;
    *p++ = 0x51; // push ecx
    *p++ = 0xE9; // jmp back
    uint8_t* back = at + sizeof(expected);
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>(back - (p + 4));
    p += 4;

    Log("60 phase1 timestep scale: cave=%p perMille=%d value=%g", cave, perMille, g_phase1TimestepScaleValue);
    if (WriteJmp(at, cave, sizeof(expected), "60 phase1 timestep scale")) {
        InterlockedExchange(&g_phase1TimestepScalePatched, 1);
        return true;
    }
    return false;
}

static bool Patch60VirtualTaskFrame(int perMille) {
    if (g_addr.engineFamily != ENGINE_RA3 ||
        g_selectedFpsPreset != 60 ||
        !g_addr.phase1FrameIncrement ||
        !g_addr.taskFrameCompareRead ||
        !g_addr.taskFrameScheduleRead ||
        !g_addr.schedulerObjectGlobal) {
        Log("60 virtual task frame: skipped profile=%s preset=%d phase=%08X compare=%08X schedule=%08X",
            g_gameProfileName,
            g_selectedFpsPreset,
            static_cast<unsigned>(g_addr.phase1FrameIncrement),
            static_cast<unsigned>(g_addr.taskFrameCompareRead),
            static_cast<unsigned>(g_addr.taskFrameScheduleRead));
        return false;
    }

    if (perMille < 100) {
        perMille = 100;
    }
    if (perMille > 2000) {
        perMille = 2000;
    }
    g_virtualTaskFrameScalePerMille = perMille;
    g_virtualTaskFrameScale = static_cast<uint32_t>(perMille);

    if (InterlockedCompareExchange(&g_virtualTaskFramePatched, 0, 0)) {
        return true;
    }

    uint8_t* phaseAt = VA(g_addr.phase1FrameIncrement) - 2;
    const uint8_t phaseExpected[] = {
        0xD9, 0xE8,       // fld1
        0x01, 0x6F, 0x50, // add [edi+50h], ebp
        0x51              // push ecx
    };

    uint8_t* compareAt = VA(g_addr.taskFrameCompareRead);
    uint8_t compareExpected[] = {
        0xA1, 0, 0, 0, 0, // mov eax,[schedulerObjectGlobal]
        0x3B, 0x50, 0x50  // cmp edx,[eax+50h]
    };
    *reinterpret_cast<uint32_t*>(&compareExpected[1]) =
        static_cast<uint32_t>(g_addr.schedulerObjectGlobal);

    uint8_t* scheduleAt = VA(g_addr.taskFrameScheduleRead);
    uint8_t scheduleExpected[] = {
        0x8B, 0x0D, 0, 0, 0, 0, // mov ecx,[schedulerObjectGlobal]
        0x8B, 0x41, 0x50        // mov eax,[ecx+50h]
    };
    *reinterpret_cast<uint32_t*>(&scheduleExpected[2]) =
        static_cast<uint32_t>(g_addr.schedulerObjectGlobal);

    if (phaseAt[0] == 0xE9 || compareAt[0] == 0xE9) {
        Log("60 virtual task frame: refused because phase/compare site is already JMP patched");
        return false;
    }

    if (!BytesEqual(phaseAt, phaseExpected, sizeof(phaseExpected))) {
        uint8_t got[6]{};
        ReadBytesSafe(phaseAt, got, sizeof(got));
        Log("60 virtual task frame: phase expected mismatch got=%02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5]);
        return false;
    }

    if (!BytesEqual(compareAt, compareExpected, sizeof(compareExpected))) {
        uint8_t got[8]{};
        ReadBytesSafe(compareAt, got, sizeof(got));
        Log("60 virtual task frame: compare expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7]);
        return false;
    }

    if (!BytesEqual(scheduleAt, scheduleExpected, sizeof(scheduleExpected))) {
        uint8_t got[9]{};
        ReadBytesSafe(scheduleAt, got, sizeof(got));
        Log("60 virtual task frame: schedule expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7], got[8]);
        return false;
    }

    uint32_t schedulerObj = 0;
    uint32_t currentFrame = 0;
    if (ReadU32Safe(VA(g_addr.schedulerObjectGlobal), &schedulerObj) && schedulerObj) {
        ReadU32Safe(reinterpret_cast<uint8_t*>(schedulerObj + 0x50), &currentFrame);
    }
    g_virtualTaskFrame = currentFrame;
    g_virtualTaskFrameRemainder = 0;

    uint8_t* phaseCave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    uint8_t* compareCave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!phaseCave || !compareCave) {
        Log("60 virtual task frame: cave alloc failed phase=%p compare=%p err=%lu",
            phaseCave,
            compareCave,
            GetLastError());
        return false;
    }

    uint8_t* p = phaseCave;
    *p++ = 0xD9; // fld1
    *p++ = 0xE8;
    *p++ = 0x01; // add [edi+50h], ebp
    *p++ = 0x6F;
    *p++ = 0x50;
    *p++ = 0x9C; // pushfd, preserve original add flags
    *p++ = 0x50; // push eax
    *p++ = 0x51; // push ecx
    *p++ = 0x52; // push edx
    *p++ = 0xA1; // mov eax,[g_virtualTaskFrameRemainder]
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_virtualTaskFrameRemainder));
    p += 4;
    *p++ = 0x03; // add eax,[g_virtualTaskFrameScale]
    *p++ = 0x05;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_virtualTaskFrameScale));
    p += 4;
    *p++ = 0x31; // xor edx,edx
    *p++ = 0xD2;
    *p++ = 0xB9; // mov ecx,1000
    *reinterpret_cast<uint32_t*>(p) = 1000;
    p += 4;
    *p++ = 0xF7; // div ecx
    *p++ = 0xF1;
    *p++ = 0x01; // add [g_virtualTaskFrame],eax
    *p++ = 0x05;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_virtualTaskFrame));
    p += 4;
    *p++ = 0x89; // mov [g_virtualTaskFrameRemainder],edx
    *p++ = 0x15;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_virtualTaskFrameRemainder));
    p += 4;
    *p++ = 0x5A; // pop edx
    *p++ = 0x59; // pop ecx
    *p++ = 0x58; // pop eax
    *p++ = 0x9D; // popfd
    *p++ = 0x51; // push ecx
    *p++ = 0xE9; // jmp back
    *reinterpret_cast<int32_t*>(p) =
        static_cast<int32_t>((phaseAt + sizeof(phaseExpected)) - (p + 4));
    p += 4;
    FlushInstructionCache(GetCurrentProcess(), phaseCave, static_cast<SIZE_T>(p - phaseCave));

    p = compareCave;
    *p++ = 0xA1; // mov eax,[g_virtualTaskFrame]
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_virtualTaskFrame));
    p += 4;
    *p++ = 0x3B; // cmp edx,eax
    *p++ = 0xD0;
    *p++ = 0xE9; // jmp back to following JA
    *reinterpret_cast<int32_t*>(p) =
        static_cast<int32_t>((compareAt + sizeof(compareExpected)) - (p + 4));
    p += 4;
    FlushInstructionCache(GetCurrentProcess(), compareCave, static_cast<SIZE_T>(p - compareCave));

    uint8_t schedulePatch[9] = {
        0xA1, 0, 0, 0, 0, // mov eax,[g_virtualTaskFrame]
        0x90, 0x90, 0x90, 0x90
    };
    *reinterpret_cast<uint32_t*>(&schedulePatch[1]) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_virtualTaskFrame));

    Log("60 virtual task frame: phaseCave=%p compareCave=%p scale=%d startFrame=%u schedulerObj=%08X",
        phaseCave,
        compareCave,
        perMille,
        currentFrame,
        schedulerObj);

    if (!WriteJmp(phaseAt, phaseCave, sizeof(phaseExpected), "60 virtual task frame phase counter")) {
        return false;
    }
    if (!WriteJmp(compareAt, compareCave, sizeof(compareExpected), "60 virtual task frame compare")) {
        return false;
    }
    if (!WriteBytes(scheduleAt, schedulePatch, sizeof(schedulePatch), "60 virtual task frame schedule")) {
        return false;
    }

    InterlockedExchange(&g_virtualTaskFramePatched, 1);
    return true;
}

extern "C" __declspec(noinline)
int __stdcall ShouldRun60Phase1LateTickGate() {
    InterlockedIncrement(&g_phase1ChildGateCallCount);

    int denominator = g_phase1LateTickGateDenominator;
    if (denominator < 1) {
        denominator = 1;
    }
    if (denominator > 1000) {
        denominator = 1000;
    }

    int numerator = g_phase1LateTickGateNumerator;
    if (numerator < 0) {
        numerator = 0;
    }
    if (numerator > denominator) {
        numerator = denominator;
    }

    LONG accumulator = InterlockedExchangeAdd(&g_phase1ChildGateAccumulator, numerator) + numerator;
    if (accumulator >= denominator) {
        InterlockedExchangeAdd(&g_phase1ChildGateAccumulator, -denominator);
        InterlockedIncrement(&g_phase1ChildGateRunCount);
        return 1;
    }

    InterlockedIncrement(&g_phase1ChildGateSkipCount);
    return 0;
}

static bool Patch60Phase1LateTickGate() {
    uintptr_t callVA = g_addr.phase1LateTickCall;
    if (g_phase1IndexedCallGateIndex >= 0) {
        callVA = 0;
        bool uprising = g_addr.gameLogicUpdateFunc == VA_GAME_LOGIC_UPDATE_FUNC;
        for (size_t i = 0; i < ARRAYSIZE(kPhase1CallGateTargets); ++i) {
            if (kPhase1CallGateTargets[i].index == g_phase1IndexedCallGateIndex) {
                callVA = uprising ? kPhase1CallGateTargets[i].uprisingCall : kPhase1CallGateTargets[i].baseRa3Call;
                break;
            }
        }
    }

    if (g_addr.engineFamily != ENGINE_RA3 ||
        g_selectedFpsPreset != 60 ||
        !callVA) {
        Log("60 phase1 call gate: skipped profile=%s preset=%d index=%d call=%08X",
            g_gameProfileName,
            g_selectedFpsPreset,
            g_phase1IndexedCallGateIndex,
            static_cast<unsigned>(callVA));
        return false;
    }

    if (InterlockedCompareExchange(&g_phase1LateTickGatePatched, 0, 0)) {
        return true;
    }

    uint8_t* at = VA(callVA);
    if (at[0] == 0xE9) {
        Log("60 phase1 call gate: call site already patched");
        return false;
    }
    if (at[0] != 0xE8) {
        uint8_t got[5]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("60 phase1 call gate: expected CALL got=%02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4]);
        return false;
    }

    uint8_t* originalTarget = at + 5 + *reinterpret_cast<int32_t*>(at + 1);
    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("60 phase1 call gate: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0xB8; // mov eax, &ShouldRun60Phase1LateTickGate
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&ShouldRun60Phase1LateTickGate));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0xA3; // mov [g_phase1LateTickGateDecision],eax
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_phase1LateTickGateDecision));
    p += 4;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    *p++ = 0x83; // cmp dword ptr [decision],0
    *p++ = 0x3D;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_phase1LateTickGateDecision));
    p += 4;
    *p++ = 0x00;
    *p++ = 0x74; // jz skip
    uint8_t* jzRel = p++;

    *p++ = 0xE8; // call originalTarget
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>(originalTarget - (p + 4));
    p += 4;

    uint8_t* skip = p;
    *jzRel = static_cast<uint8_t>(skip - (jzRel + 1));

    *p++ = 0xE9; // jmp back
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + 5) - (p + 4));
    p += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("60 phase1 call gate: cave=%p index=%d call=%08X target=%p cadence=%d/%d",
        cave,
        g_phase1IndexedCallGateIndex,
        static_cast<unsigned>(callVA),
        originalTarget,
        g_phase1LateTickGateNumerator,
        g_phase1LateTickGateDenominator);

    if (WriteJmp(at, cave, 5, "60 phase1 call gate")) {
        InterlockedExchange(&g_phase1LateTickGatePatched, 1);
        return true;
    }
    return false;
}

static bool InstallRa3Phase1ChildCallProbe() {
    if (!g_hookRa3Phase1ChildCallProbe) {
        return true;
    }

    if (g_addr.gameLogicUpdateFunc != 0x00521E90) {
        Log("RA3 phase1 child call probe: skipped non-base profile=%s", g_gameProfileName);
        return false;
    }

    if (IsRejectedRa3Phase1ChildCallIndex(g_ra3Phase1ChildCallProbeIndex)) {
        Log(
            "RA3 phase1 child call probe: refused rejected index=%d",
            g_ra3Phase1ChildCallProbeIndex
        );
        return false;
    }

    if (InterlockedCompareExchange(&g_phase1ChildCallProbeInstalled, 1, 1)) {
        return true;
    }

    uintptr_t callVA = 0;
    if (!LookupRa3Phase1ChildCallProbeTarget(g_ra3Phase1ChildCallProbeIndex, &callVA) ||
        !callVA) {
        Log(
            "RA3 phase1 child call probe: unknown index=%d",
            g_ra3Phase1ChildCallProbeIndex
        );
        return false;
    }

    uint8_t* at = VA(callVA);
    if (at[0] == 0xE9) {
        Log("RA3 phase1 child call probe: call site already JMP patched index=%d call=%08X",
            g_ra3Phase1ChildCallProbeIndex,
            static_cast<unsigned>(callVA));
        return false;
    }
    if (at[0] != 0xE8) {
        uint8_t got[5]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 phase1 child call probe: expected CALL index=%d call=%08X got=%02X %02X %02X %02X %02X",
            g_ra3Phase1ChildCallProbeIndex,
            static_cast<unsigned>(callVA),
            got[0], got[1], got[2], got[3], got[4]);
        return false;
    }

    uint8_t* originalTarget = at + 5 + *reinterpret_cast<int32_t*>(at + 1);
    g_phase1ChildCallProbeSite = callVA;
    g_phase1ChildCallProbeTarget = reinterpret_cast<uintptr_t>(originalTarget);

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 phase1 child call probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0xB8; // mov eax, &LogRa3Phase1ChildCallProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3Phase1ChildCallProbe));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    *p++ = 0x68; // push original return address
    *reinterpret_cast<uint32_t*>(p) = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(at + 5));
    p += 4;
    *p++ = 0xB8; // mov eax, original target
    *reinterpret_cast<uint32_t*>(p) = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(originalTarget));
    p += 4;
    *p++ = 0xFF; // jmp eax
    *p++ = 0xE0;
    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log(
        "RA3 phase1 child call probe: cave=%p index=%d call=%08X target=%p sampleWindowMs=%d sampleEveryN=%d",
        cave,
        g_ra3Phase1ChildCallProbeIndex,
        static_cast<unsigned>(callVA),
        originalTarget,
        g_phase1ChildCallSampleWindowMs,
        g_phase1ChildCallSampleEveryN
    );

    if (WriteJmp(at, cave, 5, "RA3 phase1 child call probe")) {
        InterlockedExchange(&g_phase1ChildCallProbeInstalled, 1);
        return true;
    }
    return false;
}

static bool InstallRa3B67A0EntryProbe() {
    if (!g_hookRa3B67A0Probe) {
        return true;
    }
    if (g_addr.engineFamily != ENGINE_RA3 || g_addr.gameLogicUpdateFunc != 0x00521E90) {
        Log("RA3 b67a0 entry probe: skipped non-base profile=%s", g_gameProfileName);
        return true;
    }
    if (InterlockedCompareExchange(&g_b67A0EntryHookInstalled, 1, 1)) {
        return true;
    }

    static constexpr uintptr_t targetVA = 0x007B67A0;
    uint8_t* at = VA(targetVA);
    uint8_t expected[] = { 0x53, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x10 };
    if (memcmp(at, expected, sizeof(expected)) != 0) {
        uint8_t got[sizeof(expected)]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 b67a0 entry probe: expected bytes got=%02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 160, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 b67a0 entry probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x8B; *p++ = 0x44; *p++ = 0x24; *p++ = 0x18; // mov eax,[esp+18h] saved ECX/this
    *p++ = 0x8B; *p++ = 0x54; *p++ = 0x24; *p++ = 0x28; // mov edx,[esp+28h] first arg
    *p++ = 0x52; // push edx
    *p++ = 0x50; // push eax
    *p++ = 0xB8; // mov eax,&LogRa3B67A0EntryProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3B67A0EntryProbe));
    p += 4;
    *p++ = 0xFF; *p++ = 0xD0; // call eax
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    memcpy(p, expected, sizeof(expected)); // replay overwritten prologue
    p += sizeof(expected);
    *p++ = 0xE9; // jmp target+7
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));
    Log("RA3 b67a0 entry probe: cave=%p target=%08X sampleWindowMs=%d sampleEveryN=%d",
        cave,
        static_cast<unsigned>(targetVA),
        g_b67A0SampleWindowMs,
        g_b67A0SampleEveryN);

    if (WriteJmp(at, cave, sizeof(expected), "RA3 b67a0 entry probe")) {
        InterlockedExchange(&g_b67A0EntryHookInstalled, 1);
        return true;
    }
    return false;
}

static bool InstallRa3B67A0SubcallProbe(uint32_t subcallId) {
    if (subcallId >= RA3_B67_SUBCALL_COUNT) {
        return false;
    }

    Ra3B67A0SubcallStats& stats = g_ra3B67A0Subcalls[subcallId];
    uint8_t* at = VA(stats.callVA);
    if (at[0] == 0xE9) {
        Log("RA3 b67a0 subcall probe: call already JMP patched id=%u call=%08X",
            subcallId,
            static_cast<unsigned>(stats.callVA));
        return false;
    }
    if (at[0] != 0xE8) {
        uint8_t got[5]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 b67a0 subcall probe: expected CALL id=%u call=%08X got=%02X %02X %02X %02X %02X",
            subcallId,
            static_cast<unsigned>(stats.callVA),
            got[0], got[1], got[2], got[3], got[4]);
        return false;
    }

    uint8_t* originalTarget = at + 5 + *reinterpret_cast<int32_t*>(at + 1);
    if (reinterpret_cast<uintptr_t>(originalTarget) != stats.targetVA) {
        Log("RA3 b67a0 subcall probe: id=%u target mismatch expected=%08X actual=%p",
            subcallId,
            static_cast<unsigned>(stats.targetVA),
            originalTarget);
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 160, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 b67a0 subcall probe: cave alloc failed id=%u err=%lu", subcallId, GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x68; // push subcallId
    *reinterpret_cast<uint32_t*>(p) = subcallId;
    p += 4;
    *p++ = 0xB8; // mov eax,&LogRa3B67A0SubcallProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3B67A0SubcallProbe));
    p += 4;
    *p++ = 0xFF; *p++ = 0xD0; // call eax
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    *p++ = 0xB8; // mov eax,originalTarget
    *reinterpret_cast<uint32_t*>(p) = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(originalTarget));
    p += 4;
    *p++ = 0xFF; *p++ = 0xD0; // call eax
    *p++ = 0xE9; // jmp after original call
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + 5) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));
    Log("RA3 b67a0 subcall probe: cave=%p id=%u %s call=%08X target=%p",
        cave,
        subcallId,
        stats.label,
        static_cast<unsigned>(stats.callVA),
        originalTarget);

    return WriteJmp(at, cave, 5, "RA3 b67a0 subcall probe");
}

static bool InstallRa3B67A0SubcallProbes() {
    if (!g_hookRa3B67A0Subcalls) {
        return true;
    }
    if (!g_hookRa3B67A0Probe) {
        Log("RA3 b67a0 subcall probes: entry probe must be enabled for object context");
        return false;
    }
    if (g_addr.engineFamily != ENGINE_RA3 || g_addr.gameLogicUpdateFunc != 0x00521E90) {
        Log("RA3 b67a0 subcall probes: skipped non-base profile=%s", g_gameProfileName);
        return true;
    }
    if (InterlockedCompareExchange(&g_b67A0SubcallHooksInstalled, 1, 1)) {
        return true;
    }

    bool ok = true;
    if (g_ra3B67A0SubcallProbeIndex >= 0) {
        Log("RA3 b67a0 subcall probes: one-site mode index=%d", g_ra3B67A0SubcallProbeIndex);
        ok = InstallRa3B67A0SubcallProbe(static_cast<uint32_t>(g_ra3B67A0SubcallProbeIndex));
    } else {
        Log("RA3 b67a0 subcall probes: all-site mode enabled; this is expensive");
        for (uint32_t i = 0; i < RA3_B67_SUBCALL_COUNT; ++i) {
            ok = InstallRa3B67A0SubcallProbe(i) && ok;
        }
    }
    if (ok) {
        InterlockedExchange(&g_b67A0SubcallHooksInstalled, 1);
    }
    return ok;
}

static bool InstallRa3PendingTimedActionEntryProbe() {
    static constexpr uintptr_t targetVA = 0x007B65A0;
    uint8_t* at = VA(targetVA);
    uint8_t expected[] = {
        0x53,
        0x55,
        0x57,
        0x8B, 0xF9,
        0x8B, 0xAF, 0x00, 0x01, 0x00, 0x00
    };

    if (at[0] == 0xE9) {
        return true;
    }
    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[sizeof(expected)]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 pending timed action entry probe: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7], got[8], got[9], got[10]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 pending timed action entry probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x8B; *p++ = 0x44; *p++ = 0x24; *p++ = 0x18; // saved ECX/owner
    *p++ = 0x50; // push owner
    *p++ = 0xB8;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3PendingTimedActionEntryProbe));
    p += 4;
    *p++ = 0xFF; *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    memcpy(p, expected, sizeof(expected));
    p += sizeof(expected);
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));
    Log("RA3 pending timed action entry probe: cave=%p target=%08X", cave, static_cast<unsigned>(targetVA));
    return WriteJmp(at, cave, sizeof(expected), "RA3 pending timed action entry probe");
}

static bool InstallRa3PendingTimedActionNodeProbe() {
    static constexpr uintptr_t targetVA = 0x007B65C0;
    uint8_t* at = VA(targetVA);
    uint8_t expected[] = { 0xF3, 0x0F, 0x10, 0x45, 0x48 };

    if (at[0] == 0xE9) {
        return true;
    }
    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[sizeof(expected)]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 pending timed action node probe: expected mismatch got=%02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 pending timed action node probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0xFF; *p++ = 0x75; *p++ = 0x48; // push original [ebp+48h] countdown bits
    *p++ = 0x55; // push ebp/node
    *p++ = 0x57; // push edi/owner
    *p++ = 0xB8;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3PendingTimedActionNodeProbe));
    p += 4;
    *p++ = 0xFF; *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    memcpy(p, expected, sizeof(expected));
    p += sizeof(expected);
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));
    Log("RA3 pending timed action node probe: cave=%p target=%08X", cave, static_cast<unsigned>(targetVA));
    return WriteJmp(at, cave, sizeof(expected), "RA3 pending timed action node probe");
}

static bool InstallRa3PendingTimedActionExpiredProbe() {
    static constexpr uintptr_t targetVA = 0x007B65E1;
    uint8_t* at = VA(targetVA);
    uint8_t expected[] = { 0xF6, 0x87, 0x71, 0x04, 0x00, 0x00, 0x01 };

    if (at[0] == 0xE9) {
        return true;
    }
    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[sizeof(expected)]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 pending timed action expire probe: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 pending timed action expire probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x56; // push esi/payload
    *p++ = 0x55; // push ebp/node
    *p++ = 0x57; // push edi/owner
    *p++ = 0xB8;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3PendingTimedActionExpiredProbe));
    p += 4;
    *p++ = 0xFF; *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    memcpy(p, expected, sizeof(expected));
    p += sizeof(expected);
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));
    Log("RA3 pending timed action expire probe: cave=%p target=%08X", cave, static_cast<unsigned>(targetVA));
    return WriteJmp(at, cave, sizeof(expected), "RA3 pending timed action expire probe");
}

static bool InstallRa3PendingTimedActionCallProbe(
    uintptr_t callVA,
    uintptr_t expectedTargetVA,
    void* logger,
    const char* label
) {
    uint8_t* at = VA(callVA);
    if (at[0] == 0xE9) {
        return true;
    }
    if (at[0] != 0xE8) {
        uint8_t got[5]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("%s: expected CALL got=%02X %02X %02X %02X %02X",
            label, got[0], got[1], got[2], got[3], got[4]);
        return false;
    }

    uint8_t* originalTarget = at + 5 + *reinterpret_cast<int32_t*>(at + 1);
    if (originalTarget != VA(expectedTargetVA)) {
        Log("%s: target mismatch expected=%08X actual=%p",
            label,
            static_cast<unsigned>(expectedTargetVA),
            originalTarget);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("%s: cave alloc failed err=%lu", label, GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x8B; *p++ = 0x54; *p++ = 0x24; *p++ = 0x24; // original stack top argument
    *p++ = 0x8B; *p++ = 0x44; *p++ = 0x24; *p++ = 0x18; // saved ECX
    *p++ = 0x52; // push arg
    *p++ = 0x50; // push ecx/source-or-owner
    *p++ = 0xB8;
    *reinterpret_cast<uint32_t*>(p) = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(logger));
    p += 4;
    *p++ = 0xFF; *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    *p++ = 0xB8; // mov eax, originalTarget
    *reinterpret_cast<uint32_t*>(p) = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(originalTarget));
    p += 4;
    *p++ = 0xFF; *p++ = 0xD0; // call eax
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + 5) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));
    Log("%s: cave=%p call=%08X target=%p", label, cave, static_cast<unsigned>(callVA), originalTarget);
    return WriteJmp(at, cave, 5, label);
}

static bool InstallRa3PendingTimedActionProbes() {
    if (!g_hookRa3PendingTimedAction) {
        return true;
    }
    if (g_addr.engineFamily != ENGINE_RA3 || g_addr.gameLogicUpdateFunc != 0x00521E90) {
        Log("RA3 pending timed action probes: skipped non-base profile=%s", g_gameProfileName);
        return true;
    }
    if (InterlockedCompareExchange(&g_pendingTimedActionHooksInstalled, 1, 1)) {
        return true;
    }

    bool ok = true;
    ok = InstallRa3PendingTimedActionEntryProbe() && ok;
    ok = InstallRa3PendingTimedActionNodeProbe() && ok;
    ok = InstallRa3PendingTimedActionExpiredProbe() && ok;
    ok = InstallRa3PendingTimedActionCallProbe(
        0x007B6616,
        0x0079B840,
        reinterpret_cast<void*>(&LogRa3PendingTimedActionApplyPayloadProbe),
        "RA3 pending timed action 0079B840 call probe"
    ) && ok;
    ok = InstallRa3PendingTimedActionCallProbe(
        0x007B6638,
        0x00548A60,
        reinterpret_cast<void*>(&LogRa3PendingTimedActionDrawableRefreshProbe),
        "RA3 pending timed action drawable refresh call probe"
    ) && ok;

    if (ok) {
        InterlockedExchange(&g_pendingTimedActionHooksInstalled, 1);
    }
    return ok;
}

static bool InstallRa3DurationConversionProbe() {
    if (!g_hookRa3DurationConversionProbe) return true;
    if (g_addr.gameLogicUpdateFunc != 0x00521E90) {
        Log("RA3 duration conversion probe: skipped non-base profile=%s", g_gameProfileName);
        return true;
    }
    if (InterlockedCompareExchange(&g_ra3DurationConversionProbeInstalled, 1, 1)) return true;

    uint8_t* at = VA(0x0051120A);
    const uint8_t expected[] = { 0x50, 0x8D, 0x44, 0x24, 0x2C };
    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[sizeof(expected)]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 duration conversion probe: expected mismatch at 0051120A got=%02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!cave) {
        Log("RA3 duration conversion probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }
    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad; helper reads saved registers and original stack
    *p++ = 0x54; // push esp: pointer to pushad frame
    *p++ = 0xB8;
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3DurationConversionProbe));
    p += 4;
    *p++ = 0xFF; *p++ = 0xD0; // call eax
    *p++ = 0x83; *p++ = 0xC4; *p++ = 0x04; // cdecl argument
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    memcpy(p, expected, sizeof(expected)); // original PUSH EAX; LEA EAX,[ESP+2Ch]
    p += sizeof(expected);
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));
    if (!WriteJmp(at, cave, sizeof(expected), "RA3 duration conversion probe")) {
        VirtualFree(cave, 0, MEM_RELEASE);
        return false;
    }
    InterlockedExchange(&g_ra3DurationConversionProbeInstalled, 1);
    Log("RA3 duration conversion probe: installed at 0051120A after conversion 005111D8 cave=%p", cave);
    return true;
}

static bool InstallRa3VirtualTaskProbe() {
    if (!g_hookRa3VirtualTaskProbe || g_virtualTaskProbeInstalled) return true;
    if (g_addr.gameLogicUpdateFunc != 0x00521E90) return false;
    uint8_t* at = VA(0x0052246E);
    // Preserve the original CALL EAX at 00522474 and its return address 00522476.
    const uint8_t expected[] = { 0x8B, 0x16, 0x8B, 0x02, 0x8B, 0xCE };
    const uint8_t callExpected[] = { 0xFF, 0xD0, 0x83, 0xF8, 0x01 };
    if (!BytesEqual(at, expected, sizeof(expected)) ||
        !BytesEqual(at + sizeof(expected), callExpected, sizeof(callExpected))) {
        Log("RA3 virtual task classifier: signature mismatch at 0052246E; refused");
        return false;
    }
    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!cave) return false;
    uint8_t* p = cave;
    const uint8_t save[] = {
        0x9C, 0x60,                   // pushfd; pushad
        0x8B, 0xDC,                   // mov ebx,esp (saved-register frame; cdecl preserves ebx)
        0x81, 0xEC, 0x10, 0x02, 0, 0, // sub esp,210h
        0x83, 0xE4, 0xF0,             // and esp,-16
        0x0F, 0xAE, 0x04, 0x24,       // fxsave [esp]
        0x53                          // push ebx (saved-register frame argument)
    };
    memcpy(p, save, sizeof(save)); p += sizeof(save);
    *p++ = 0xB8;
    *reinterpret_cast<uint32_t*>(p) = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&ClassifyRa3VirtualTask)); p += 4;
    *p++ = 0xFF; *p++ = 0xD0;
    const uint8_t restore[] = {
        0x83, 0xC4, 0x04,             // discard cdecl argument
        0x0F, 0xAE, 0x0C, 0x24,       // fxrstor [esp]
        0x8B, 0xE3,                   // mov esp,ebx
        0x61, 0x9D                    // popad; popfd
    };
    memcpy(p, restore, sizeof(restore)); p += sizeof(restore);
    memcpy(p, expected, sizeof(expected)); p += sizeof(expected);
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4)); p += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));
    if (!WriteJmp(at, cave, sizeof(expected), "RA3 virtual task classifier")) {
        VirtualFree(cave, 0, MEM_RELEASE);
        return false;
    }
    g_virtualTaskLogTick = GetTickCount();
    InterlockedExchange(&g_virtualTaskProbeInstalled, 1);
    Log("RA3 virtual task classifier: installed 0052246E -> original CALL 00522474; intervalMs=2000 targets=128 top=12 plusKnown=2; no gating");
    return true;
}

#include "ra3_laser_freshness_install.inl"

static bool HookGameLogicPhase1Cadence() {
    if (g_originalGameLogicUpdate) {
        return true;
    }

    uint8_t* target = VA(g_addr.gameLogicUpdateFunc);
    uint8_t expected[] = {
        0x83, 0xEC, 0x2C,
        0x53,
        0x55,
        0x56
    };

    if (!BytesEqual(target, expected, sizeof(expected))) {
        uint8_t got[8]{};
        ReadBytesSafe(target, got, sizeof(got));
        Log("phase1 cadence: expected mismatch got=%02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5]);
        return false;
    }

    return CreateTrampoline(
        target,
        reinterpret_cast<void*>(&Hook_GameLogicUpdate),
        sizeof(expected),
        "120 phase1 game-logic cadence hook",
        reinterpret_cast<void**>(&g_originalGameLogicUpdate)
    );
}

static bool WriteSchedulerCadenceCave(uintptr_t patchVA, const uint8_t* expected, size_t expectedLen,
                                      bool includeExtraCount, const char* label) {
    uint8_t* at = VA(patchVA);

    if (at[0] == 0xE9) {
        Log("%s: already patched", label);
        return true;
    }

    if (!BytesEqual(at, expected, expectedLen)) {
        uint8_t got[20]{};
        size_t gotLen = expectedLen < sizeof(got) ? expectedLen : sizeof(got);
        ReadBytesSafe(at, got, gotLen);
        Log("%s: expected mismatch first=%02X %02X %02X %02X", label, got[0], got[1], got[2], got[3]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("%s: cave alloc failed err=%lu", label, GetLastError());
        return false;
    }

    uint8_t* p = cave;

    *p++ = 0xB8; // mov eax, &ShouldRunSchedulerUpdateFor120
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&ShouldRunSchedulerUpdateFor120));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x85; // test eax,eax
    *p++ = 0xC0;
    *p++ = 0x0F; // jz skip
    *p++ = 0x84;
    uint8_t* jzRel = p;
    p += 4;

    if (includeExtraCount) {
        *p++ = 0x01; // add [ebp+58h], ebx
        *p++ = 0x5D;
        *p++ = 0x58;
    }

    *p++ = 0x8B; // mov ecx,[00CF5C18]
    *p++ = 0x0D;
    *reinterpret_cast<uint32_t*>(p) = 0x00CF5C18;
    p += 4;
    *p++ = 0x8B; // mov edx,[ecx]
    *p++ = 0x11;
    *p++ = 0x8B; // mov eax,[edx+34h]
    *p++ = 0x42;
    *p++ = 0x34;
    *p++ = 0x56; // push esi
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;

    uint8_t* skip = p;
    *reinterpret_cast<int32_t*>(jzRel) = static_cast<int32_t>(skip - (jzRel + 4));

    *p++ = 0xE9; // jmp back
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + expectedLen) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("%s: cave=%p len=%zu cadence=%d/%d",
        label,
        cave,
        expectedLen,
        g_schedulerUpdateNumerator,
        g_schedulerUpdateDenominator);
    return WriteJmp(at, cave, expectedLen, label);
}

static bool PatchSchedulerCadenceFor120() {
    uint8_t primaryExpected[] = {
        0x8B, 0x0D, 0x18, 0x5C, 0xCF, 0x00,
        0x8B, 0x11,
        0x8B, 0x42, 0x34,
        0x56,
        0xFF, 0xD0
    };

    uint8_t extraExpected[] = {
        0x01, 0x5D, 0x58,
        0x8B, 0x0D, 0x18, 0x5C, 0xCF, 0x00,
        0x8B, 0x11,
        0x8B, 0x42, 0x34,
        0x56,
        0xFF, 0xD0
    };

    bool a = WriteSchedulerCadenceCave(
        VA_SCHEDULER_PRIMARY_UPDATE_CALL,
        primaryExpected,
        sizeof(primaryExpected),
        false,
        "120 cadence scheduler primary update"
    );

    bool b = WriteSchedulerCadenceCave(
        VA_SCHEDULER_EXTRA_UPDATE_CALL,
        extraExpected,
        sizeof(extraExpected),
        true,
        "120 cadence scheduler extra update"
    );

    return a && b;
}

static LONG CountDrawableList() {
    LONG count = 0;

    __try {
        uint32_t list = *reinterpret_cast<uint32_t*>(VA(g_addr.drawableListGlobal));
        uint32_t node = list ? *reinterpret_cast<uint32_t*>(list) : 0;
        while (node && count < 20000) {
            ++count;
            node = *reinterpret_cast<uint32_t*>(node + 4);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }

    return count;
}

static void RecordDrawableListCount() {
    LONG count = CountDrawableList();
    InterlockedExchange(&g_drawableListLast, count);

    LONG oldMax = g_drawableListMax;
    while (count > oldMax) {
        LONG prev = InterlockedCompareExchange(&g_drawableListMax, count, oldMax);
        if (prev == oldMax) {
            break;
        }
        oldMax = prev;
    }
}

void __fastcall Hook_DrawablePass(void* self, void*) {
    InterlockedIncrement(&g_drawablePassCount);
    if (g_hookRa3DrawablePass) {
        InterlockedIncrement(&g_ra3DrawablePassFrequencyCount);
    }
    RecordDrawableListCount();
    g_originalDrawablePass(self);
}

void __fastcall Hook_ObjectRenderDirty(uint32_t objectPtr, void*) {
    if (g_hookRa3ObjectDirty) {
        InterlockedIncrement(&g_ra3ObjectDirtyFrequencyCount);
        RecordRa3FrequencyBucket(g_ra3ObjectDirtyCallerBuckets, 16, RA3_HOOK_RETURN_ADDRESS_VA());
    }

    if (g_originalObjectRenderDirty) {
        g_originalObjectRenderDirty(objectPtr);
    }
}

extern "C" __declspec(noinline)
void __stdcall LogRa3BaseDrawablePassProbe() {
    if (g_hookRa3DrawablePass) {
        InterlockedIncrement(&g_ra3DrawablePassFrequencyCount);
    }
    InterlockedIncrement(&g_drawablePassCount);
    RecordDrawableListCount();
}

void __fastcall Hook_TerrainRender(void* self, void*) {
    InterlockedIncrement(&g_terrainRenderCount);
    InterlockedIncrement(&g_cadenceGameplaySignalCount);
    g_lastGameplaySignalTick = GetTickCount();
    g_originalTerrainRender(self);
}

void __fastcall Hook_UnitRender(void* self, void*) {
    InterlockedIncrement(&g_unitRenderCount);
    InterlockedIncrement(&g_cadenceGameplaySignalCount);
    g_lastGameplaySignalTick = GetTickCount();
    g_originalUnitRender(self);
}

void __fastcall Hook_StructureRender(void* self, void*) {
    InterlockedIncrement(&g_structureRenderCount);
    InterlockedIncrement(&g_cadenceGameplaySignalCount);
    g_lastGameplaySignalTick = GetTickCount();
    g_originalStructureRender(self);
}

static bool HookVoidThiscall(uintptr_t ghidraVA, const uint8_t* expected, size_t len,
                             void* hook, void** originalOut, const char* label) {
    uint8_t* target = VA(ghidraVA);

    if (*originalOut) {
        return true;
    }

    if (!BytesEqual(target, expected, len)) {
        uint8_t got[16]{};
        size_t gotLen = len < sizeof(got) ? len : sizeof(got);
        ReadBytesSafe(target, got, gotLen);
        Log("%s: expected mismatch first=%02X %02X %02X %02X", label, got[0], got[1], got[2], got[3]);
        return false;
    }

    return CreateTrampoline(target, hook, len, label, originalOut);
}

static void Install120DiagnosticsHooks() {
    uint8_t drawableExpected[] = {
        0x81, 0xEC, 0xD0, 0x00, 0x00, 0x00,
        0xA1, 0x34, 0x5A, 0xD0, 0x00
    };
    HookVoidThiscall(
        g_addr.drawablePassFunc,
        drawableExpected,
        sizeof(drawableExpected),
        reinterpret_cast<void*>(&Hook_DrawablePass),
        reinterpret_cast<void**>(&g_originalDrawablePass),
        "drawable pass diagnostics hook"
    );

    uint8_t terrainExpected[] = {
        0x8B, 0xC1,
        0x8B, 0x0D, 0x80, 0x69, 0xD0, 0x00,
        0x8B, 0x11
    };
    HookVoidThiscall(
        g_addr.terrainRenderFunc,
        terrainExpected,
        sizeof(terrainExpected),
        reinterpret_cast<void*>(&Hook_TerrainRender),
        reinterpret_cast<void**>(&g_originalTerrainRender),
        "terrain render diagnostics hook"
    );

    uint8_t unitExpected[] = {
        0x56,
        0x8B, 0xF1,
        0x83, 0xBE, 0x68, 0x01, 0x00, 0x00, 0x00
    };
    HookVoidThiscall(
        g_addr.unitRenderFunc,
        unitExpected,
        sizeof(unitExpected),
        reinterpret_cast<void*>(&Hook_UnitRender),
        reinterpret_cast<void**>(&g_originalUnitRender),
        "unit render diagnostics hook"
    );

    uint8_t structureExpected[] = {
        0x56,
        0x8B, 0xF1,
        0x83, 0xBE, 0x68, 0x01, 0x00, 0x00, 0x00
    };
    HookVoidThiscall(
        g_addr.structureRenderFunc,
        structureExpected,
        sizeof(structureExpected),
        reinterpret_cast<void*>(&Hook_StructureRender),
        reinterpret_cast<void**>(&g_originalStructureRender),
        "structure render diagnostics hook"
    );
}

static bool HookRa3DrawablePassFrequency() {
    if (g_addr.gameLogicUpdateFunc == 0x00521E90) {
        if (InterlockedCompareExchange(&g_ra3BaseDrawableMidHookInstalled, 1, 1)) {
            return true;
        }

        uint8_t* at = VA(0x00648540);
        uint8_t expected[] = {
            0x50,
            0x8B, 0x0D, 0x58, 0xC4, 0xCE, 0x00,
            0x81, 0xC1, 0x94, 0x00, 0x00, 0x00
        };

        if (at[0] == 0xE9) {
            InterlockedExchange(&g_ra3BaseDrawableMidHookInstalled, 1);
            return true;
        }

        if (!BytesEqual(at, expected, sizeof(expected))) {
            uint8_t got[13]{};
            ReadBytesSafe(at, got, sizeof(got));
            Log("RA3 base drawable pass mid-hook: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
                got[0], got[1], got[2], got[3], got[4], got[5], got[6],
                got[7], got[8], got[9], got[10], got[11], got[12]);
            return false;
        }

        uint8_t* cave = reinterpret_cast<uint8_t*>(
            VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
        );
        if (!cave) {
            Log("RA3 base drawable pass mid-hook: cave alloc failed err=%lu", GetLastError());
            return false;
        }

        uint8_t* p = cave;
        *p++ = 0x9C; // pushfd
        *p++ = 0x60; // pushad
        *p++ = 0xB8; // mov eax, &LogRa3BaseDrawablePassProbe
        *reinterpret_cast<uint32_t*>(p) =
            static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3BaseDrawablePassProbe));
        p += 4;
        *p++ = 0xFF; // call eax
        *p++ = 0xD0;
        *p++ = 0x61; // popad
        *p++ = 0x9D; // popfd
        memcpy(p, expected, sizeof(expected));
        p += sizeof(expected);
        *p++ = 0xE9;
        *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
        p += 4;
        FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

        Log("RA3 base drawable pass mid-hook: cave=%p target=%08X", cave, 0x00648540);
        if (WriteJmp(at, cave, sizeof(expected), "RA3 base drawable pass mid-hook")) {
            InterlockedExchange(&g_ra3BaseDrawableMidHookInstalled, 1);
            return true;
        }
        return false;
    }

    uint8_t drawableExpected[] = {
        0x81, 0xEC, 0xD0, 0x00, 0x00, 0x00,
        0xA1, 0x34, 0x5A, 0xD0, 0x00
    };
    return HookVoidThiscall(
        g_addr.drawablePassFunc,
        drawableExpected,
        sizeof(drawableExpected),
        reinterpret_cast<void*>(&Hook_DrawablePass),
        reinterpret_cast<void**>(&g_originalDrawablePass),
        "RA3 frequency drawable pass hook"
    );
}

static bool HookRa3ObjectDirtyFrequency() {
    if (g_originalObjectRenderDirty) {
        return true;
    }

    if (!g_addr.objectRenderDirty) {
        return false;
    }

    uint8_t expected[] = {
        0x83, 0xB9, 0xFC, 0x04, 0x00, 0x00, 0x00,
        0x75, 0x2E
    };
    uint32_t dirtyOffset = g_addr.gameLogicUpdateFunc == 0x00521E90 ? 0x000004EC : 0x000004FC;
    *reinterpret_cast<uint32_t*>(&expected[2]) = dirtyOffset;
    return HookVoidThiscall(
        g_addr.objectRenderDirty,
        expected,
        sizeof(expected),
        reinterpret_cast<void*>(&Hook_ObjectRenderDirty),
        reinterpret_cast<void**>(&g_originalObjectRenderDirty),
        "RA3 frequency object dirty hook"
    );
}

extern "C" __declspec(noinline)
void __stdcall LogRa3InnerTimingOffsetDeltaProbe(uint32_t id, uint32_t owner, uint32_t offset, uint32_t deltaValue) {
    uint32_t afterValue = 0;
    uint32_t beforeValue = 0;
    if (owner && ReadU32Safe(reinterpret_cast<uint8_t*>(owner + offset), &afterValue)) {
        beforeValue = afterValue - deltaValue;
    }

    RecordRa3InnerProbe(
        static_cast<Ra3InnerProbeId>(id),
        owner,
        beforeValue,
        afterValue,
        deltaValue,
        id < RA3_INNER_COUNT ? g_ra3InnerProbes[id].ghidraVA : 0
    );
}

static bool WriteRa3InnerPhaseFrameProbe() {
    uint8_t* at = VA(g_addr.phase1FrameIncrement);
    uint8_t expected[] = {
        0x01, 0x6F, 0x50,
        0x51,
        0xD9, 0x1C, 0x24
    };

    if (at[0] == 0xE9) {
        Log("RA3 inner phase frame probe: target already JMP patched");
        return true;
    }
    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[7]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 inner phase frame probe: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 96, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 inner phase frame probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    memcpy(p, expected, sizeof(expected));
    p += sizeof(expected);
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x55; // push ebp delta
    *p++ = 0x6A; // push offset 50h
    *p++ = 0x50;
    *p++ = 0x57; // push edi owner
    *p++ = 0x6A; // push id
    *p++ = static_cast<uint8_t>(RA3_INNER_PHASE1_FRAME);
    *p++ = 0xB8; // mov eax, &LogRa3InnerTimingOffsetDeltaProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3InnerTimingOffsetDeltaProbe));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("RA3 inner phase frame probe: cave=%p target=%08X", cave, static_cast<unsigned>(g_addr.phase1FrameIncrement));
    return WriteJmp(at, cave, sizeof(expected), "RA3 inner phase frame probe");
}

static bool WriteRa3InnerTaskReadProbe(uintptr_t ghidraVA, Ra3InnerProbeId id, bool scheduleRead) {
    uint8_t* at = VA(ghidraVA);
    uint8_t expected[9]{};
    size_t expectedLen = 0;
    if (scheduleRead) {
        expected[0] = 0x8B;
        expected[1] = 0x0D;
        *reinterpret_cast<uint32_t*>(&expected[2]) = static_cast<uint32_t>(g_addr.schedulerObjectGlobal);
        expected[6] = 0x8B;
        expected[7] = 0x41;
        expected[8] = 0x50;
        expectedLen = 9;
    } else {
        expected[0] = 0xA1;
        *reinterpret_cast<uint32_t*>(&expected[1]) = static_cast<uint32_t>(g_addr.schedulerObjectGlobal);
        expected[5] = 0x3B;
        expected[6] = 0x50;
        expected[7] = 0x50;
        expectedLen = 8;
    }

    if (at[0] == 0xE9) {
        Log("RA3 inner task read probe %08X: target already JMP patched", static_cast<unsigned>(ghidraVA));
        return true;
    }
    if (!BytesEqual(at, expected, expectedLen)) {
        uint8_t got[9]{};
        ReadBytesSafe(at, got, expectedLen);
        Log("RA3 inner task read probe %08X: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X",
            static_cast<unsigned>(ghidraVA),
            got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7], got[8]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 96, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 inner task read probe %08X: cave alloc failed err=%lu", static_cast<unsigned>(ghidraVA), GetLastError());
        return false;
    }

    uint8_t* p = cave;
    memcpy(p, expected, expectedLen);
    p += expectedLen;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x6A; // push delta 0
    *p++ = 0x00;
    if (scheduleRead) {
        *p++ = 0x51; // push ecx owner
    } else {
        *p++ = 0x50; // push eax owner
    }
    *p++ = 0x6A; // push id
    *p++ = static_cast<uint8_t>(id);
    *p++ = 0xB8; // mov eax, &LogRa3InnerTimingDeltaProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3InnerTimingDeltaProbe));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + expectedLen) - (p + 4));
    p += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("RA3 inner task read probe: cave=%p target=%08X id=%d", cave, static_cast<unsigned>(ghidraVA), id);
    return WriteJmp(at, cave, expectedLen, "RA3 inner task read probe");
}

static bool WriteRa3Scheduler50PhaseIncrementProbe() {
    if (!g_addr.phase1FrameIncrement) {
        return false;
    }

    uint8_t* at = VA(g_addr.phase1FrameIncrement);
    uint8_t expected[] = {
        0x01, 0x6F, 0x50, // add [edi+50h], ebp
        0x51,
        0xD9, 0x1C, 0x24
    };

    if (at[0] == 0xE9) {
        Log("RA3 scheduler+50 phase increment probe: target already JMP patched");
        return false;
    }
    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[7]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 scheduler+50 phase increment probe: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 192, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 scheduler+50 phase increment probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x8B; // mov eax,[edi+50h]
    *p++ = 0x47;
    *p++ = 0x50;
    *p++ = 0x50; // push value
    *p++ = 0x57; // push owner
    *p++ = 0x6A; // push site
    *p++ = static_cast<uint8_t>(RA3_SCHED50_PHASE_INCREMENT);
    *p++ = 0xB8; // mov eax, &LogRa3Scheduler50ReadProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3Scheduler50ReadProbe));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd

    *p++ = 0x01; // add [edi+50h], ebp
    *p++ = 0x6F;
    *p++ = 0x50;

    *p++ = 0x9C; // pushfd, preserve original add flags
    *p++ = 0x60; // pushad
    *p++ = 0x55; // push delta
    *p++ = 0x57; // push owner
    *p++ = 0x6A; // push site
    *p++ = static_cast<uint8_t>(RA3_SCHED50_PHASE_INCREMENT);
    *p++ = 0xB8; // mov eax, &LogRa3Scheduler50WriteDeltaProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3Scheduler50WriteDeltaProbe));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd

    memcpy(p, expected + 3, sizeof(expected) - 3);
    p += sizeof(expected) - 3;
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("RA3 scheduler+50 phase increment probe: cave=%p target=%08X",
        cave,
        static_cast<unsigned>(g_addr.phase1FrameIncrement));
    return WriteJmp(at, cave, sizeof(expected), "RA3 scheduler+50 phase increment probe");
}

static bool WriteRa3Scheduler50TaskReadProbe(uintptr_t ghidraVA, Ra3Scheduler50ProbeSite site, bool scheduleRead) {
    uint8_t* at = VA(ghidraVA);
    uint8_t expected[9]{};
    size_t expectedLen = 0;
    if (scheduleRead) {
        expected[0] = 0x8B;
        expected[1] = 0x0D;
        *reinterpret_cast<uint32_t*>(&expected[2]) = static_cast<uint32_t>(g_addr.schedulerObjectGlobal);
        expected[6] = 0x8B;
        expected[7] = 0x41;
        expected[8] = 0x50;
        expectedLen = 9;
    } else {
        expected[0] = 0xA1;
        *reinterpret_cast<uint32_t*>(&expected[1]) = static_cast<uint32_t>(g_addr.schedulerObjectGlobal);
        expected[5] = 0x3B;
        expected[6] = 0x50;
        expected[7] = 0x50;
        expectedLen = 8;
    }

    if (at[0] == 0xE9) {
        Log("RA3 scheduler+50 task read probe %08X: target already JMP patched", static_cast<unsigned>(ghidraVA));
        return false;
    }
    if (!BytesEqual(at, expected, expectedLen)) {
        uint8_t got[9]{};
        ReadBytesSafe(at, got, expectedLen);
        Log("RA3 scheduler+50 task read probe %08X: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X",
            static_cast<unsigned>(ghidraVA),
            got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7], got[8]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 160, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 scheduler+50 task read probe %08X: cave alloc failed err=%lu",
            static_cast<unsigned>(ghidraVA),
            GetLastError());
        return false;
    }

    uint8_t* p = cave;
    if (scheduleRead) {
        memcpy(p, expected, expectedLen);
        p += expectedLen;
        *p++ = 0x9C; // pushfd
        *p++ = 0x60; // pushad
        *p++ = 0x50; // push value in eax
        *p++ = 0x51; // push owner in ecx
    } else {
        memcpy(p, expected, 5); // mov eax,[schedulerObjectGlobal]
        p += 5;
        *p++ = 0x9C; // pushfd
        *p++ = 0x60; // pushad
        *p++ = 0x8B; // mov ecx,[eax+50h]
        *p++ = 0x48;
        *p++ = 0x50;
        *p++ = 0x51; // push value
        *p++ = 0x50; // push owner in eax
    }
    *p++ = 0x6A; // push site
    *p++ = static_cast<uint8_t>(site);
    *p++ = 0xB8; // mov eax, &LogRa3Scheduler50ReadProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3Scheduler50ReadProbe));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    if (!scheduleRead) {
        memcpy(p, expected + 5, expectedLen - 5); // cmp edx,[eax+50h]
        p += expectedLen - 5;
    }
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + expectedLen) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("RA3 scheduler+50 task read probe: cave=%p target=%08X site=%s",
        cave,
        static_cast<unsigned>(ghidraVA),
        Ra3Scheduler50SiteLabel(site));
    return WriteJmp(at, cave, expectedLen, "RA3 scheduler+50 task read probe");
}

static bool InstallRa3Scheduler50RwProbes() {
    const bool baseRa3 = g_addr.engineFamily == ENGINE_RA3 &&
        g_addr.gameLogicUpdateFunc == 0x00521E90;
    const bool verifiedUprisingObserver = IsUprisingProfile() &&
        g_uprisingTimingObserverRequested && g_uprisingEngineIdentityVerified;
    if (g_addr.engineFamily != ENGINE_RA3 || (!baseRa3 && !verifiedUprisingObserver) ||
        !g_addr.phase1FrameIncrement ||
        !g_addr.taskFrameCompareRead ||
        !g_addr.taskFrameScheduleRead ||
        !g_addr.schedulerObjectGlobal) {
        Log("scheduler+50 rw probes skipped profile=%s phase=%08X compare=%08X schedule=%08X schedGlobal=%08X identityVerified=%d",
            g_gameProfileName,
            static_cast<unsigned>(g_addr.phase1FrameIncrement),
            static_cast<unsigned>(g_addr.taskFrameCompareRead),
            static_cast<unsigned>(g_addr.taskFrameScheduleRead),
            static_cast<unsigned>(g_addr.schedulerObjectGlobal),
            g_uprisingEngineIdentityVerified);
        return false;
    }

    if (InterlockedCompareExchange(&g_scheduler50RwHookInstalled, 1, 1)) {
        return true;
    }

    bool ok = true;
    ok = WriteRa3Scheduler50PhaseIncrementProbe() && ok;
    ok = WriteRa3Scheduler50TaskReadProbe(
        g_addr.taskFrameCompareRead,
        RA3_SCHED50_TASK_COMPARE,
        false
    ) && ok;
    ok = WriteRa3Scheduler50TaskReadProbe(
        g_addr.taskFrameScheduleRead,
        RA3_SCHED50_TASK_SCHEDULE,
        true
    ) && ok;

    if (ok) {
        InterlockedExchange(&g_scheduler50RwHookInstalled, 1);
    }
    return ok;
}

static bool WriteRa3InnerLateChildProbe() {
    uintptr_t callVA = g_addr.phase1LateTickCall;
    uint8_t* at = VA(callVA);
    if (at[0] == 0xE9) {
        Log("RA3 inner late child probe: target already JMP patched");
        return true;
    }
    if (at[0] != 0xE8) {
        uint8_t got[5]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 inner late child probe: expected CALL got=%02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4]);
        return false;
    }

    uint8_t* originalTarget = at + 5 + *reinterpret_cast<int32_t*>(at + 1);
    g_lateChildCallSite = callVA;
    g_lateChildOriginalTarget = reinterpret_cast<uintptr_t>(originalTarget);
    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 96, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 inner late child probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x6A; // push id
    *p++ = static_cast<uint8_t>(RA3_INNER_LATE_PHASE1_CHILD);
    *p++ = 0xB8; // mov eax, &LogRa3InnerTimingNoFieldProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3InnerTimingNoFieldProbe));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    *p++ = 0xE8; // call original target
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>(originalTarget - (p + 4));
    p += 4;
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + 5) - (p + 4));
    p += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log(
        "RA3 inner late child probe: cave=%p call=%08X target=%p sampleWindowMs=%d sampleEveryN=%d",
        cave,
        static_cast<unsigned>(callVA),
        originalTarget,
        g_lateChildSampleWindowMs,
        g_lateChildSampleEveryN
    );
    return WriteJmp(at, cave, 5, "RA3 inner late child probe");
}

static bool WriteRa3InnerSchedulerRatioProbe() {
    uint8_t* at = VA(g_addr.localSchedulerRatio);
    uint8_t expected[13]{};
    BuildSchedulerRatioExpected(expected, sizeof(expected));

    if (at[0] == 0xE9 || at[0] == 0xB8) {
        Log("RA3 inner scheduler ratio probe: target already patched");
        return true;
    }
    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[13]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 inner scheduler ratio probe: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6],
            got[7], got[8], got[9], got[10], got[11], got[12]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 96, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 inner scheduler ratio probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    memcpy(p, expected, sizeof(expected));
    p += sizeof(expected);
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x6A; // push id
    *p++ = static_cast<uint8_t>(RA3_INNER_LOCAL_SCHED_RATIO);
    *p++ = 0xB8; // mov eax, &LogRa3InnerTimingNoFieldProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3InnerTimingNoFieldProbe));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("RA3 inner scheduler ratio probe: cave=%p target=%08X", cave, static_cast<unsigned>(g_addr.localSchedulerRatio));
    return WriteJmp(at, cave, sizeof(expected), "RA3 inner scheduler ratio probe");
}

static bool WriteRa3InnerSchedulerExtraProbe() {
    uint8_t* at = VA(g_addr.schedulerExtraUpdateCall);
    uint8_t expected[] = {
        0x01, 0x5D, 0x58,
        0x8B, 0x0D, 0, 0, 0, 0,
        0x8B, 0x11,
        0x8B, 0x42, 0x34,
        0x56,
        0xFF, 0xD0
    };
    *reinterpret_cast<uint32_t*>(&expected[5]) = static_cast<uint32_t>(g_addr.schedulerObjectGlobal);

    if (at[0] == 0xE9) {
        Log("RA3 inner scheduler extra probe: target already JMP patched");
        return true;
    }
    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[17]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("RA3 inner scheduler extra probe: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6],
            got[7], got[8], got[9], got[10], got[11], got[12], got[13],
            got[14], got[15], got[16]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );
    if (!cave) {
        Log("RA3 inner scheduler extra probe: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;
    *p++ = 0x01; // add [ebp+58h], ebx
    *p++ = 0x5D;
    *p++ = 0x58;
    *p++ = 0x9C; // pushfd
    *p++ = 0x60; // pushad
    *p++ = 0x53; // push ebx delta
    *p++ = 0x6A; // push offset 58h
    *p++ = 0x58;
    *p++ = 0x55; // push ebp owner
    *p++ = 0x6A; // push id
    *p++ = static_cast<uint8_t>(RA3_INNER_SCHED_EXTRA_UPDATE);
    *p++ = 0xB8; // mov eax, &LogRa3InnerTimingOffsetDeltaProbe
    *reinterpret_cast<uint32_t*>(p) =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&LogRa3InnerTimingOffsetDeltaProbe));
    p += 4;
    *p++ = 0xFF; // call eax
    *p++ = 0xD0;
    *p++ = 0x61; // popad
    *p++ = 0x9D; // popfd
    memcpy(p, expected + 3, sizeof(expected) - 3);
    p += sizeof(expected) - 3;
    *p++ = 0xE9;
    *reinterpret_cast<int32_t*>(p) = static_cast<int32_t>((at + sizeof(expected)) - (p + 4));
    p += 4;
    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("RA3 inner scheduler extra probe: cave=%p target=%08X", cave, static_cast<unsigned>(g_addr.schedulerExtraUpdateCall));
    return WriteJmp(at, cave, sizeof(expected), "RA3 inner scheduler extra probe");
}

static bool InstallRa3InnerTimingHooks() {
    if (g_addr.gameLogicUpdateFunc != 0x00521E90) {
        Log("RA3 inner timing probes: skipped non-base profile=%s", g_gameProfileName);
        return false;
    }

    if (InterlockedCompareExchange(&g_ra3InnerTimingHookInstalled, 1, 1)) {
        return true;
    }

    bool any = false;
    bool ok = true;
    if (g_hookRa3InnerPhaseFrame) {
        any = true;
        ok = WriteRa3InnerPhaseFrameProbe() && ok;
    }
    if (g_hookRa3InnerTaskCompare) {
        any = true;
        ok = WriteRa3InnerTaskReadProbe(g_addr.taskFrameCompareRead, RA3_INNER_TASK_COMPARE, false) && ok;
    }
    if (g_hookRa3InnerTaskSchedule) {
        any = true;
        ok = WriteRa3InnerTaskReadProbe(g_addr.taskFrameScheduleRead, RA3_INNER_TASK_SCHEDULE, true) && ok;
    }
    if (g_hookRa3InnerLateChild) {
        any = true;
        ok = WriteRa3InnerLateChildProbe() && ok;
    }
    if (g_hookRa3InnerSchedulerRatio) {
        any = true;
        ok = WriteRa3InnerSchedulerRatioProbe() && ok;
    }
    if (g_hookRa3InnerSchedulerExtra) {
        any = true;
        ok = WriteRa3InnerSchedulerExtraProbe() && ok;
    }

    if (!any) {
        Log("RA3 inner timing probes: no per-site probes enabled");
        return true;
    }

    if (ok) {
        InterlockedExchange(&g_ra3InnerTimingHookInstalled, 1);
    }
    return ok;
}

static bool HookSchedulerFrameFrequencyOnly() {
    if (g_originalSchedulerFrame) {
        return true;
    }

    return HookSchedulerFrameArgScale(1000);
}

static void InstallRa3UpdateFrequencyHooks() {
    if (g_addr.engineFamily != ENGINE_RA3) {
        return;
    }

    if (g_hookRa3SchedulerFrame) {
        HookSchedulerFrameFrequencyOnly();
    }
    if (g_hookRa3PhaseUpdate || g_hookRa3PhaseScopeClockProbe || g_hookRa3Scheduler50RwProbe ||
        g_hookRa3B67A0Probe || g_hookRa3PendingTimedAction) {
        HookGameLogicPhase1Cadence();
    }
    if (g_hookRa3DrawablePass) {
        HookRa3DrawablePassFrequency();
    }
    if (g_hookRa3ObjectDirty) {
        HookRa3ObjectDirtyFrequency();
    }
    if (g_hookRa3RuntimeDrawableFlags) {
        HookRuntimeDrawableFlagSet();
        HookRuntimeDrawableFlagClear();
    }
    if (g_hookRa3LiveConditionSetters) {
        HookLiveConditionSetOne();
        HookLiveConditionSetMask();
    }
    if (g_hookRa3Scheduler50RwProbe) {
        InstallRa3Scheduler50RwProbes();
    }
    if (g_hookRa3InnerTiming) {
        InstallRa3InnerTimingHooks();
    }
    if (g_hookRa3B67A0Probe) {
        InstallRa3B67A0EntryProbe();
    }
    if (g_hookRa3B67A0Subcalls) {
        InstallRa3B67A0SubcallProbes();
    }
    if (g_hookRa3PendingTimedAction) {
        InstallRa3PendingTimedActionProbes();
    }
    if (g_hookRa3DurationConversionProbe) {
        InstallRa3DurationConversionProbe();
    }
    if (g_hookRa3VirtualTaskProbe) {
        InstallRa3VirtualTaskProbe();
    }
    if (g_hookRa3LaserFreshnessProbe) InstallRa3LaserFreshnessProbe();
}

static void Log120Diagnostics() {
    LONG schedulerCalls = InterlockedExchange(&g_schedulerCallCount, 0);
    LONG splitCalls = InterlockedExchange(&g_splitSchedulerCallCount, 0);
    LONG cadenceCalls = InterlockedExchange(&g_cadenceSchedulerCallCount, 0);
    LONG cadenceSkips = InterlockedExchange(&g_cadenceSchedulerSkipCount, 0);
    LONG phase1Calls = InterlockedExchange(&g_phase1LogicCallCount, 0);
    LONG phase1Runs = InterlockedExchange(&g_phase1LogicRunCount, 0);
    LONG phase1Downgrades = InterlockedExchange(&g_phase1LogicDowngradeCount, 0);
    LONG drawablePasses = InterlockedExchange(&g_drawablePassCount, 0);
    LONG terrainCalls = InterlockedExchange(&g_terrainRenderCount, 0);
    LONG unitCalls = InterlockedExchange(&g_unitRenderCount, 0);
    LONG structureCalls = InterlockedExchange(&g_structureRenderCount, 0);
    LONG presentCalls = InterlockedExchange(&g_presentCallCount, 0);
    LONG drawableMax = InterlockedExchange(&g_drawableListMax, g_drawableListLast);

    Log(
        "120diag: preset=%d mode=%d schedulerCalls=%ld splitCalls=%ld cadenceCalls=%ld cadenceSkips=%ld cadence=%d/%d phase1Calls=%ld phase1Runs=%ld phase1Downgrades=%ld phase1Cadence=%d/%d phase1SkipMode=%d cadenceArmed=%ld gameplayOnly=%d gameplaySignals=%ld signalThreshold=%d incomingFrame=%d virtualFrame=%d drawablePasses=%ld drawableLast=%ld drawableMax=%ld terrainCalls=%ld unitCalls=%ld structureCalls=%ld presentCalls=%ld presentGate=%ld presentFps=%d",
        g_selectedFpsPreset,
        g_diag120Mode,
        schedulerCalls,
        splitCalls,
        cadenceCalls,
        cadenceSkips,
        g_schedulerUpdateNumerator,
        g_schedulerUpdateDenominator,
        phase1Calls,
        phase1Runs,
        phase1Downgrades,
        g_phase1UpdateNumerator,
        g_phase1UpdateDenominator,
        g_phase1SkipInsteadOfDowngrade,
        InterlockedCompareExchange(&g_cadenceGameplayArmed, 0, 0),
        g_cadenceGameplayOnly,
        InterlockedCompareExchange(&g_cadenceGameplaySignalCount, 0, 0),
        g_cadenceGameplaySignalThreshold,
        g_lastSchedulerFrame,
        g_lastVirtualSchedulerFrame,
        drawablePasses,
        g_drawableListLast,
        drawableMax,
        terrainCalls,
        unitCalls,
        structureCalls,
        presentCalls,
        InterlockedCompareExchange(&g_presentFrameGate, 0, 0),
        g_presentFrameGateFps
    );
}

extern "C" __declspec(noinline)
int __stdcall NextSchedulerRatio() {
    LONG c = InterlockedIncrement(&g_ratioCounter);

    int base = g_ratioBase;
    if (base < 1) {
        base = 1;
    }

    int every = g_ratioExtraEvery;
    if (every > 0 && (c % every) == 0) {
        return base + 1;
    }

    return base;
}

static void BuildSchedulerRatioExpected(uint8_t* out, size_t len) {
    if (!out || len < 13) {
        return;
    }

    out[0] = 0xA1;
    *reinterpret_cast<uint32_t*>(out + 1) = static_cast<uint32_t>(g_addr.frameCapGlobal);
    out[5] = 0x33;
    out[6] = 0xD2;
    out[7] = 0xF7;
    out[8] = 0x35;
    *reinterpret_cast<uint32_t*>(out + 9) = static_cast<uint32_t>(g_addr.frameMinGlobal);
}

static bool PatchSchedulerRatioConstant(int ratio) {
    uint8_t* at = VA(g_addr.localSchedulerRatio);

    uint8_t expected[13]{};
    BuildSchedulerRatioExpected(expected, sizeof(expected));

    uint8_t patch[] = {
        0xB8,
        static_cast<uint8_t>(ratio & 0xff),
        static_cast<uint8_t>((ratio >> 8) & 0xff),
        static_cast<uint8_t>((ratio >> 16) & 0xff),
        static_cast<uint8_t>((ratio >> 24) & 0xff),
        0x90, 0x90, 0x90, 0x90,
        0x90, 0x90, 0x90, 0x90
    };

    if (at[0] == 0xB8) {
        return WriteBytes(at, patch, sizeof(patch), "scheduler ratio constant repatch");
    }

    if (at[0] == 0xE9) {
        Log("scheduler ratio constant: already dither JMP patched; restart game to change mode");
        return true;
    }

    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[13]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("scheduler ratio constant: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6],
            got[7], got[8], got[9], got[10], got[11], got[12]);
        return false;
    }

    return WriteBytes(at, patch, sizeof(patch), "scheduler ratio constant patch");
}

static bool PatchSchedulerRatioDither() {
    uint8_t* at = VA(g_addr.localSchedulerRatio);

    if (at[0] == 0xE9) {
        return true;
    }

    if (at[0] == 0xB8) {
        Log("scheduler ratio dither: constant patch already present; restart game to change mode");
        return true;
    }

    uint8_t expected[13]{};
    BuildSchedulerRatioExpected(expected, sizeof(expected));

    if (!BytesEqual(at, expected, sizeof(expected))) {
        uint8_t got[13]{};
        ReadBytesSafe(at, got, sizeof(got));
        Log("scheduler ratio dither: expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6],
            got[7], got[8], got[9], got[10], got[11], got[12]);
        return false;
    }

    uint8_t* cave = reinterpret_cast<uint8_t*>(
        VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE)
    );

    if (!cave) {
        Log("scheduler ratio dither: cave alloc failed err=%lu", GetLastError());
        return false;
    }

    uint8_t* p = cave;

    *p++ = 0x51; // push ecx
    *p++ = 0x52; // push edx

    *p++ = 0xE8; // call NextSchedulerRatio
    *reinterpret_cast<int32_t*>(p) =
        static_cast<int32_t>(reinterpret_cast<uint8_t*>(&NextSchedulerRatio) - (p + 4));
    p += 4;

    *p++ = 0x5A; // pop edx
    *p++ = 0x59; // pop ecx

    *p++ = 0xE9; // jmp back after overwritten 13 bytes
    *reinterpret_cast<int32_t*>(p) =
        static_cast<int32_t>((at + 13) - (p + 4));
    p += 4;

    FlushInstructionCache(GetCurrentProcess(), cave, static_cast<SIZE_T>(p - cave));

    Log("scheduler ratio dither: cave=%p base=%d extra_every=%d", cave, g_ratioBase, g_ratioExtraEvery);
    return WriteJmp(at, cave, 13, "scheduler ratio dither patch");
}

static bool MaskZero(const uint32_t* m) {
    for (size_t i = 0; i < MASK_DWORDS; ++i) {
        if (m[i] != 0) {
            return false;
        }
    }
    return true;
}

static bool MaskAny(const uint32_t* m) {
    return !MaskZero(m);
}

static void MaskSetBit(uint32_t* m, size_t bit) {
    size_t dword = bit / 32;
    if (dword >= MASK_DWORDS) {
        return;
    }

    m[dword] |= 1u << (bit % 32);
}

static void ResetConstructionFallbackMasks() {
    for (size_t i = 0; i < MASK_DWORDS; ++i) {
        g_underConstructionMask[i] = 0;
        g_constructionActiveMask[i] = 0;
    }

    MaskSetBit(g_constructionActiveMask, MODEL_CONDITION_AWAITING_CONSTRUCTION);
    MaskSetBit(g_constructionActiveMask, MODEL_CONDITION_PARTIALLY_CONSTRUCTED);
    MaskSetBit(g_constructionActiveMask, MODEL_CONDITION_ACTIVELY_BEING_CONSTRUCTED);
    MaskSetBit(g_constructionActiveMask, MODEL_CONDITION_ACTIVELY_CONSTRUCTING);

    for (size_t i = 0; i < MASK_DWORDS; ++i) {
        g_underConstructionMask[i] = g_constructionActiveMask[i];
    }
}

static bool MaskHasUnderConstruction(const uint32_t* m) {
    for (size_t i = 0; i < MASK_DWORDS; ++i) {
        if ((m[i] & g_underConstructionMask[i]) != 0) {
            return true;
        }
    }

    return false;
}

static bool MaskHasConstructionActive(const uint32_t* m) {
    for (size_t i = 0; i < MASK_DWORDS; ++i) {
        if ((m[i] & g_constructionActiveMask[i]) != 0) {
            return true;
        }
    }

    return false;
}

static void MaskOrConstructionActive(uint32_t* m) {
    for (size_t i = 0; i < MASK_DWORDS; ++i) {
        m[i] |= g_constructionActiveMask[i];
    }
}

static void MaskFormat(const uint32_t* m, char* out, size_t outSize);

static bool ResolveConditionMask(const char* name, uint32_t* outMask) {
    for (size_t i = 0; i < MASK_DWORDS; ++i) {
        outMask[i] = 0;
    }

    if (!g_addr.modelConditionMaskFromName) {
        return false;
    }

    __try {
        auto fn = reinterpret_cast<ModelConditionMaskFromNameFn>(
            VA(g_addr.modelConditionMaskFromName)
        );
        fn(outMask, name);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("condition mask resolve exception name=%s", name);
        return false;
    }

    return MaskAny(outMask);
}

static bool ResolveUnderConstructionMask() {
    if (g_addr.engineFamily != ENGINE_RA3 || g_underConstructionMaskResolved) {
        return g_underConstructionMaskResolved;
    }

    ResetConstructionFallbackMasks();

    const char* constructionNames[] = {
        "UNDER_CONSTRUCTION",
        "AWAITING_CONSTRUCTION",
        "PARTIALLY_CONSTRUCTED",
        "ACTIVELY_BEING_CONSTRUCTED",
        "ACTIVELY_CONSTRUCTING",
        "BUILD_BEING_CANCELED"
    };

    uint32_t resolved[MASK_DWORDS]{};
    bool resolvedAny = false;
    for (const char* name : constructionNames) {
        uint32_t extra[MASK_DWORDS]{};
        if (!ResolveConditionMask(name, extra)) {
            Log("construction-active mask resolve returned zero name=%s", name);
            continue;
        }

        for (size_t i = 0; i < MASK_DWORDS; ++i) {
            resolved[i] |= extra[i];
        }
        resolvedAny = true;
    }

    if (resolvedAny) {
        for (size_t i = 0; i < MASK_DWORDS; ++i) {
            g_underConstructionMask[i] = resolved[i];
            g_constructionActiveMask[i] = resolved[i];
        }
    } else {
        char fallbackMask[256]{};
        MaskFormat(g_constructionActiveMask, fallbackMask, sizeof(fallbackMask));
        Log("construction-active mask resolver unavailable; using model-condition fallback=[%s]", fallbackMask);
    }

    g_underConstructionMaskResolved = true;

    char underMask[256]{};
    char activeMask[256]{};
    MaskFormat(g_underConstructionMask, underMask, sizeof(underMask));
    MaskFormat(g_constructionActiveMask, activeMask, sizeof(activeMask));
    Log("Resolved UNDER_CONSTRUCTION mask=[%s] constructionActive=[%s]", underMask, activeMask);
    return true;
}

static bool LiveMaskHasUnderConstruction(uintptr_t objectPtr) {
    if (!objectPtr || !g_addr.liveConditionMaskOffset) {
        return false;
    }

    __try {
        uint32_t* mask = reinterpret_cast<uint32_t*>(objectPtr + g_addr.liveConditionMaskOffset);
        for (size_t i = 0; i < MASK_DWORDS && i < LIVE_CONDITION_MASK_DWORDS; ++i) {
            if ((mask[i] & g_constructionActiveMask[i]) != 0) {
                return true;
            }
        }

        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool LiveObjectHasConstructionActive(uint32_t objectPtr) {
    return LiveMaskHasUnderConstruction(objectPtr);
}

static void FormatLiveMask(uintptr_t objectPtr, char* out, size_t outSize) {
    out[0] = '\0';
    if (!objectPtr || !g_addr.liveConditionMaskOffset) {
        strcpy_s(out, outSize, "<null>");
        return;
    }

    __try {
        uint32_t* mask = reinterpret_cast<uint32_t*>(objectPtr + g_addr.liveConditionMaskOffset);
        char part[32]{};
        for (size_t i = 0; i < 4 && i < LIVE_CONDITION_MASK_DWORDS; ++i) {
            sprintf_s(part, "%08X", mask[i]);
            strcat_s(out, outSize, part);
            if (i + 1 < 4 && i + 1 < LIVE_CONDITION_MASK_DWORDS) {
                strcat_s(out, outSize, " ");
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        strcpy_s(out, outSize, "<bad>");
    }
}

static void MaskOr(uint32_t* dst, const uint32_t* src) {
    for (size_t i = 0; i < MASK_DWORDS; ++i) {
        dst[i] |= src[i];
    }
}

static void MaskFormat(const uint32_t* m, char* out, size_t outSize) {
    out[0] = '\0';
    char part[32]{};

    for (size_t i = 0; i < MASK_DWORDS; ++i) {
        sprintf_s(part, "%08X", m[i]);
        strcat_s(out, outSize, part);
        if (i + 1 < MASK_DWORDS) {
            strcat_s(out, outSize, " ");
        }
    }
}

static void StoreDefaultState(uintptr_t ptr) {
    LONG index = InterlockedIncrement(&g_defaultStateCount) - 1;
    if (index >= 0 && index < static_cast<LONG>(sizeof(g_defaultStatePtrs) / sizeof(g_defaultStatePtrs[0]))) {
        g_defaultStatePtrs[index] = ptr;
    }
}

static void ApplySeenRequiredToDefaultStates() {
    LONG count = g_defaultStateCount;
    LONG max = static_cast<LONG>(sizeof(g_defaultStatePtrs) / sizeof(g_defaultStatePtrs[0]));
    if (count > max) {
        count = max;
    }

    for (LONG i = 0; i < count; ++i) {
        uintptr_t ptr = g_defaultStatePtrs[i];
        if (!ptr) {
            continue;
        }

        __try {
            uint32_t* excluded = reinterpret_cast<uint32_t*>(ptr + STATE_EXCLUDED_MASK);
            MaskOr(excluded, g_seenRequiredUnion);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // Ignore stale/bad pointers.
        }
    }
}

static bool UsesUprisingModelConditionStateMaskLayout() {
    return g_addr.modelConditionStateParser == VA_MODEL_CONDITION_STATE_PARSER;
}

static bool UsesBaseRa3ModelConditionStateMaskLayout() {
    return g_addr.modelConditionStateParser == VA_BASE_RA3_MODEL_CONDITION_STATE_PARSER;
}

struct ModelConditionStateMaskLayout {
    const char* name;
    size_t requiredOffset;
    size_t excludedOffset;
};

static bool GetCurrentModelConditionStateMaskLayout(ModelConditionStateMaskLayout* layout) {
    if (!layout) {
        return false;
    }

    if (UsesUprisingModelConditionStateMaskLayout()) {
        layout->name = "uprising";
        layout->requiredOffset = UPRISING_STATE_REQUIRED_MASK;
        layout->excludedOffset = UPRISING_STATE_EXCLUDED_MASK;
        return true;
    }

    if (UsesBaseRa3ModelConditionStateMaskLayout()) {
        layout->name = "base-ra3";
        layout->requiredOffset = BASE_RA3_STATE_REQUIRED_MASK;
        layout->excludedOffset = BASE_RA3_STATE_EXCLUDED_MASK;
        return true;
    }

    return false;
}

static bool IsSanePositiveFloat(float value) {
    uint32_t bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    if ((bits & 0x80000000u) != 0) {
        return false;
    }

    uint32_t exponent = bits & 0x7F800000u;
    if (exponent == 0 || exponent == 0x7F800000u) {
        return false;
    }

    return value > 0.0001f && value < 10000.0f;
}

static void ScaleModelConditionFloatField(uintptr_t statePtr, size_t offset, int perMille) {
    float original = 0.0f;

    __try {
        original = *reinterpret_cast<float*>(statePtr + offset);
        if (!IsSanePositiveFloat(original)) {
            return;
        }

        float scaled = original * (static_cast<float>(perMille) / 1000.0f);
        if (!IsSanePositiveFloat(scaled)) {
            return;
        }

        *reinterpret_cast<float*>(statePtr + offset) = scaled;
        InterlockedIncrement(&g_modelConditionAnimationScalePatchCount);

        LONG logIndex = InterlockedIncrement(&g_modelConditionAnimationScaleLogCount);
        if (g_logModelConditionAnimationScale && logIndex <= g_maxModelConditionAnimationLogs) {
            Log(
                "ModelConditionAnimationScale #%ld profile=%s ptr=%08X offset=%03X original=%g scaled=%g perMille=%d",
                logIndex,
                g_gameProfileName,
                static_cast<uint32_t>(statePtr),
                static_cast<unsigned>(offset),
                original,
                scaled,
                perMille
            );
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LONG logIndex = InterlockedIncrement(&g_modelConditionAnimationScaleLogCount);
        if (g_logModelConditionAnimationScale && logIndex <= g_maxModelConditionAnimationLogs) {
            Log(
                "ModelConditionAnimationScale exception profile=%s ptr=%08X offset=%03X",
                g_gameProfileName,
                static_cast<uint32_t>(statePtr),
                static_cast<unsigned>(offset)
            );
        }
    }
}

static void Apply60ModelConditionAnimationScale(uintptr_t statePtr) {
    if (!g_patch60ModelConditionAnimationScale ||
        g_addr.engineFamily != ENGINE_RA3 ||
        g_selectedFpsPreset != 60 ||
        !statePtr) {
        return;
    }

    int perMille = g_modelConditionAnimationScalePerMille;
    if (perMille < 250) {
        perMille = 250;
    }
    if (perMille > 1000) {
        perMille = 1000;
    }

    if (g_addr.modelConditionStateParser == VA_BASE_RA3_MODEL_CONDITION_STATE_PARSER) {
        ScaleModelConditionFloatField(statePtr, 0x11C, perMille);
        ScaleModelConditionFloatField(statePtr, 0x120, perMille);
        ScaleModelConditionFloatField(statePtr, 0x124, perMille);
        return;
    }

    ScaleModelConditionFloatField(statePtr, 0xE8, perMille);
}

static void InspectOrPatchState(uintptr_t statePtr) {
    if (!statePtr) {
        return;
    }

    ModelConditionStateMaskLayout layout{};
    if (!GetCurrentModelConditionStateMaskLayout(&layout)) {
        return;
    }

    __try {
        uint32_t* required = reinterpret_cast<uint32_t*>(statePtr + layout.requiredOffset);
        uint32_t* excluded = reinterpret_cast<uint32_t*>(statePtr + layout.excludedOffset);

        bool requiredZero = MaskZero(required);
        bool requiredConstructionActive = MaskHasConstructionActive(required);

        if (MaskAny(required)) {
            MaskOr(g_seenRequiredUnion, required);

            if (g_patchDefaultExcludeSeen) {
                ApplySeenRequiredToDefaultStates();
            }
        } else {
            StoreDefaultState(statePtr);

            if (g_patchDefaultExcludeSeen && MaskAny(g_seenRequiredUnion)) {
                MaskOr(excluded, g_seenRequiredUnion);
                InterlockedIncrement(&g_statePatchCount);
            }
        }

        if (g_patchNonConstructionExcludeUnderConstruction && !requiredConstructionActive &&
            !MaskHasConstructionActive(excluded)) {
            MaskOrConstructionActive(excluded);
            InterlockedIncrement(&g_underConstructionStatePatchCount);
        }

        LONG logIndex = InterlockedIncrement(&g_stateLogCount);
        if (g_logStates && logIndex <= g_maxStateLogs) {
            char req[256]{};
            char exc[256]{};
            char uni[256]{};

            MaskFormat(required, req, sizeof(req));
            MaskFormat(excluded, exc, sizeof(exc));
            MaskFormat(g_seenRequiredUnion, uni, sizeof(uni));

            Log(
                "ModelConditionState #%ld layout=%s ptr=%08X reqOff=%03X excOff=%03X requiredZero=%d requiredConstructionActive=%d patchedDefaultExcludeSeen=%d patchNonConstructionExcludeUnderConstruction=%d req=[%s] exc=[%s] union=[%s]",
                logIndex,
                layout.name,
                static_cast<uint32_t>(statePtr),
                static_cast<unsigned>(layout.requiredOffset),
                static_cast<unsigned>(layout.excludedOffset),
                requiredZero ? 1 : 0,
                requiredConstructionActive ? 1 : 0,
                g_patchDefaultExcludeSeen ? 1 : 0,
                g_patchNonConstructionExcludeUnderConstruction ? 1 : 0,
                req,
                exc,
                uni
            );
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log(
            "ModelConditionState inspect exception layout=%s ptr=%08X",
            layout.name,
            static_cast<uint32_t>(statePtr)
        );
    }
}

static bool IsByteBool(uint8_t value) {
    return value == 0 || value == 1;
}

static bool IsLikelyBaseRa3ModelConditionState(uintptr_t statePtr) {
    if (!statePtr) {
        return false;
    }

    __try {
        float defaultAnimFactor = *reinterpret_cast<float*>(statePtr + 0x124);
        if (!IsSanePositiveFloat(defaultAnimFactor)) {
            return false;
        }

        const uint8_t* flags = reinterpret_cast<const uint8_t*>(statePtr + 0x140);
        for (size_t i = 0; i <= 8; ++i) {
            if (!IsByteBool(flags[i])) {
                return false;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }

    return true;
}

static void InspectOrPatchBaseRa3ModuleStateArrays(uintptr_t modulePtr) {
    static constexpr size_t BASE_STATE_ARRAY_WRAPPERS[] = {
        0x1D0,
        0x1D4,
        0x1E4,
        0x1E8
    };

    uint32_t wrappersSeen = 0;
    uint32_t childrenSeen = 0;
    uint32_t statesPatched = 0;

    for (size_t wrapperOffset : BASE_STATE_ARRAY_WRAPPERS) {
        __try {
            uintptr_t wrapper = *reinterpret_cast<uint32_t*>(modulePtr + wrapperOffset);
            if (!wrapper) {
                continue;
            }

            uint32_t count = *reinterpret_cast<uint32_t*>(wrapper);
            uint32_t* childArray = *reinterpret_cast<uint32_t**>(wrapper + 4);
            if (!childArray || count == 0 || count > 512) {
                continue;
            }

            wrappersSeen++;
            for (uint32_t i = 0; i < count; ++i) {
                uintptr_t childPtr = childArray[i];
                if (!childPtr) {
                    continue;
                }

                childrenSeen++;
                if (!IsLikelyBaseRa3ModelConditionState(childPtr)) {
                    continue;
                }

                InspectOrPatchState(childPtr);
                statesPatched++;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            Log(
                "BaseModuleStateArray exception module=%08X wrapperOff=%03X",
                static_cast<uint32_t>(modulePtr),
                static_cast<unsigned>(wrapperOffset)
            );
        }
    }

    LONG logIndex = InterlockedIncrement(&g_moduleLogCount);
    if (g_logModuleStatePatches && logIndex <= g_maxModuleStateLogs) {
        Log(
            "BaseModuleStateArray #%ld module=%08X wrappers=%u children=%u candidateStates=%u totalUcExcluded=%ld",
            logIndex,
            static_cast<uint32_t>(modulePtr),
            wrappersSeen,
            childrenSeen,
            statesPatched,
            InterlockedCompareExchange(&g_underConstructionStatePatchCount, 0, 0)
        );
    }
}

static void InspectOrPatchModuleStates(uintptr_t modulePtr) {
    if (!modulePtr || !g_patchModuleStatesExcludeUnderConstruction) {
        return;
    }

    if (UsesBaseRa3ModelConditionStateMaskLayout()) {
        if (g_patchBaseRa3ModuleStateArrayScan) {
            InspectOrPatchBaseRa3ModuleStateArrays(modulePtr);
        } else if (g_logModuleStatePatches) {
            LONG logIndex = InterlockedIncrement(&g_moduleLogCount);
            if (logIndex <= g_maxModuleStateLogs) {
                Log(
                    "BaseModuleStateArray scan skipped module=%08X; using base ModelConditionState parser/factory hooks",
                    static_cast<uint32_t>(modulePtr)
                );
            }
        }
        return;
    }

    __try {
        uint32_t count = *reinterpret_cast<uint32_t*>(modulePtr + 0x1E0);
        uint32_t* stateArray = *reinterpret_cast<uint32_t**>(modulePtr + 0x1E4);

        if (!stateArray || count == 0 || count > 512) {
            return;
        }

        bool moduleHasUnderConstructionState = false;
        uint32_t underConstructionStates = 0;

        for (uint32_t i = 0; i < count; ++i) {
            uintptr_t statePtr = stateArray[i];
            if (!statePtr) {
                continue;
            }

            uint32_t* required = reinterpret_cast<uint32_t*>(statePtr + STATE_REQUIRED_MASK);
            if (MaskHasConstructionActive(required)) {
                moduleHasUnderConstructionState = true;
                underConstructionStates++;
            }
        }

        if (!moduleHasUnderConstructionState) {
            return;
        }

        uint32_t patchedStates = 0;
        for (uint32_t i = 0; i < count; ++i) {
            uintptr_t statePtr = stateArray[i];
            if (!statePtr) {
                continue;
            }

            uint32_t* required = reinterpret_cast<uint32_t*>(statePtr + STATE_REQUIRED_MASK);
            uint32_t* excluded = reinterpret_cast<uint32_t*>(statePtr + STATE_EXCLUDED_MASK);

            if (!MaskHasConstructionActive(required) && !MaskHasConstructionActive(excluded)) {
                MaskOrConstructionActive(excluded);
                patchedStates++;
            }
        }

        if (patchedStates != 0) {
            InterlockedExchangeAdd(&g_modulePatchCount, static_cast<LONG>(patchedStates));
        }

        LONG logIndex = InterlockedIncrement(&g_moduleLogCount);
        if (g_logModuleStatePatches && logIndex <= g_maxModuleStateLogs) {
            Log(
                "ModuleStatePatch #%ld module=%08X count=%u underConstructionStates=%u patchedStates=%u totalPatched=%ld",
                logIndex,
                static_cast<uint32_t>(modulePtr),
                count,
                underConstructionStates,
                patchedStates,
                g_modulePatchCount
            );
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("ModuleStatePatch exception module=%08X", static_cast<uint32_t>(modulePtr));
    }
}

extern "C"
void __cdecl Hook_ModelConditionStateFactory(uint32_t p1, uint32_t p2, uint32_t* outState, uint32_t p4) {
    if (g_originalFactory) {
        g_originalFactory(p1, p2, outState, p4);
    }

    if (outState && *outState) {
        InspectOrPatchState(*outState);
    }
}

extern "C"
void __cdecl Hook_ModelConditionStateParser(uint32_t p1, uint32_t p2, uint32_t statePtr, uint32_t p4) {
    if (g_originalStateParser) {
        g_originalStateParser(p1, p2, statePtr, p4);
    }

    Apply60ModelConditionAnimationScale(statePtr);
    InspectOrPatchState(statePtr);
}

extern "C"
void __cdecl Hook_ScriptedModelDrawModuleDataParser(uint32_t p1, uint32_t p2, uint32_t modulePtr, uint32_t p4) {
    if (g_originalModuleParser) {
        g_originalModuleParser(p1, p2, modulePtr, p4);
    }

    InspectOrPatchModuleStates(modulePtr);
}

static uint32_t ReadU32Raw(uint32_t address);
static void ApplyRuntimeConstructionExperiment(uint32_t objectPtr, const char* source, bool constructionActive);

static void LogLiveConditionChange(
    const char* source,
    uint32_t objectPtr,
    bool beforeUnderConstruction,
    bool afterUnderConstruction,
    uint32_t p2,
    uint32_t p3
) {
    if (!g_hookLiveConditionLogging) {
        return;
    }

    if (beforeUnderConstruction == afterUnderConstruction && !afterUnderConstruction) {
        return;
    }

    LONG logIndex = InterlockedIncrement(&g_liveConditionLogCount);
    if (logIndex > g_maxLiveConditionLogs) {
        return;
    }

    char mask[128]{};
    FormatLiveMask(objectPtr, mask, sizeof(mask));

    uint32_t drawableOrModule = 0;
    uint32_t drawData = 0;
    __try {
        drawableOrModule = g_addr.drawLinkOffset
            ? *reinterpret_cast<uint32_t*>(objectPtr + g_addr.drawLinkOffset)
            : 0;
        drawData = *reinterpret_cast<uint32_t*>(objectPtr + 0x384);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        drawableOrModule = 0;
        drawData = 0;
    }

    Log(
        "LiveCondition #%ld source=%s object=%08X beforeUC=%d afterUC=%d p2=%08X p3=%08X mask0-3=[%s] drawLinkOff=%03X drawLink=%08X draw384=%08X",
        logIndex,
        source,
        objectPtr,
        beforeUnderConstruction ? 1 : 0,
        afterUnderConstruction ? 1 : 0,
        p2,
        p3,
        mask,
        static_cast<unsigned>(g_addr.drawLinkOffset),
        drawableOrModule,
        drawData
    );
}

extern "C"
void __fastcall Hook_LiveConditionSetOne(uint32_t objectPtr, void*, uint32_t p2, uint32_t p3) {
    uintptr_t caller = RA3_HOOK_RETURN_ADDRESS_VA();
    if (g_hookRa3LiveConditionSetters) {
        InterlockedIncrement(&g_ra3LiveConditionSetOneFrequencyCount);
        RecordRa3FrequencyBucket(g_ra3LiveConditionCallerBuckets, 16, caller);
    }

    bool beforeUnderConstruction = LiveMaskHasUnderConstruction(objectPtr);

    if (g_originalLiveConditionSetOne) {
        g_originalLiveConditionSetOne(objectPtr, p2, p3);
    }

    bool afterUnderConstruction = LiveMaskHasUnderConstruction(objectPtr);
    ApplyRuntimeConstructionExperiment(objectPtr, "live_set_one", afterUnderConstruction);
    LogLiveConditionChange(
        "set_one",
        objectPtr,
        beforeUnderConstruction,
        afterUnderConstruction,
        p2,
        p3
    );
}

extern "C"
void __fastcall Hook_LiveConditionSetMask(uint32_t objectPtr, void*, uint32_t* newMask, uint32_t dirty) {
    uintptr_t caller = RA3_HOOK_RETURN_ADDRESS_VA();
    if (g_hookRa3LiveConditionSetters) {
        InterlockedIncrement(&g_ra3LiveConditionSetMaskFrequencyCount);
        RecordRa3FrequencyBucket(g_ra3LiveConditionCallerBuckets, 16, caller);
    }

    bool beforeUnderConstruction = LiveMaskHasUnderConstruction(objectPtr);

    if (g_originalLiveConditionSetMask) {
        g_originalLiveConditionSetMask(objectPtr, newMask, dirty);
    }

    bool afterUnderConstruction = LiveMaskHasUnderConstruction(objectPtr);
    ApplyRuntimeConstructionExperiment(objectPtr, "live_set_mask", afterUnderConstruction);
    LogLiveConditionChange(
        "set_mask",
        objectPtr,
        beforeUnderConstruction,
        afterUnderConstruction,
        reinterpret_cast<uint32_t>(newMask),
        dirty
    );
}

static uint32_t ReadU32Raw(uint32_t address) {
    __try {
        return *reinterpret_cast<uint32_t*>(address);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static bool WriteU32Raw(uint32_t address, uint32_t value) {
    __try {
        *reinterpret_cast<uint32_t*>(address) = value;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void LogRuntimeConstructionExperiment(
    const char* source,
    uint32_t objectPtr,
    uint32_t beforeFlags,
    uint32_t afterFlags,
    uint32_t primaryModule,
    const char* action
) {
    if (!g_logRuntimeConstructionExperiments) {
        return;
    }

    LONG logIndex = InterlockedIncrement(&g_runtimeConstructionLogCount);
    if (logIndex > g_maxRuntimeConstructionLogs) {
        return;
    }

    char mask[128]{};
    FormatLiveMask(objectPtr, mask, sizeof(mask));

    Log(
        "RuntimeConstruction #%ld source=%s action=%s object=%08X flagsOff=%03X flags=%08X->%08X changed=%08X primaryModule=%08X mask0-3=[%s]",
        logIndex,
        source,
        action,
        objectPtr,
        static_cast<unsigned>(g_addr.runtimeFlagsOffset),
        beforeFlags,
        afterFlags,
        beforeFlags ^ afterFlags,
        primaryModule,
        mask
    );
}

static void DirtyRuntimeConstructionObject(uint32_t objectPtr, const char* source) {
    if (!g_runtimeConstructionDirty || !objectPtr || !g_addr.objectRenderDirty) {
        return;
    }

    __try {
        auto dirty = reinterpret_cast<ObjectRenderDirtyFn>(VA(g_addr.objectRenderDirty));
        dirty(objectPtr);
        InterlockedIncrement(&g_runtimeConstructionDirtyCount);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("RuntimeConstruction dirty exception source=%s object=%08X", source, objectPtr);
    }
}

static uint32_t GetPrimaryDrawModuleForObject(uint32_t objectPtr) {
    if (!objectPtr || !g_addr.objectPrimaryDrawModule) {
        return 0;
    }

    __try {
        auto getPrimary = reinterpret_cast<ObjectPrimaryDrawModuleFn>(VA(g_addr.objectPrimaryDrawModule));
        return getPrimary(objectPtr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void RefreshPrimaryDrawModule(uint32_t objectPtr, uint32_t primaryModule, const char* source) {
    if (!g_runtimeConstructionRefreshPrimaryModule || !objectPtr || !primaryModule) {
        return;
    }

    uint32_t vtable = ReadU32Raw(primaryModule);
    uint32_t fnPtr = vtable ? ReadU32Raw(vtable + 0xA0) : 0;
    if (!fnPtr) {
        return;
    }

    __try {
        auto refresh = reinterpret_cast<DrawModuleRefreshFn>(fnPtr);
        refresh(primaryModule, objectPtr, 1);
        InterlockedIncrement(&g_runtimeConstructionRefreshCount);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("RuntimeConstruction primary refresh exception source=%s object=%08X module=%08X fn=%08X",
            source, objectPtr, primaryModule, fnPtr);
    }
}

static void ApplyRuntimeConstructionExperiment(uint32_t objectPtr, const char* source, bool constructionActive) {
    if (g_addr.engineFamily != ENGINE_RA3 || !g_patchRuntimeConstructionExperiments || !objectPtr) {
        return;
    }

    if (!g_addr.runtimeFlagsOffset) {
        return;
    }

    uint32_t flagsAddress = objectPtr + static_cast<uint32_t>(g_addr.runtimeFlagsOffset);
    uint32_t beforeFlags = ReadU32Raw(flagsAddress);
    uint32_t afterFlags = beforeFlags;
    uint32_t primaryModule = GetPrimaryDrawModuleForObject(objectPtr);
    const char* action = constructionActive ? "active" : "inactive";

    if (constructionActive) {
        if (g_patchRuntimeConstructionLiveMaskClear &&
            g_runtimeConstructionAllowLiveMaskClear &&
            g_addr.liveConditionMaskOffset) {
            bool liveMaskChanged = false;
            for (size_t i = 0; i < 4; ++i) {
                uint32_t clearMask = g_runtimeConstructionLiveClearMask[i] & ~g_underConstructionMask[i];
                if (!clearMask) {
                    continue;
                }

                uint32_t maskAddress = objectPtr +
                    static_cast<uint32_t>(g_addr.liveConditionMaskOffset + i * sizeof(uint32_t));
                uint32_t beforeMask = ReadU32Raw(maskAddress);
                uint32_t afterMask = beforeMask & ~clearMask;
                if (afterMask != beforeMask && WriteU32Raw(maskAddress, afterMask)) {
                    liveMaskChanged = true;
                }
            }

            if (liveMaskChanged) {
                InterlockedIncrement(&g_runtimeConstructionPatchCount);
                action = "live_mask";
            }
        }

        afterFlags &= ~g_runtimeConstructionFlagClearMask;
        afterFlags |= g_runtimeConstructionFlagOrMask;

        if (afterFlags != beforeFlags && WriteU32Raw(flagsAddress, afterFlags)) {
            InterlockedIncrement(&g_runtimeConstructionPatchCount);
            if (strcmp(action, "live_mask") != 0) {
                action = "flags";
            }
        } else if (afterFlags != beforeFlags) {
            action = "write_failed";
        }
    }

    DirtyRuntimeConstructionObject(objectPtr, source);
    if (constructionActive) {
        RefreshPrimaryDrawModule(objectPtr, primaryModule, source);
    }

    if (constructionActive || beforeFlags != afterFlags) {
        LogRuntimeConstructionExperiment(source, objectPtr, beforeFlags, ReadU32Raw(flagsAddress), primaryModule, action);
    }
}

static void LogRuntimeDrawableFlagChange(
    const char* source,
    uint32_t subobjectPtr,
    uint32_t drawablePtr,
    uint32_t beforeFlags,
    uint32_t afterFlags
) {
    constexpr uint32_t interesting = 0x0001C000;
    if (!g_logRuntimeDrawableFlags || ((beforeFlags ^ afterFlags) & interesting) == 0) {
        return;
    }

    LONG logIndex = InterlockedIncrement(&g_runtimeFlagLogCount);
    if (logIndex > g_maxRuntimeDrawableFlagLogs) {
        return;
    }

    Log(
        "RuntimeDrawableFlags #%ld source=%s subobject=%08X drawable=%08X flagsOff=%03X before=%08X after=%08X changed=%08X bits4000=%d/%d bits8000=%d/%d bit10000=%d/%d",
        logIndex,
        source,
        subobjectPtr,
        drawablePtr,
        static_cast<unsigned>(g_addr.runtimeFlagsOffset),
        beforeFlags,
        afterFlags,
        beforeFlags ^ afterFlags,
        (beforeFlags & 0x4000) ? 1 : 0,
        (afterFlags & 0x4000) ? 1 : 0,
        (beforeFlags & 0x8000) ? 1 : 0,
        (afterFlags & 0x8000) ? 1 : 0,
        (beforeFlags & 0x10000) ? 1 : 0,
        (afterFlags & 0x10000) ? 1 : 0
    );
}

void __fastcall Hook_RuntimeDrawableFlagSet(void* self, void*, uint32_t arg) {
    uintptr_t caller = RA3_HOOK_RETURN_ADDRESS_VA();
    uint32_t subobjectPtr = reinterpret_cast<uint32_t>(self);
    uint32_t drawablePtr = ReadU32Raw(subobjectPtr - 0x1C);
    uint32_t flagsAddress = drawablePtr && g_addr.runtimeFlagsOffset
        ? drawablePtr + static_cast<uint32_t>(g_addr.runtimeFlagsOffset)
        : 0;
    uint32_t beforeFlags = flagsAddress ? ReadU32Raw(flagsAddress) : 0;

    InterlockedIncrement(&g_runtimeFlagSetCount);
    if (g_hookRa3RuntimeDrawableFlags) {
        InterlockedIncrement(&g_ra3RuntimeFlagSetFrequencyCount);
        RecordRa3FrequencyBucket(g_ra3RuntimeFlagCallerBuckets, 16, caller);
    }
    if (g_originalRuntimeFlagSet) {
        g_originalRuntimeFlagSet(self, arg);
    }

    if (drawablePtr && LiveMaskHasUnderConstruction(drawablePtr)) {
        ApplyRuntimeConstructionExperiment(drawablePtr, "runtime_flag_set", true);
    }

    uint32_t afterFlags = flagsAddress ? ReadU32Raw(flagsAddress) : 0;
    LogRa3RuntimeFlagFrequencyChange("set", subobjectPtr, drawablePtr, beforeFlags, afterFlags, caller);
    LogRuntimeDrawableFlagChange("set", subobjectPtr, drawablePtr, beforeFlags, afterFlags);
}

void __fastcall Hook_RuntimeDrawableFlagClear(void* self, void*) {
    uintptr_t caller = RA3_HOOK_RETURN_ADDRESS_VA();
    uint32_t subobjectPtr = reinterpret_cast<uint32_t>(self);
    uint32_t drawablePtr = ReadU32Raw(subobjectPtr - 0x1C);
    uint32_t flagsAddress = drawablePtr && g_addr.runtimeFlagsOffset
        ? drawablePtr + static_cast<uint32_t>(g_addr.runtimeFlagsOffset)
        : 0;
    uint32_t beforeFlags = flagsAddress ? ReadU32Raw(flagsAddress) : 0;

    InterlockedIncrement(&g_runtimeFlagClearCount);
    if (g_hookRa3RuntimeDrawableFlags) {
        InterlockedIncrement(&g_ra3RuntimeFlagClearFrequencyCount);
        RecordRa3FrequencyBucket(g_ra3RuntimeFlagCallerBuckets, 16, caller);
    }
    if (g_originalRuntimeFlagClear) {
        g_originalRuntimeFlagClear(self);
    }

    if (drawablePtr && LiveMaskHasUnderConstruction(drawablePtr)) {
        ApplyRuntimeConstructionExperiment(drawablePtr, "runtime_flag_clear", true);
    }

    uint32_t afterFlags = flagsAddress ? ReadU32Raw(flagsAddress) : 0;
    LogRa3RuntimeFlagFrequencyChange("clear", subobjectPtr, drawablePtr, beforeFlags, afterFlags, caller);
    LogRuntimeDrawableFlagChange("clear", subobjectPtr, drawablePtr, beforeFlags, afterFlags);
}

static bool HookModelConditionStateFactory() {
    if (g_originalFactory) {
        return true;
    }

    if (!g_addr.modelConditionStateFactory) {
        return false;
    }

    uint8_t* target = VA(g_addr.modelConditionStateFactory);

    uint8_t expected[] = { 0x56, 0x6A, 0x00, 0x6A, 0x00 };
    if (!BytesEqual(target, expected, sizeof(expected))) {
        uint8_t got[5]{};
        ReadBytesSafe(target, got, sizeof(got));
        Log("factory hook expected mismatch got=%02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4]);
        return false;
    }

    void* tramp = nullptr;
    if (!CreateTrampoline(
        target,
        reinterpret_cast<void*>(&Hook_ModelConditionStateFactory),
        5,
        "ModelConditionState factory hook",
        &tramp
    )) {
        return false;
    }

    g_originalFactory = reinterpret_cast<ModelConditionStateFactoryFn>(tramp);
    return true;
}

static bool HookModelConditionStateParser() {
    if (g_originalStateParser) {
        return true;
    }

    if (!g_addr.modelConditionStateParser) {
        return false;
    }

    uint8_t* target = VA(g_addr.modelConditionStateParser);

    size_t hookLen = 0;
    uint8_t uprisingExpected[] = { 0x55, 0x8B, 0x6C, 0x24, 0x10 };
    uint8_t baseExpected[] = { 0x83, 0xEC, 0x08, 0x0F, 0x57, 0xC0 };
    if (BytesEqual(target, uprisingExpected, sizeof(uprisingExpected))) {
        hookLen = sizeof(uprisingExpected);
    } else if (BytesEqual(target, baseExpected, sizeof(baseExpected))) {
        hookLen = sizeof(baseExpected);
    } else {
        uint8_t got[6]{};
        ReadBytesSafe(target, got, sizeof(got));
        Log("state parser hook expected mismatch got=%02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5]);
        return false;
    }

    void* tramp = nullptr;
    if (!CreateTrampoline(
        target,
        reinterpret_cast<void*>(&Hook_ModelConditionStateParser),
        hookLen,
        "ModelConditionState parser hook",
        &tramp
    )) {
        return false;
    }

    g_originalStateParser = reinterpret_cast<ModelConditionStateParserFn>(tramp);
    return true;
}

static void Load60ModelConditionAnimationScaleConfig() {
    g_patch60ModelConditionAnimationScale = IniInt("patch_60_model_condition_animation_scale", 0);
    if (IniInt("beam_safe_mode", 1)) {
        g_patch60ModelConditionAnimationScale = 0;
    }
    g_modelConditionAnimationScalePerMille = IniInt("model_condition_animation_scale_per_mille", 500);
    g_logModelConditionAnimationScale = IniInt("log_model_condition_animation_scale", 0);
    g_maxModelConditionAnimationLogs = IniInt("max_model_condition_animation_logs", 120);
}

static void ApplyEarlyModelConditionAnimationScaleHook() {
    if (!g_gameBase || g_addr.engineFamily != ENGINE_RA3 || g_selectedFpsPreset != 60) {
        return;
    }

    Load60ModelConditionAnimationScaleConfig();
    if (!g_patch60ModelConditionAnimationScale) {
        return;
    }

    g_hookStateParser = 1;
    Log(
        "Early ModelConditionState parser hook: preset=%d perMille=%d profile=%s",
        g_selectedFpsPreset,
        g_modelConditionAnimationScalePerMille,
        g_gameProfileName
    );
    HookModelConditionStateParser();
}

static bool HookLiveConditionSetOne() {
    if (g_originalLiveConditionSetOne) {
        return true;
    }

    if (!g_addr.liveConditionSetOne) {
        return false;
    }

    uint8_t* target = VA(g_addr.liveConditionSetOne);
    uint8_t expected[] = { 0x8B, 0x44, 0x24, 0x08, 0x83, 0xEC, 0x3C };
    if (!BytesEqual(target, expected, sizeof(expected))) {
        uint8_t got[7]{};
        ReadBytesSafe(target, got, sizeof(got));
        Log("live condition set-one hook expected mismatch got=%02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6]);
        return false;
    }

    void* tramp = nullptr;
    if (!CreateTrampoline(
        target,
        reinterpret_cast<void*>(&Hook_LiveConditionSetOne),
        7,
        "LiveCondition set-one hook",
        &tramp
    )) {
        return false;
    }

    g_originalLiveConditionSetOne = reinterpret_cast<LiveConditionSetOneFn>(tramp);
    return true;
}

static bool HookLiveConditionSetMask() {
    if (g_originalLiveConditionSetMask) {
        return true;
    }

    if (!g_addr.liveConditionSetMask) {
        return false;
    }

    uint8_t* target = VA(g_addr.liveConditionSetMask);
    uint8_t expected[] = { 0x83, 0xEC, 0x3C, 0x53, 0x55, 0x56, 0x8B, 0xD9 };
    if (!BytesEqual(target, expected, sizeof(expected))) {
        uint8_t got[8]{};
        ReadBytesSafe(target, got, sizeof(got));
        Log("live condition set-mask hook expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5], got[6], got[7]);
        return false;
    }

    void* tramp = nullptr;
    if (!CreateTrampoline(
        target,
        reinterpret_cast<void*>(&Hook_LiveConditionSetMask),
        8,
        "LiveCondition set-mask hook",
        &tramp
    )) {
        return false;
    }

    g_originalLiveConditionSetMask = reinterpret_cast<LiveConditionSetMaskFn>(tramp);
    return true;
}

static bool HookRuntimeDrawableFlagSet() {
    if (g_originalRuntimeFlagSet) {
        return true;
    }

    if (!g_addr.runtimeDrawableFlagSet) {
        return false;
    }

    uint8_t* target = VA(g_addr.runtimeDrawableFlagSet);
    uint8_t expected[] = {
        0x53,
        0x56,
        0x8B, 0xF1,
        0x8B, 0x06,
        0x8B, 0x90, 0xD4, 0x00, 0x00, 0x00
    };
    if (!BytesEqual(target, expected, sizeof(expected))) {
        uint8_t got[12]{};
        ReadBytesSafe(target, got, sizeof(got));
        Log("runtime flag set hook expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5],
            got[6], got[7], got[8], got[9], got[10], got[11]);
        return false;
    }

    void* tramp = nullptr;
    if (!CreateTrampoline(
        target,
        reinterpret_cast<void*>(&Hook_RuntimeDrawableFlagSet),
        sizeof(expected),
        "Runtime drawable flag set hook",
        &tramp
    )) {
        return false;
    }

    g_originalRuntimeFlagSet = reinterpret_cast<RuntimeDrawableFlagSetFn>(tramp);
    return true;
}

static bool HookRuntimeDrawableFlagClear() {
    if (g_originalRuntimeFlagClear) {
        return true;
    }

    if (!g_addr.runtimeDrawableFlagClear) {
        return false;
    }

    uint8_t* target = VA(g_addr.runtimeDrawableFlagClear);
    uint8_t expected[] = {
        0x56,
        0x8B, 0x71, 0xE4,
        0x8B, 0x86,
        static_cast<uint8_t>(g_addr.runtimeFlagsOffset & 0xFF),
        static_cast<uint8_t>((g_addr.runtimeFlagsOffset >> 8) & 0xFF),
        static_cast<uint8_t>((g_addr.runtimeFlagsOffset >> 16) & 0xFF),
        static_cast<uint8_t>((g_addr.runtimeFlagsOffset >> 24) & 0xFF)
    };
    if (!BytesEqual(target, expected, sizeof(expected))) {
        uint8_t got[10]{};
        ReadBytesSafe(target, got, sizeof(got));
        Log("runtime flag clear hook expected mismatch got=%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4],
            got[5], got[6], got[7], got[8], got[9]);
        return false;
    }

    void* tramp = nullptr;
    if (!CreateTrampoline(
        target,
        reinterpret_cast<void*>(&Hook_RuntimeDrawableFlagClear),
        sizeof(expected),
        "Runtime drawable flag clear hook",
        &tramp
    )) {
        return false;
    }

    g_originalRuntimeFlagClear = reinterpret_cast<VoidThiscallFn>(tramp);
    return true;
}

static bool HookScriptedModelDrawModuleDataParser() {
    if (g_originalModuleParser) {
        return true;
    }

    if (!g_addr.scriptedModelDrawModuleDataParser) {
        return false;
    }

    uint8_t* target = VA(g_addr.scriptedModelDrawModuleDataParser);

    uint8_t expected[] = { 0x83, 0xEC, 0x08, 0x0F, 0x57, 0xC0 };
    if (!BytesEqual(target, expected, sizeof(expected))) {
        uint8_t got[6]{};
        ReadBytesSafe(target, got, sizeof(got));
        Log("module parser hook expected mismatch got=%02X %02X %02X %02X %02X %02X",
            got[0], got[1], got[2], got[3], got[4], got[5]);
        return false;
    }

    void* tramp = nullptr;
    if (!CreateTrampoline(
        target,
        reinterpret_cast<void*>(&Hook_ScriptedModelDrawModuleDataParser),
        6,
        "ScriptedModelDrawModuleData parser hook",
        &tramp
    )) {
        return false;
    }

    g_originalModuleParser = reinterpret_cast<ScriptedModelDrawModuleDataParserFn>(tramp);
    return true;
}

static uint32_t ReadU32(uintptr_t ghidraVA) {
    __try {
        return *reinterpret_cast<uint32_t*>(VA(ghidraVA));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static uint32_t ReadU32Ptr(uintptr_t address) {
    __try {
        return *reinterpret_cast<uint32_t*>(address);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void LogValues() {
    uint8_t limiter[6]{};
    uint8_t ratio[13]{};
    uint8_t factory[5]{};
    uint8_t moduleParser[6]{};
    uint8_t liveSetOne[7]{};
    uint8_t liveSetMask[8]{};
    uint8_t runtimeFlagSet[12]{};
    uint8_t runtimeFlagClear[10]{};

    ReadBytesSafe(VA(g_addr.localFrameLimiterCap), limiter, sizeof(limiter));
    ReadBytesSafe(VA(g_addr.localSchedulerRatio), ratio, sizeof(ratio));
    if (g_addr.modelConditionStateFactory) {
        ReadBytesSafe(VA(g_addr.modelConditionStateFactory), factory, sizeof(factory));
    }
    if (g_addr.scriptedModelDrawModuleDataParser) {
        ReadBytesSafe(VA(g_addr.scriptedModelDrawModuleDataParser), moduleParser, sizeof(moduleParser));
    }
    if (g_addr.liveConditionSetOne) {
        ReadBytesSafe(VA(g_addr.liveConditionSetOne), liveSetOne, sizeof(liveSetOne));
    }
    if (g_addr.liveConditionSetMask) {
        ReadBytesSafe(VA(g_addr.liveConditionSetMask), liveSetMask, sizeof(liveSetMask));
    }
    if (g_addr.runtimeDrawableFlagSet) {
        ReadBytesSafe(VA(g_addr.runtimeDrawableFlagSet), runtimeFlagSet, sizeof(runtimeFlagSet));
    }
    if (g_addr.runtimeDrawableFlagClear) {
        ReadBytesSafe(VA(g_addr.runtimeDrawableFlagClear), runtimeFlagClear, sizeof(runtimeFlagClear));
    }

    uint32_t schedulerObj = 0;
    __try {
        schedulerObj = *reinterpret_cast<uint32_t*>(VA(g_addr.schedulerObjectGlobal));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        schedulerObj = 0;
    }

    uint32_t schedulerVtable = schedulerObj ? ReadU32Ptr(schedulerObj) : 0;
    uint32_t schedulerUpdate = schedulerVtable ? ReadU32Ptr(schedulerVtable + 0x34) : 0;
    uint32_t schedulerState15c = schedulerObj ? ReadU32Ptr(schedulerObj + 0x15C) : 0;

    uint32_t d00a08Obj = 0;
    __try {
        d00a08Obj = *reinterpret_cast<uint32_t*>(VA(g_addr.renderObjectGlobal));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        d00a08Obj = 0;
    }
    uint32_t d00a08Vtable = d00a08Obj ? ReadU32Ptr(d00a08Obj) : 0;

    Log(
        "Values: profile=%s cap=%u min=%u lastAccept=%u lastFrameMs=%u lastExtraWait=%u totalExtraWait=%u limiter=%02X %02X %02X %02X %02X %02X ratio=%02X %02X %02X %02X %02X factory=%02X %02X %02X %02X %02X moduleParser=%02X %02X %02X %02X %02X %02X liveSetOne=%02X %02X %02X %02X %02X %02X %02X liveSetMask=%02X %02X %02X %02X %02X %02X %02X %02X runtimeSet=%02X %02X %02X %02X %02X runtimeClear=%02X %02X %02X %02X %02X schedulerObj=%08X schedulerVtable=%08X schedulerUpdate34=%08X schedulerState15c=%08X d00a08Obj=%08X d00a08Vtable=%08X states=%ld defaults=%ld patched=%ld ucExcluded=%ld modelAnimScaled=%ld renderElapsedHits=%ld modules=%ld modulePatched=%ld liveConditions=%ld runtimeFlagSet=%ld runtimeFlagClear=%ld runtimeFlagLogs=%ld runtimeConstructionPatch=%ld runtimeConstructionDirty=%ld runtimeConstructionRefresh=%ld runtimeConstructionLogs=%ld ratioCounter=%ld cnc3SimCalls=%ld cnc3SimRuns=%ld cnc3SimSkips=%ld cnc3SimCadence=%d/%d",
        g_gameProfileName,
        ReadU32(g_addr.frameCapGlobal),
        ReadU32(g_addr.frameMinGlobal),
        ReadU32(g_addr.lastAcceptTime),
        ReadU32(g_addr.lastFrameTime),
        ReadU32(g_addr.extraWaitLast),
        ReadU32(g_addr.extraWaitTotal),
        limiter[0], limiter[1], limiter[2], limiter[3], limiter[4], limiter[5],
        ratio[0], ratio[1], ratio[2], ratio[3], ratio[4],
        factory[0], factory[1], factory[2], factory[3], factory[4],
        moduleParser[0], moduleParser[1], moduleParser[2], moduleParser[3], moduleParser[4], moduleParser[5],
        liveSetOne[0], liveSetOne[1], liveSetOne[2], liveSetOne[3], liveSetOne[4], liveSetOne[5], liveSetOne[6],
        liveSetMask[0], liveSetMask[1], liveSetMask[2], liveSetMask[3], liveSetMask[4], liveSetMask[5], liveSetMask[6], liveSetMask[7],
        runtimeFlagSet[0], runtimeFlagSet[1], runtimeFlagSet[2], runtimeFlagSet[3], runtimeFlagSet[4],
        runtimeFlagClear[0], runtimeFlagClear[1], runtimeFlagClear[2], runtimeFlagClear[3], runtimeFlagClear[4],
        schedulerObj,
        schedulerVtable,
        schedulerUpdate,
        schedulerState15c,
        d00a08Obj,
        d00a08Vtable,
        g_stateLogCount,
        g_defaultStateCount,
        g_statePatchCount,
        g_underConstructionStatePatchCount,
        InterlockedCompareExchange(&g_modelConditionAnimationScalePatchCount, 0, 0),
        InterlockedCompareExchange(&g_runtimeRenderElapsedScaleHitCount, 0, 0),
        g_moduleLogCount,
        g_modulePatchCount,
        g_liveConditionLogCount,
        InterlockedCompareExchange(&g_runtimeFlagSetCount, 0, 0),
        InterlockedCompareExchange(&g_runtimeFlagClearCount, 0, 0),
        InterlockedCompareExchange(&g_runtimeFlagLogCount, 0, 0),
        InterlockedCompareExchange(&g_runtimeConstructionPatchCount, 0, 0),
        InterlockedCompareExchange(&g_runtimeConstructionDirtyCount, 0, 0),
        InterlockedCompareExchange(&g_runtimeConstructionRefreshCount, 0, 0),
        InterlockedCompareExchange(&g_runtimeConstructionLogCount, 0, 0),
        g_ratioCounter,
        InterlockedCompareExchange(&g_cnc3SimCallCount, 0, 0),
        InterlockedCompareExchange(&g_cnc3SimRunCount, 0, 0),
        InterlockedCompareExchange(&g_cnc3SimSkipCount, 0, 0),
        g_cnc3SimUpdateNumerator,
        g_cnc3SimUpdateDenominator
    );
}

#include "uprising_experimental_client_clock.inl"
#include "uprising_unpack_presentation_math.h"
#include "uprising_unpack_presentation.inl"
// Overlay input polling shares state with the proxy's engine-specific Present routes.
#include "sage_control_overlay.inl"

struct TimingPreset {
    int patchLimiter;
    int frameLimiterCap;
    int patchLimiterMin;
    int frameLimiterMin;
    int patchWaitScale;
    int waitScalePerMille;
    int patchSchedulerFrameArgScale;
    int schedulerFrameArgScalePerMille;
    int patchTimestepScale;
    int timestepScalePerMille;
    int patchSchedulerRatio;
    int schedulerRatioDither;
    int schedulerRatioValue;
    int schedulerRatioBase;
    int schedulerRatioExtraEvery;
};

static TimingPreset LoadTimingPreset() {
    TimingPreset p{};

    p.patchLimiter = IniInt("patch_local_frame_limiter_cap", 1);
    p.frameLimiterCap = IniInt("frame_limiter_cap_value", 58);
    p.patchLimiterMin = IniInt("patch_local_frame_limiter_min", 0);
    p.frameLimiterMin = IniInt("frame_limiter_min_value", 30);
    p.patchWaitScale = IniInt("patch_local_wait_scale", 1);
    p.waitScalePerMille = IniInt("wait_scale_per_mille", 1333);
    p.patchSchedulerFrameArgScale = IniInt("patch_scheduler_frame_arg_scale", 1);
    p.schedulerFrameArgScalePerMille = IniInt("scheduler_frame_arg_scale_per_mille", 600);
    p.patchTimestepScale = IniInt("patch_local_timestep_scale", 0);
    p.timestepScalePerMille = IniInt("timestep_scale_per_mille", 500);
    p.patchSchedulerRatio = IniInt("patch_local_scheduler_ratio", 0);
    p.schedulerRatioDither = IniInt("scheduler_ratio_dither", 0);
    p.schedulerRatioValue = IniInt("scheduler_ratio_value", 3);
    p.schedulerRatioBase = IniInt("scheduler_ratio_base", 3);
    p.schedulerRatioExtraEvery = IniInt("scheduler_ratio_extra_every", 4);

    switch (g_selectedFpsPreset) {
    case 30:
        p.patchLimiter = 0;
        p.patchLimiterMin = 0;
        p.patchWaitScale = 0;
        p.patchSchedulerFrameArgScale = 0;
        p.patchTimestepScale = 0;
        p.patchSchedulerRatio = 0;
        break;

    case 60:
        p.patchLimiter = 1;
        p.frameLimiterCap = IniInt("frame_limiter_cap_value", 58);
        p.patchLimiterMin = 0;
        p.frameLimiterMin = 30;
        p.patchWaitScale = 1;
        p.waitScalePerMille = IniInt("wait_scale_per_mille", 1333);
        p.patchSchedulerFrameArgScale = 1;
        p.schedulerFrameArgScalePerMille = IniInt("scheduler_frame_arg_scale_per_mille", 600);
        p.patchTimestepScale = 0;
        p.patchSchedulerRatio = IniInt("patch_local_scheduler_ratio", 0);
        p.schedulerRatioDither = IniInt("scheduler_ratio_dither", 0);
        p.schedulerRatioValue = IniInt("scheduler_ratio_value", 3);
        p.schedulerRatioBase = IniInt("scheduler_ratio_base", 3);
        p.schedulerRatioExtraEvery = IniInt("scheduler_ratio_extra_every", 4);
        break;

    case 120:
    case 144:
        // Keep the engine's internal limiter above its stock 30-FPS default.
        // VSync still owns actual presentation cadence; the software cap is a
        // ceiling/fallback near the selected refresh, not a simulation clock.
        p.patchLimiter = 1;
        p.frameLimiterCap = g_selectedFpsPreset - 2;
        p.patchLimiterMin = 0;
        p.frameLimiterMin = g_selectedFpsPreset / 2;
        p.patchWaitScale = 0;
        p.waitScalePerMille = 9000;
        p.patchSchedulerFrameArgScale = 0;
        p.schedulerFrameArgScalePerMille = 300;
        p.patchTimestepScale = 0;
        p.patchSchedulerRatio = 0;
        break;

    default:
        break;
    }

    // Uprising fast mode needs its own installed phase-state clock. RA3 clock
    // flags cannot satisfy this dependency; mismatches retain native timing.
    if (!uprising_timing::FastModeAllowed(IsUprisingProfile(), g_selectedFpsPreset,
            InterlockedCompareExchange(&g_uprisingCoreReady,0,0)==1)) {
        p.patchLimiter = 0;
        p.patchLimiterMin = 0;
        p.patchWaitScale = 0;
        p.patchSchedulerFrameArgScale = 0;
        p.schedulerFrameArgScalePerMille = 1000;
        p.patchTimestepScale = 0;
        p.patchSchedulerRatio = 0;
        p.schedulerRatioDither = 0;
        p.schedulerRatioValue = 2;
        p.schedulerRatioBase = 2;
        p.schedulerRatioExtraEvery = 0;
        if (InterlockedCompareExchange(&g_uprisingFastPresetRefusalLogged, 1, 0) == 0) {
            Log("UPRISING FAIL-CLOSED: fps_preset=%d requested, but no validated Uprising logical-clock capability is installed; native limiter/timing retained",
                g_selectedFpsPreset);
        }
    }

    if (IsUprisingProfile() && InterlockedCompareExchange(&g_uprisingCoreReady,0,0)==1) {
        // The opt-in controller clock owns native phase cadence. Raise only
        // the local wait ceiling; keep global cap/min ratio and every old
        // timestep/frame-argument experiment untouched.
        p.patchLimiter=1; p.frameLimiterCap=60; p.patchLimiterMin=0;
        p.patchWaitScale=0; p.patchSchedulerFrameArgScale=0;
        p.schedulerFrameArgScalePerMille=1000; p.patchTimestepScale=0;
        p.patchSchedulerRatio=0; p.schedulerRatioDither=0;
    }

    if (g_addr.engineFamily == ENGINE_CNC3) {
        if (g_selectedFpsPreset == 120) {
            Log("C&C3/KW 120 FPS is disabled after device-reset failure; using 60 FPS wait scale for this launch.");
        }
        p.patchLimiter = 0;
        p.patchLimiterMin = 0;
        p.patchWaitScale = 0;
        p.patchSchedulerFrameArgScale = 0;
        p.patchTimestepScale = 0;
        p.patchSchedulerRatio = 0;
    }

    if (g_addr.engineFamily == ENGINE_RA3 && IniInt("beam_safe_disable_scheduler_frame_arg_scale", 0)) {
        p.patchSchedulerFrameArgScale = 0;
        p.schedulerFrameArgScalePerMille = 1000;
        Log("beam_safe_disable_scheduler_frame_arg_scale=1: scheduler frame-arg scaler disabled for beam diagnostics");
    }

    if (g_addr.engineFamily == ENGINE_RA3 &&
        IniInt("beam_safe_mode", 1) &&
        p.patchSchedulerRatio &&
        !IniInt("allow_visual_unsafe_speed_experiments", 0)) {
        p.patchSchedulerRatio = 0;
        p.schedulerRatioDither = 0;
        Log("RA3 scheduler ratio disabled: visual-unsafe with beam_safe_mode=1; set allow_visual_unsafe_speed_experiments=1 only for diagnostics");
    }

    return p;
}

static void ApplySpeedFixExperimentPreset(TimingPreset* timing) {
    if (!timing || g_addr.engineFamily != ENGINE_RA3 ||
        g_addr.gameLogicUpdateFunc != 0x00521E90 || g_selectedFpsPreset != 60) {
        return;
    }

    char mode[64]{};
    IniString("speed_fix_experiment", "none", mode, sizeof(mode));
    if (_stricmp(mode, "none") == 0 || mode[0] == '\0') {
        return;
    }

    g_allowVisualUnsafeSpeedExperiments = IniInt("allow_visual_unsafe_speed_experiments", 0);
    Log("60 speed fix experiment selected: %s allow_visual_unsafe=%d", mode, g_allowVisualUnsafeSpeedExperiments);

    if (_stricmp(mode, "safe_duplicate_present_60") == 0) {
        timing->patchLimiter = 0;
        timing->patchLimiterMin = 0;
        timing->patchWaitScale = 0;
        timing->patchSchedulerFrameArgScale = 0;
        timing->patchTimestepScale = 0;
        timing->patchSchedulerRatio = 0;
        g_patch60GameLogicCadence = 0;
        g_patch60Phase1ClockGate = 0;
        g_patch60Phase1TimestepScale = 0;
        g_patch60VirtualTaskFrame = 0;
        InterlockedExchange(&g_duplicatePresent60, 1);
        g_presentFrameGateFps = 60;
        return;
    }

    if (_stricmp(mode, "virtual_task_frame_500") == 0) {
        g_patch60VirtualTaskFrame = 1;
        g_patch60Phase1ClockGate = 0;
        g_patch60Phase1TimestepScale = 0;
        g_virtualTaskFrameScalePerMille = IniInt("virtual_task_frame_scale_per_mille", 500);
        return;
    }

    if (_stricmp(mode, "phase1_late_tick_gate_50") == 0) {
        if (!g_allowVisualUnsafeSpeedExperiments) {
            Log("60 speed fix experiment phase1_late_tick_gate_50 refused: set allow_visual_unsafe_speed_experiments=1 to test known visual-unsafe path");
            return;
        }
        g_patch60Phase1LateTickGate = 1;
        g_patch60Phase1ClockGate = 0;
        g_patch60Phase1TimestepScale = 0;
        g_patch60VirtualTaskFrame = 0;
        g_phase1IndexedCallGateIndex = 20;
        g_phase1LateTickGateNumerator = IniInt("phase1_late_tick_gate_numerator", 1);
        g_phase1LateTickGateDenominator = IniInt("phase1_late_tick_gate_denominator", 2);
        return;
    }

    if (_stricmp(mode, "phase1_indexed_call_gate") == 0) {
        if (!g_allowVisualUnsafeSpeedExperiments) {
            Log("60 speed fix experiment phase1_indexed_call_gate refused: set allow_visual_unsafe_speed_experiments=1 to test known visual-unsafe path");
            return;
        }
        g_patch60Phase1LateTickGate = 1;
        g_patch60Phase1ClockGate = 0;
        g_patch60Phase1TimestepScale = 0;
        g_patch60VirtualTaskFrame = 0;
        g_phase1IndexedCallGateIndex = IniInt("phase1_call_gate_index", 34);
        g_phase1LateTickGateNumerator = IniInt("phase1_late_tick_gate_numerator", 1);
        g_phase1LateTickGateDenominator = IniInt("phase1_late_tick_gate_denominator", 2);
        return;
    }

    if (_stricmp(mode, "phase1_timestep_500") == 0) {
        g_patch60Phase1TimestepScale = 1;
        g_phase1TimestepScalePerMille = IniInt("phase1_timestep_scale_per_mille", 500);
        return;
    }

    if (_stricmp(mode, "scheduler_ratio_4") == 0) {
        timing->patchSchedulerRatio = 1;
        timing->schedulerRatioDither = 0;
        timing->schedulerRatioValue = 4;
        return;
    }

    if (_stricmp(mode, "scheduler_ratio_3") == 0) {
        timing->patchSchedulerRatio = 1;
        timing->schedulerRatioDither = 0;
        timing->schedulerRatioValue = 3;
        return;
    }

    if (_stricmp(mode, "scheduler_ratio_3_timestep_2000") == 0) {
        timing->patchSchedulerRatio = 1;
        timing->schedulerRatioDither = 0;
        timing->schedulerRatioValue = 3;
        timing->patchTimestepScale = 1;
        timing->timestepScalePerMille = 2000;
        return;
    }

    if (_stricmp(mode, "wait_1500") == 0) {
        timing->patchWaitScale = 1;
        timing->waitScalePerMille = 1500;
        return;
    }

    if (_stricmp(mode, "wait_2000") == 0) {
        timing->patchWaitScale = 1;
        timing->waitScalePerMille = 2000;
        return;
    }

    if (_stricmp(mode, "conversion_60") == 0) {
        g_patch60GameplayConversionConstants = 1;
        g_gameplayConversionTargetFps = 60;
        g_patchGameplayDurationConversion = 1;
        g_patchGameplayVelocityConversion = 1;
        g_patchGameplayLogicFpsConstant = 1;
        return;
    }

    if (_stricmp(mode, "visual_timestep_500") == 0) {
        g_patch60VisualAnimationTimestep = 1;
        g_visualAnimationTimestepPerMille = 500;
        return;
    }

    if (_stricmp(mode, "render_elapsed_500") == 0) {
        g_patch60RuntimeRenderElapsedScale = 1;
        g_runtimeRenderElapsedScalePerMille = 500;
        return;
    }

    if (_stricmp(mode, "scheduler_arg_600") == 0) {
        if (!g_allowVisualUnsafeSpeedExperiments) {
            Log("60 speed fix experiment scheduler_arg_600 refused: set allow_visual_unsafe_speed_experiments=1 to test known visual-unsafe path");
            return;
        }
        timing->patchSchedulerFrameArgScale = 1;
        timing->schedulerFrameArgScalePerMille = 600;
        return;
    }

    if (_stricmp(mode, "phase1_gate_keep_visual") == 0) {
        if (!g_allowVisualUnsafeSpeedExperiments) {
            Log("60 speed fix experiment phase1_gate_keep_visual refused: set allow_visual_unsafe_speed_experiments=1 to test known visual-unsafe path");
            return;
        }
        g_patch60Phase1ClockGate = 1;
        g_phase1ClockGateZeroTimestep = 0;
        g_phase1UpdateNumerator = 50;
        g_phase1UpdateDenominator = 100;
        return;
    }

    if (_stricmp(mode, "phase1_gate_zero_visual") == 0) {
        if (!g_allowVisualUnsafeSpeedExperiments) {
            Log("60 speed fix experiment phase1_gate_zero_visual refused: set allow_visual_unsafe_speed_experiments=1 to test known visual-unsafe path");
            return;
        }
        g_patch60Phase1ClockGate = 1;
        g_phase1ClockGateZeroTimestep = 1;
        g_phase1UpdateNumerator = 50;
        g_phase1UpdateDenominator = 100;
        return;
    }

    Log("60 speed fix experiment ignored: unknown mode '%s'", mode);
}

static void PresentationClockOnLogicalSample(uint32_t owner, uint32_t frame, bool reset, bool gap);
static void PresentationClockRateSample(bool stable, double hz);
#include "ra3_experimental_dual_clock.inl"
#include "ra3_experimental_presentation_clock.inl"
#include "ra3_extended_zoom.inl"
#include "ra3_unit_type_icon_scale.inl"
#include "ra3_experimental_cleanup.inl"

static void ApplyPatches(bool firstTime) {
    if (!g_gameBase) {
        return;
    }

    ConfigureUprisingClientClock();
    ConfigureUprisingUnpackPresentation();
    TimingPreset timing = LoadTimingPreset();
    g_patch120EngineUpgrade = IsUprisingProfile() ? 0 : IniInt("patch_120_engine_upgrade", 1);
    g_log120Diagnostics = IniInt("log_120_diagnostics", 0);
    g_diag120Mode = ParseDiagnostic120Mode();
    LoadRa3UpdateFrequencyConfig();
    ConfigureUprisingTimingObserver();
    g_presentFrameGateFps = IniInt("present_frame_gate_fps", 120);
    InterlockedExchange(&g_duplicatePresent60, IniInt("duplicate_present_60", 0) ? 1 : 0);
    g_schedulerUpdateNumerator = IniInt("scheduler_update_numerator", 2);
    g_schedulerUpdateDenominator = IniInt("scheduler_update_denominator", 5);
    g_phase1UpdateNumerator = IniInt("phase1_update_numerator", 32);
    g_phase1UpdateDenominator = IniInt("phase1_update_denominator", 100);
    g_phase1SkipInsteadOfDowngrade = IniInt("phase1_skip_instead_of_downgrade", 1);
    g_phase1ClockGateZeroTimestep = IniInt("phase1_clock_gate_zero_timestep", 1);
    g_patch60GameLogicCadence = IniInt("patch_60_game_logic_cadence", 0);
    g_patch60Phase1ClockGate = IniInt("patch_60_phase1_clock_gate", 0);
    g_patch60Phase1TimestepScale = IniInt("patch_60_phase1_timestep_scale", 0);
    g_phase1TimestepScalePerMille = IniInt("phase1_timestep_scale_per_mille", 500);
    g_patch60VirtualTaskFrame = 0;
    g_virtualTaskFrameScalePerMille = IniInt("virtual_task_frame_scale_per_mille", 500);
    g_patch60Phase1LateTickGate = 0;
    g_phase1IndexedCallGateIndex = -1;
    g_phase1LateTickGateNumerator = IniInt("phase1_late_tick_gate_numerator", 1);
    g_phase1LateTickGateDenominator = IniInt("phase1_late_tick_gate_denominator", 2);
    if (g_selectedFpsPreset == 60 &&
        g_patch60GameLogicCadence &&
        IniInt("beam_safe_disable_scheduler_frame_arg_scale", 0) &&
        !IniInt("allow_visual_unsafe_60_cadence", 0)) {
        g_patch60GameLogicCadence = 0;
        Log("60 game-logic cadence disabled: rejected visual-unsafe path while beam-safe scheduler frame identity is active");
    }
    g_cnc3WaitNumeratorPerMille = IniInt("cnc3_wait_numerator_per_mille", 500);
    g_cnc3SimCadenceEnabled = IniInt("patch_cnc3_sim_cadence", 1);
    g_cnc3SimUpdateNumerator = IniInt("cnc3_sim_update_numerator", 3);
    g_cnc3SimUpdateDenominator = IniInt("cnc3_sim_update_denominator", 8);
    g_patch60VisualAnimationTimestep = IniInt("patch_60_visual_animation_timestep", 0);
    g_visualAnimationTimestepPerMille = IniInt("visual_animation_timestep_per_mille", 500);
    g_patch60RuntimeRenderElapsedScale = IniInt("patch_60_runtime_render_elapsed_scale", 0);
    g_runtimeRenderElapsedScalePerMille = IniInt("runtime_render_elapsed_scale_per_mille", 500);
    g_patch60GameplayConversionConstants = IniInt("patch_60_gameplay_conversion_constants", 0);
    g_gameplayConversionTargetFps = IniInt("gameplay_conversion_target_fps", 60);
    g_patchGameplayDurationConversion = IniInt("patch_gameplay_duration_conversion", 1);
    g_patchGameplayVelocityConversion = IniInt("patch_gameplay_velocity_conversion", 1);
    g_patchGameplayLogicFpsConstant = IniInt("patch_gameplay_logic_fps_constant", 1);
    g_patchManualFloatSpeedFix = IniInt("patch_manual_float_speed_fix", 0);
    g_manualFloatSpeedPatchCount = IniInt("manual_float_speed_patch_count", 8);
    g_allowVisualUnsafeSpeedExperiments = IniInt("allow_visual_unsafe_speed_experiments", 0);
    g_patchInfiniteZoom = IniInt("patch_infinite_zoom", 0);
    g_infiniteZoomMaxHeight = IniInt("infinite_zoom_max_height", 8000);
    g_infiniteZoomCandidateMin = IniInt("infinite_zoom_candidate_min", 200);
    g_infiniteZoomCandidateMax = IniInt("infinite_zoom_candidate_max", 3000);
    g_infiniteZoomScanRadius = IniInt("infinite_zoom_scan_radius", 768);
    g_infiniteZoomMaxWritesPerScan = IniInt("infinite_zoom_max_writes_per_scan", 32);
    g_infiniteZoomRescanMs = IniInt("infinite_zoom_rescan_ms", 5000);
    g_infiniteZoomPatchManagerFields = IniInt("infinite_zoom_patch_manager_fields", 1);
    g_infiniteZoomManagerScanBytes = IniInt("infinite_zoom_manager_scan_bytes", 8192);
    g_infiniteZoomPointerScanBytes = IniInt("infinite_zoom_pointer_scan_bytes", 16384);
    g_infiniteZoomMaxPointerRegions = IniInt("infinite_zoom_max_pointer_regions", 16);
    g_infiniteZoomPointerFieldStart = IniInt("infinite_zoom_pointer_field_start", 128);
    g_infiniteZoomPointerFieldEnd = IniInt("infinite_zoom_pointer_field_end", 1024);
    g_infiniteZoomPatchAllManagerFloats = IniInt("infinite_zoom_patch_all_manager_floats", 0);
    g_infiniteZoomAllFloatMin = IniInt("infinite_zoom_all_float_min", 120);
    g_infiniteZoomAllFloatMax = IniInt("infinite_zoom_all_float_max", 1200);
    g_logInfiniteZoomCameraState = IniInt("log_infinite_zoom_camera_state", 1);
    g_maxInfiniteZoomFloatLogs = IniInt("max_infinite_zoom_float_logs", 80);
    Load60ModelConditionAnimationScaleConfig();
    g_cadenceGameplayOnly = IniInt("cadence_gameplay_only", 1);
    g_cadenceGameplaySignalThreshold = IniInt("cadence_gameplay_signal_threshold", 300);
    g_cadenceGameplaySignalTimeoutMs = IniInt("cadence_gameplay_signal_timeout_ms", 1500);

    // Until Uprising's frame/timestep relationship is validated, reject every
    // experimental speed path that could make its 30-Hz logical side diverge.
    if (IsUprisingProfile() && g_selectedFpsPreset > 30) {
        g_patch60GameLogicCadence = 0;
        g_patch60Phase1ClockGate = 0;
        g_patch60Phase1TimestepScale = 0;
        g_patch60GameplayConversionConstants = 0;
        g_patch60VisualAnimationTimestep = 0;
        g_patch60RuntimeRenderElapsedScale = 0;
        g_allowVisualUnsafeSpeedExperiments = 0;
        g_patchManualFloatSpeedFix = 0;
        g_patchGameplayDurationConversion = 0;
        g_patchGameplayVelocityConversion = 0;
        g_patchGameplayLogicFpsConstant = 0;
        g_patch120EngineUpgrade = 0;
    }
    ApplySpeedFixExperimentPreset(&timing);
    if (g_selectedFpsPreset == 60 && InterlockedCompareExchange(&g_duplicatePresent60, 0, 0)) {
        g_presentFrameGateFps = 60;
    }
    InterlockedExchange(
        &g_presentFrameGate,
        ((g_selectedFpsPreset == 120 && IniInt("use_present_frame_gate", 1)) ||
         (g_selectedFpsPreset == 60 && InterlockedCompareExchange(&g_duplicatePresent60, 0, 0)) ||
         (IsUprisingProfile() && InterlockedCompareExchange(&g_uprisingCoreReady,0,0)==1)) ? 1 : 0
    );
    if (IsUprisingProfile() && InterlockedCompareExchange(&g_uprisingCoreReady,0,0)==1) {
        int overlayTarget=IniInt("present_frame_gate_fps",60);
        if(overlayTarget!=30 && overlayTarget!=60) overlayTarget=60;
        InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_presentFrameGateFps),overlayTarget);
        InterlockedExchange(&g_sageOverlayTargetFps,overlayTarget);
    }

    // The C&C3/KW local cap-load instruction also feeds the engine's legacy
    // ratio updater. Earlier tests showed that rewriting it accelerates game
    // logic. For this family, leave that instruction and its dependent state
    // vanilla; adjust only the separately recovered wait-numerator operand.
    if (timing.patchLimiter && g_addr.engineFamily != ENGINE_CNC3) {
        const bool limiterOk=PatchFrameLimiterCap(timing.frameLimiterCap);
        if (IsUprisingProfile() && InterlockedCompareExchange(&g_uprisingCoreReady,0,0)==1) {
            if (limiterOk) {
                if (!InterlockedExchange(&g_uprisingCoreActive,1)) {
                    Log("UPRISING NATIVE CORE / FAST RENDER EXPERIMENT ACTIVE build=native-core-render-2026-10-15-v1 phaseDriverTarget=30 sharedFrameTarget=15 presentTarget=60; gameplay validation pending");
                }
            } else {
                WriteBytes(VA(0x0065B4D7),kUprisingLimiterSignature,6,"Uprising limiter dependency rollback");
                InterlockedExchange(&g_uprisingCoreReady,-1);
                InterlockedExchange(&g_uprisingCoreActive,0);
                Log("UPRISING CLIENT CLOCK REFUSED: dependent limiter installation failed; native behavior retained");
            }
        }
    } else if (timing.patchLimiter && g_addr.engineFamily == ENGINE_CNC3) {
        Log("C&C3/KW: generic local cap-load patch skipped; preserving legacy timing ratio");
    }

    if (timing.patchLimiterMin && g_addr.engineFamily != ENGINE_CNC3) {
        PatchFrameLimiterMin(timing.frameLimiterMin);
    } else if (timing.patchLimiterMin && g_addr.engineFamily == ENGINE_CNC3) {
        Log("C&C3/KW: generic local minimum-load patch skipped");
    }

    if (g_addr.engineFamily == ENGINE_CNC3) {
        if (g_selectedFpsPreset != 30 && IniInt("patch_cnc3_wait_numerator_scale", 1)) {
            PatchCnc3WaitNumeratorScale(g_cnc3WaitNumeratorPerMille);
        }
        if (g_selectedFpsPreset != 30 && IniInt("patch_cnc3_sim_cadence", 1)) {
            PatchCnc3SimulationCadence();
        }
        if (firstTime || IniInt("log_values", 1)) {
            LogValues();
        }
        return;
    }

    g_beamSafeMode = IniInt("beam_safe_mode", 1);
    if (timing.patchWaitScale) {
        PatchLocalWaitScale(timing.waitScalePerMille);
    }

    if (g_patch60GameplayConversionConstants) {
        Patch60GameplayConversionConstants();
    } else {
        RestoreGameplayConversionConstantsIfDisabled();
    }
    ApplyManualFloatSpeedFixPatches();

    if (timing.patchSchedulerFrameArgScale) {
        HookSchedulerFrameArgScale(timing.schedulerFrameArgScalePerMille);
    }

    if (g_selectedFpsPreset == 120) {
        g_schedulerFrameArgScalePerMille = timing.schedulerFrameArgScalePerMille;

        if (g_patch120EngineUpgrade) {
            Install120DiagnosticsHooks();

            if (g_diag120Mode == MODE_120_SCALED_ENTRY) {
                HookSchedulerFrameArgScale(timing.schedulerFrameArgScalePerMille);
            } else if (g_diag120Mode == MODE_120_SPLIT_SCHEDULER ||
                       g_diag120Mode == MODE_120_SPLIT_PLUS_CULLING) {
                PatchSchedulerSplitFor120();
            } else if (g_diag120Mode == MODE_120_CADENCE_SCHEDULER) {
                PatchSchedulerCadenceFor120();
            } else if (g_diag120Mode == MODE_120_PHASE1_CADENCE) {
                HookGameLogicPhase1Cadence();
            } else if (g_diag120Mode == MODE_120_PHASE1_CLOCK_GATE) {
                PatchPhase1ClockGateFor120();
            } else {
                g_lastVirtualSchedulerFrame = g_lastSchedulerFrame;
            }
        }
    }

    if (g_selectedFpsPreset == 60 && g_patch60GameLogicCadence) {
        Log("60 game-logic cadence: installing phase1 cadence=%d/%d skipMode=%d",
            g_phase1UpdateNumerator,
            g_phase1UpdateDenominator,
            g_phase1SkipInsteadOfDowngrade);
        HookGameLogicPhase1Cadence();
    }

    if (g_selectedFpsPreset == 60 && g_patch60Phase1ClockGate) {
        Log("60 phase1 clock gate: installing clock cadence=%d/%d",
            g_phase1UpdateNumerator,
            g_phase1UpdateDenominator);
        PatchPhase1ClockGateFor120();
    }

    if (g_selectedFpsPreset == 60 && g_patch60Phase1TimestepScale) {
        Patch60Phase1TimestepScale(g_phase1TimestepScalePerMille);
    }

    if (g_selectedFpsPreset == 60 && g_patch60VirtualTaskFrame) {
        Patch60VirtualTaskFrame(g_virtualTaskFrameScalePerMille);
    }

    if (g_selectedFpsPreset == 60 && g_patch60Phase1LateTickGate) {
        Patch60Phase1LateTickGate();
    }

    if (g_hookRa3Phase1ChildCallProbe) {
        InstallRa3Phase1ChildCallProbe();
    }

    if (timing.patchTimestepScale) {
        PatchLocalTimestepScale(timing.timestepScalePerMille);
    }

    if (g_patch60VisualAnimationTimestep) {
        Patch60VisualAnimationTimestep(g_visualAnimationTimestepPerMille);
    }

    if (g_patch60RuntimeRenderElapsedScale) {
        Patch60RuntimeRenderElapsedScale(g_runtimeRenderElapsedScalePerMille);
    }

    ConfigureRa3ExtendedZoom();
    ConfigureRa3DrawableCulling();
    ConfigureRa3TerrainEdgeSkirt();
    ConfigureRa3ZoomBoundaryGuard();
    ConfigureRa3ExtendedMinZoom();
    ConfigureRa3UnitTypeIconScale();
    PatchInfiniteZoomMemory(firstTime);

    if (timing.patchSchedulerRatio) {
        g_ratioBase = timing.schedulerRatioBase;
        g_ratioExtraEvery = timing.schedulerRatioExtraEvery;

        if (timing.schedulerRatioDither) {
            PatchSchedulerRatioDither();
        } else {
            PatchSchedulerRatioConstant(timing.schedulerRatioValue);
        }
    }

    if (IniInt("force_frame_cap_global", 0) &&
        !(IsUprisingProfile() && g_selectedFpsPreset > 30)) {
        uint32_t value = static_cast<uint32_t>(IniInt("frame_cap_value", 60));
        WriteBytes(VA(g_addr.frameCapGlobal), &value, sizeof(value), "force global cap");
    } else if (IsUprisingProfile() && g_selectedFpsPreset > 30 && IniInt("force_frame_cap_global", 0)) {
        Log("UPRISING FAIL-CLOSED: force_frame_cap_global ignored for accelerated preset without a validated logical-clock capability");
    }

    g_hookStates = IniInt("hook_model_condition_state_factory", 0);
    g_logStates = IniInt("log_model_condition_states", 0);
    g_maxStateLogs = IniInt("max_model_condition_logs", 100);
    g_patchDefaultExcludeSeen = IniInt("patch_default_state_exclude_seen_conditions", 0);
    g_patchNonConstructionExcludeUnderConstruction =
        IniInt("patch_non_construction_states_exclude_under_construction", 0);
    g_hookStateParser = IniInt("hook_model_condition_state_parser", 0) ||
        g_patch60ModelConditionAnimationScale;
    g_hookModuleParser = IniInt("hook_scripted_model_draw_module_data_parser", 0);
    g_patchModuleStatesExcludeUnderConstruction =
        IniInt("patch_module_states_exclude_under_construction", 0);
    g_patchBaseRa3ModuleStateArrayScan =
        IniInt("patch_base_ra3_module_state_array_scan", 0);
    g_logModuleStatePatches = IniInt("log_module_state_patches", 0);
    g_maxModuleStateLogs = IniInt("max_module_state_logs", 120);
    g_hookLiveConditionLogging = IniInt("hook_live_condition_logging", 0);
    g_maxLiveConditionLogs = IniInt("max_live_condition_logs", 240);
    g_hookRuntimeDrawableFlags = IniInt("hook_runtime_drawable_flags", 0);
    g_logRuntimeDrawableFlags = IniInt("log_runtime_drawable_flags", 0);
    g_maxRuntimeDrawableFlagLogs = IniInt("max_runtime_drawable_flag_logs", 240);
    g_patchRuntimeConstructionExperiments = IniInt("patch_runtime_construction_experiments", 0);
    g_runtimeConstructionDirty = IniInt("runtime_construction_dirty", 1);
    g_runtimeConstructionFlagClearMask =
        static_cast<uint32_t>(IniInt("runtime_construction_flag_clear_mask", 114688));
    g_runtimeConstructionFlagOrMask =
        static_cast<uint32_t>(IniInt("runtime_construction_flag_or_mask", 0));
    g_patchRuntimeConstructionLiveMaskClear =
        IniInt("patch_runtime_construction_live_mask_clear", 0);
    g_runtimeConstructionAllowLiveMaskClear =
        IniInt("runtime_construction_allow_live_mask_clear", 0);
    if (g_patchRuntimeConstructionLiveMaskClear && !g_runtimeConstructionAllowLiveMaskClear) {
        Log("Runtime construction live-mask clear requested but blocked by runtime_construction_allow_live_mask_clear=0");
    }
    g_runtimeConstructionLiveClearMask[0] = IniU32("runtime_construction_live_clear_mask0", 0);
    g_runtimeConstructionLiveClearMask[1] = IniU32("runtime_construction_live_clear_mask1", 0);
    g_runtimeConstructionLiveClearMask[2] = IniU32("runtime_construction_live_clear_mask2", 0);
    g_runtimeConstructionLiveClearMask[3] = IniU32("runtime_construction_live_clear_mask3", 0);
    g_runtimeConstructionRefreshPrimaryModule =
        IniInt("runtime_construction_refresh_primary_module", 0);
    g_logRuntimeConstructionExperiments =
        IniInt("log_runtime_construction_experiments", 0);
    g_maxRuntimeConstructionLogs = IniInt("max_runtime_construction_logs", 240);

    if (g_beamSafeMode) {
        int disabledSomething =
            g_patch60ModelConditionAnimationScale ||
            g_hookStates ||
            g_hookStateParser ||
            g_patchDefaultExcludeSeen ||
            g_patchNonConstructionExcludeUnderConstruction ||
            g_hookModuleParser ||
            g_patchModuleStatesExcludeUnderConstruction ||
            g_hookLiveConditionLogging ||
            g_hookRuntimeDrawableFlags ||
            g_patchRuntimeConstructionExperiments ||
            g_patchRuntimeConstructionLiveMaskClear ||
            g_runtimeConstructionRefreshPrimaryModule ||
            g_runtimeConstructionFlagClearMask != 0 ||
            g_runtimeConstructionFlagOrMask != 0;

        g_patch60ModelConditionAnimationScale = 0;
        g_hookStates = 0;
        g_hookStateParser = 0;
        g_hookLiveConditionLogging = 0;
        g_hookRuntimeDrawableFlags = 0;
        g_logRuntimeDrawableFlags = 0;
        g_patchDefaultExcludeSeen = 0;
        g_patchNonConstructionExcludeUnderConstruction = 0;
        g_hookModuleParser = 0;
        g_patchModuleStatesExcludeUnderConstruction = 0;
        g_patchBaseRa3ModuleStateArrayScan = 0;
        g_patchRuntimeConstructionExperiments = 0;
        g_patchRuntimeConstructionLiveMaskClear = 0;
        g_runtimeConstructionAllowLiveMaskClear = 0;
        g_runtimeConstructionRefreshPrimaryModule = 0;
        g_runtimeConstructionFlagClearMask = 0;
        g_runtimeConstructionFlagOrMask = 0;

        if (disabledSomething) {
            Log("beam_safe_mode=1 disabled construction/model-condition mutation hooks for weapon beam compatibility");
        }
    }

    if (g_logRa3UpdateFrequency &&
        (g_hookRa3ObjectDirty || g_hookRa3RuntimeDrawableFlags || g_hookRa3LiveConditionSetters)) {
        ResolveUnderConstructionMask();
    }

    if (g_hookRa3SchedulerFrame || g_hookRa3PhaseUpdate || g_hookRa3DrawablePass ||
        g_hookRa3ObjectDirty || g_hookRa3RuntimeDrawableFlags || g_hookRa3LiveConditionSetters ||
        g_hookRa3PhaseScopeClockProbe || g_hookRa3Scheduler50RwProbe || g_hookRa3InnerTiming ||
        g_hookRa3B67A0Probe || g_hookRa3B67A0Subcalls || g_hookRa3PendingTimedAction ||
        g_hookRa3DurationConversionProbe || g_hookRa3VirtualTaskProbe || g_hookRa3LaserFreshnessProbe) {
        InstallRa3UpdateFrequencyHooks();
    }

    if (IsUprisingProfile() && g_uprisingTimingObserverRequested && g_uprisingEngineIdentityVerified) {
        g_uprisingObserverInstallOk =
            g_originalSchedulerFrame != nullptr &&
            g_originalGameLogicUpdate != nullptr &&
            InterlockedCompareExchange(&g_scheduler50RwHookInstalled, 0, 0) != 0;
        Log("UPRISING timing observer %s schedulerHook=%d phaseHook=%d frame/taskHooks=%ld; no timing behavior changed by observer",
            g_uprisingObserverInstallOk ? "INSTALLED" : "PARTIAL/FAILED",
            g_originalSchedulerFrame != nullptr,
            g_originalGameLogicUpdate != nullptr,
            InterlockedCompareExchange(&g_scheduler50RwHookInstalled, 0, 0));
    }

    if (g_hookStates || g_hookStateParser || g_hookModuleParser || g_hookLiveConditionLogging ||
        g_patchRuntimeConstructionExperiments) {
        ResolveUnderConstructionMask();
    }

    if (g_hookStates) {
        HookModelConditionStateFactory();
    }

    if (g_hookStateParser) {
        HookModelConditionStateParser();
    }

    if (g_hookModuleParser) {
        HookScriptedModelDrawModuleDataParser();
    }

    if (g_hookLiveConditionLogging || g_patchRuntimeConstructionExperiments) {
        HookLiveConditionSetOne();
        HookLiveConditionSetMask();
    }

    if (g_hookRuntimeDrawableFlags || g_patchRuntimeConstructionExperiments) {
        HookRuntimeDrawableFlagSet();
        HookRuntimeDrawableFlagClear();
    }

    if (firstTime || IniInt("log_values", 1)) {
        LogValues();
        if (g_selectedFpsPreset == 120 && g_log120Diagnostics) {
            Log120Diagnostics();
        }
    }

    LogRa3UpdateFrequencyIfDue(firstTime);
    if (firstTime) { ConfigureDualClockOnce(); ConfigurePresentationClockOnce(); ConfigureCleanupOnce(); }
    LogDualClockIfDue();
    LogPresentationClockIfDue();
    LogRa3UnitTypeIconScaleSummaryIfDue();
    LogCleanupIfDue();
}

static DWORD WINAPI PatchThread(LPVOID) {
    InitPaths();
    WriteDefaultIniIfMissing();

    Log("SAGE Overdrive proxy loaded.");
    Log("INI: %s", g_iniPath);
    Log("Log: %s", g_logPath);

    g_selectedFpsPreset = NormalizeFpsPreset(IniInt("fps_preset", 60));
    Log("Provisional FPS preset from INI: %d", g_selectedFpsPreset);

    for (int i = 0; i < 50; ++i) {
        if (FindGameModule()) {
            break;
        }
        Sleep(20);
    }

    LoadGameplayConversionConfig();
    const bool uprisingProfileEarly = IsUprisingProfile();
    if (g_patch60GameplayConversionConstants && !uprisingProfileEarly) {
        Patch60GameplayConversionConstants();
    } else if (g_patch60GameplayConversionConstants && uprisingProfileEarly) {
        Log("UPRISING FAIL-CLOSED: early gameplay-conversion patch refused; no validated Uprising conversion profile");
    }

    if (!uprisingProfileEarly) {
        ApplyEarlyModelConditionAnimationScaleHook();
    } else {
        Log("UPRISING: early RA3 animation-rate patch skipped; Uprising animation timing is not validated");
    }

    g_selectedFpsPreset = ChooseFpsPreset();
    Log("Selected FPS preset: %d", g_selectedFpsPreset);

    if (!g_gameBase) {
        for (int i = 0; i < 300; ++i) {
            if (FindGameModule()) {
                break;
            }
            Sleep(100);
        }
    }

    if (!g_gameBase) {
        Log("No game module found; no patches applied.");
        return 0;
    }

    ApplyPatches(true);

    if (IniInt("watchdog", 1)) {
        int ticks = 0;
        while (true) {
            Sleep(1000);

            // Do not recreate detours, but the checks are idempotent.
            ApplyPatches(false);

            if ((ticks % 2) == 0 && IniInt("log_values", 1)) {
                LogValues();
            }

            ticks++;
        }
    }

    return 0;
}

static bool LoadRealD3D9() {
    if (g_realD3D9) {
        return true;
    }

    wchar_t sys[MAX_PATH]{};
    GetSystemDirectoryW(sys, MAX_PATH);

    wchar_t path[MAX_PATH]{};
    swprintf_s(path, L"%s\\d3d9.dll", sys);

    g_realD3D9 = LoadLibraryW(path);
    if (!g_realD3D9) {
        Log("Failed to load real d3d9.dll err=%lu", GetLastError());
        return false;
    }

    Log("Loaded real d3d9.dll.");
    return true;
}

#ifndef RA3FPS_D3DX9_29_PROXY
extern "C" __declspec(dllexport)
IDirect3D9* WINAPI Direct3DCreate9(UINT sdkVersion) {
    InitPaths();
    WriteDefaultIniIfMissing();

    if (!LoadRealD3D9()) {
        return nullptr;
    }

    auto realFn = reinterpret_cast<Direct3DCreate9Fn>(
        GetProcAddress(g_realD3D9, "Direct3DCreate9")
    );

    if (!realFn) {
        Log("Real Direct3DCreate9 missing err=%lu", GetLastError());
        return nullptr;
    }

    IDirect3D9* result = realFn(sdkVersion);
    Log("Direct3DCreate9 sdk=%u result=%p", sdkVersion, result);
    if (!result) {
        return nullptr;
    }

    auto wrapped = new D3D9Proxy(result);
    Log("Direct3DCreate9 wrapped real=%p proxy=%p", result, wrapped);
    return wrapped;
}
#endif

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_thisDll = module;
        DisableThreadLibraryCalls(module);

        InitializeCriticalSection(&g_logLock);
        g_logLockReady = true;

        HANDLE h = CreateThread(nullptr, 0, PatchThread, nullptr, 0, nullptr);
        if (h) {
            CloseHandle(h);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        if (g_logLockReady) {
            DeleteCriticalSection(&g_logLock);
            g_logLockReady = false;
        }
    }

    return TRUE;
}
