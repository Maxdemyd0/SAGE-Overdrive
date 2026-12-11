// Local presentation/input corrections. No simulation or client clock writes.
#include <initializer_list>
#include "ra3_unit_alpha.h"
#include "ra3_camera_pan_probe_math.h"
#include "ra3_zoom_pan_math.h"
static float g_cleanupHz=60.0f;
static float g_zoomPanMaxScale=512.0f;
static float g_zoomPanSpeedScale=1.0f;
static volatile LONG g_cleanupPan=0,g_zoomPan=0,g_cleanupCursor=0,g_panProbeRequested=0,g_panProbeEnabled=0;
static volatile LONG g_cleanupPanCalls=0,g_cleanupCursorCalls=0,g_cleanupCursorWrapped=0;
static volatile LONG g_cleanupDragCalls=0;
static volatile LONG g_cleanupPanSampleValid=0;
static volatile LONG g_panEdgeGateCalls=0,g_panEdgeGateAccepted=0,g_panEdgeGateRejected=0,g_panEdgeGatePositionInvalid=0;
static volatile LONG g_panEdgeGateInterior=0,g_panEdgeGateEdgeCandidate=0,g_panEdgeGateGuardedEdge=0,g_panEdgeGateViewportInvalid=0;
static volatile LONG g_panEdgeGateStartSamples=0,g_panEdgeGateStartChanges=0,g_panEdgeGateStartSame=0,g_panEdgeGateLastStartFrame=-1,g_panEdgeGateLastPreviousFrame=-1;
static volatile LONG g_panEdgeGateDirLeft=0,g_panEdgeGateDirRight=0,g_panEdgeGateDirTop=0,g_panEdgeGateDirBottom=0,g_panEdgeGateDirCorner=0;
static volatile LONG g_panEdgeGateLastX=0,g_panEdgeGateLastY=0,g_panEdgeGateLastResult=-1,g_panEdgeGateLastWidth=0,g_panEdgeGateLastHeight=0;
static volatile LONG g_unitAlphaFix=0,g_unitAlphaCalls=0,g_unitAlphaResets=0,g_unitAlphaFallbacks=0,g_unitAlphaClamps=0;
static SRWLOCK g_unitAlphaLock=SRWLOCK_INIT;
static constexpr size_t kUnitAlphaCacheCount=4096;
struct UnitAlphaCache {uint32_t drawable=0;UnitAlphaClock clock{};};
static UnitAlphaCache g_unitAlphaCache[kUnitAlphaCacheCount];
static uint8_t* g_unitAlphaCave=nullptr;
static DWORD g_cleanupLogTick=0;
struct CleanupPanSample {float rawX,rawY,x,y,hz,cameraHeight,zoomScale;};
static CleanupPanSample g_cleanupPanSample{};
static SRWLOCK g_cleanupPanSampleLock=SRWLOCK_INIT;
static float CleanupPanScale(float nominal,float hz) {return NominalRateScale(nominal,hz);}
static float CleanupZoomPanScale(float* outHeight){
    float height=0.0f;
    if(outHeight)*outHeight=0.0f;
    if(!GetRa3LiveCameraVerticalHeight(&height) ||
       !std::isfinite(g_ra3VanillaCameraMaxHeight) || g_ra3VanillaCameraMaxHeight<=0.0f)return 1.0f;
    if(outHeight)*outHeight=height;
    return ra3_zoom_pan::CombineCorrection(
        ra3_zoom_pan::Correction(height,g_ra3VanillaCameraMaxHeight,g_zoomPanMaxScale),
        g_zoomPanSpeedScale);
}
static uint32_t CleanupCursorIndex(uint32_t index) {return index&7u;}
enum PanProbeSource : uint8_t { PAN_SRC_UNKNOWN=0, PAN_SRC_EDGE=1, PAN_SRC_DRAG=2, PAN_SRC_AGGREGATE=3, PAN_SRC_COUNT=4 };
struct CleanupSite {uintptr_t address;size_t size;uint8_t original[12];};
struct PanProbeInputTls {
    uint8_t source=0;bool valid=false,mouseStateValid=false;
    uint32_t receiver=0;int32_t anchorX=0,anchorY=0,cursorX=0,cursorY=0,deltaX=0,deltaY=0;
    bool dragSettingsValid=false,fpsCorrectionApplied=false,optionsPointerValid=false,sensitivityFallback=false;
    uint32_t dragOptionsPointer=0;
    float axisScaleX=0,axisScaleY=0,dragSensitivity=0,fpsFactor=0;
    float rawX=0,rawY=0,correctedX=0,correctedY=0;LARGE_INTEGER qpc{};
};
struct PanProbeCallTls {bool active=false,commitValid=false,mouseStateValid=false,dragSettingsValid=false,fpsCorrectionApplied=false,optionsPointerValid=false,sensitivityFallback=false;void* manager=nullptr;uint32_t dragReceiver=0,dragOptionsPointer=0;int32_t anchorX=0,anchorY=0,cursorX=0,cursorY=0,deltaX=0,deltaY=0;LARGE_INTEGER inputQpc{},callQpc{},commitQpc{};float axisScaleX=0,axisScaleY=0,dragSensitivity=0,fpsFactor=0,rawX=0,rawY=0,correctedX=0,correctedY=0,commit[12]{};uint8_t source=0;};
struct PanProbeSourceStats {
    uint64_t calls=0,targetSamples=0,commitSamples=0,validInputSamples=0;
    uint64_t nonzeroVectors=0,targetChangedCalls=0,commitObservedCalls=0,committedMotionCalls=0;
    uint64_t movementMagnitudeSamples=0;
    uint64_t returnMaskCounts[16]{};
    double rawX=0,rawY=0,correctedX=0,correctedY=0,managerX=0,managerY=0;
    double targetX=0,targetY=0,targetZ=0,targetPath=0;
    double requestedMagnitude=0,appliedMagnitude=0,appliedRatio=0;
    double cameraX=0,cameraY=0,cameraZ=0,cameraPath=0;
    float height=0,maxHeight=0,scale40=0,scale2710=0,scale263c=0,scale2704=0;
    uint32_t settingsPointer=0;bool settingsPointerRead=false,settingsValueRead=false;
    uint32_t clientFrame=0,logicalFrame=0;bool frameValid=false;
};
struct PanProbeDetail {bool valid=false,cameraDeltaValid=false,mouseStateValid=false,dragSettingsValid=false,fpsCorrectionApplied=false;uint8_t source=0;uint32_t client=0,logical=0,dragReceiver=0;int32_t anchorX=0,anchorY=0,cursorX=0,cursorY=0,deltaX=0,deltaY=0;LARGE_INTEGER input{},call{},commit{};float axisScaleX=0,axisScaleY=0,dragSensitivity=0,fpsFactor=0,raw[2]{},corrected[2]{},manager[2]{},targetBefore[3]{},targetAfter[3]{},cameraBefore[3]{},cameraAfter[3]{},targetDelta[3]{},cameraDelta[3]{},height=0,maxHeight=0,scale40=0,scale2710=0,scale263c=0,scale2704=0;};
static thread_local PanProbeInputTls g_panProbeInputTls{};
static thread_local PanProbeCallTls g_panProbeCallTls{};
static PanProbeSourceStats g_panProbeStats[PAN_SRC_COUNT]{};
static volatile LONG g_panProbeProducerAttempts[PAN_SRC_COUNT]{};
static volatile LONG g_panProbeProducerNonzero[PAN_SRC_COUNT]{};
static SRWLOCK g_panProbeStatsLock=SRWLOCK_INIT;
static DWORD g_panProbeLogTick=0,g_panProbeRetryTick=0;
static LARGE_INTEGER g_panProbeWindowStart{},g_panProbeFrequency{};
static bool g_panProbeLastCameraValid=false;
static void* g_panProbeLastCameraManager=nullptr;
static ra3_camera_pan_probe::Vec3 g_panProbeLastCamera{};
static void* g_panManager50Original=nullptr;
static void* g_panTransformCommitOriginal=nullptr;
static void* g_panEdgeActivationOriginal=nullptr;
static volatile LONG g_panProbeInstallFailed=0;
static void* g_panDragMessageOriginal=nullptr;
static void* g_panDragInitOriginal=nullptr;
static volatile LONG g_panDragActive=0,g_panDragInitCount=0,g_panDragMessageCount=0;
static volatile LONG g_panDragMoveCount=0,g_panDragReleaseCount=0,g_panDragOtherMessageCount=0;
static volatile LONG g_panDragMessagePayloadValid=0,g_panDragAnchorChanges=0,g_panDragControllerUpdates=0;
static volatile LONG g_panDragDetailCount=0,g_panDragStateValid=0;
static volatile LONG g_panDragLastAnchorX=0,g_panDragLastAnchorY=0,g_panDragLastCursorX=0,g_panDragLastCursorY=0;
static volatile LONG g_panDragLastDeltaX=0,g_panDragLastDeltaY=0,g_panDragLastEvent=0,g_panDragLastReceiver=0;
static volatile LONG g_panDragLastPayloadX=0,g_panDragLastPayloadY=0;
static LARGE_INTEGER g_panDragSessionQpc{};

static constexpr uintptr_t kPanCameraManagerGlobal=0x00CE4C74;
static constexpr uintptr_t kPanCameraManagerVtable=0x00C15568;
static constexpr uintptr_t kPanCameraManagerMethod50=0x006166E0;
static constexpr uintptr_t kPanTransformCommitAddress=0x004D9620;
static const uint8_t* const kPanTransformCommitSignature=ra3_camera_pan_probe::kTransformCommitSignature;
static uint8_t* g_panProbeTransformTrampoline=nullptr;
struct PanProbeCallsite {uintptr_t call;uint8_t callBytes[2];uintptr_t ret;uint8_t retBytes[3];};
static constexpr PanProbeCallsite kPanProbeCallsites[] = {
    {0x00A59BD5,{0xFF,0xD0},0x00A59BD7,{0x5F,0x89,0x5E}}, // CALL EAX; POP EDI; MOV [ESI+0x10],EBX
    {0x00A598EA,{0xFF,0xD2},0x00A598EC,{0x8B,0xD8,0x8D}}, // CALL EDX; MOV EBX,EAX; LEA EAX,...
    {0x00A56483,{0xFF,0xD2},0x00A56485,{0x0F,0x57,0xC0}}  // CALL EDX; XORPS XMM0,XMM0
};

static const char* PanProbeSourceName(uint8_t source) {
    switch(source){case PAN_SRC_EDGE:return "edge";case PAN_SRC_DRAG:return "drag";case PAN_SRC_AGGREGATE:return "controller_aggregate";default:return "other";}
}
static ra3_camera_pan_probe::Vec3 PanProbeVec3(const float* v){return {v[0],v[1],v[2]};}
static bool PanProbeReadClientFrame(uint32_t* frame){
    if(!frame)return false;uint32_t obj=0,vtable=0,fn=0;
    if(!ReadU32Safe(VA(0x00CE4C10),&obj)||!obj||!ReadU32Safe(reinterpret_cast<uint8_t*>(obj),&vtable)||!vtable||!ReadU32Safe(reinterpret_cast<uint8_t*>(vtable+0x74),&fn)||!fn)return false;
    uintptr_t fnVa=AddressToGhidraVA(fn);if(fnVa<0x00400000||fnVa>=0x00C00000)return false;
    __try {*frame=reinterpret_cast<uint32_t(__thiscall*)(void*)>(fn)(reinterpret_cast<void*>(obj));return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
static void PanProbeReadFrames(uint32_t* client,uint32_t* logical,bool* clientValid,bool* logicalValid){
    *clientValid=PanProbeReadClientFrame(client);*logicalValid=false;
    uint32_t logic=0;if(ReadU32Safe(VA(0x00CE21A4),&logic)&&logic)*logicalValid=ReadU32Safe(reinterpret_cast<uint8_t*>(logic+0x50),logical);
}
static bool PanProbeReadViewport(int* width,int* height);
static int32_t PanProbeDelta32(int32_t current,int32_t anchor){return (int32_t)((uint32_t)current-(uint32_t)anchor);}
static bool PanProbeReadDragState(uint32_t object,int32_t* anchorX,int32_t* anchorY,int32_t* cursorX,int32_t* cursorY){
    if(object<=0x00400000||object>0xFFFFFFE3u)return false;
    return ReadBytesSafe(reinterpret_cast<uint8_t*>(object+0x0c),reinterpret_cast<uint8_t*>(anchorX),4)&&
           ReadBytesSafe(reinterpret_cast<uint8_t*>(object+0x10),reinterpret_cast<uint8_t*>(anchorY),4)&&
           ReadBytesSafe(reinterpret_cast<uint8_t*>(object+0x14),reinterpret_cast<uint8_t*>(cursorX),4)&&
           ReadBytesSafe(reinterpret_cast<uint8_t*>(object+0x18),reinterpret_cast<uint8_t*>(cursorY),4);
}
static void PanProbeLogDragLifecycle(const char* eventName,uint32_t receiver,uint32_t event,int32_t payloadX,int32_t payloadY,bool payloadValid,int result,
    bool beforeValid=false,int32_t beforeAX=0,int32_t beforeAY=0,int32_t beforeCX=0,int32_t beforeCY=0,bool readAfter=true){
    LONG detail=InterlockedIncrement(&g_panDragDetailCount);if(detail>16)return;
    int32_t ax=0,ay=0,cx=0,cy=0;const bool stateValid=readAfter&&PanProbeReadDragState(receiver,&ax,&ay,&cx,&cy);
    uint32_t vtable=0;const bool vtableValid=receiver>0x00400000&&receiver<=0xFFFFFFFBu&&ReadU32Safe(reinterpret_cast<uint8_t*>(receiver),&vtable);
    int width=0,height=0;const bool viewportValid=PanProbeReadViewport(&width,&height);
    uint32_t client=0,logical=0;bool clientValid=false,logicalValid=false;PanProbeReadFrames(&client,&logical,&clientValid,&logicalValid);
    LARGE_INTEGER qpc{};QueryPerformanceCounter(&qpc);
    const int32_t deltaX=stateValid?PanProbeDelta32(cx,ax):0,deltaY=stateValid?PanProbeDelta32(cy,ay):0;
    const int32_t beforeDX=beforeValid?PanProbeDelta32(beforeCX,beforeAX):0,beforeDY=beforeValid?PanProbeDelta32(beforeCY,beforeAY):0;
    Log("RMB DRAG LIFECYCLE sessionQpc=%lld event=%s eventId=%08X receiver=%08X vtableRead=%d vtable=%08X payloadRead=%d payloadXY=(%d,%d) viewportValid=%d viewport=(%d,%d) beforeStateRead=%d beforeAnchor=(%d,%d) beforeCursor=(%d,%d) beforeDelta=(%d,%d) afterStateRead=%d afterAnchor=(%d,%d) afterCursor=(%d,%d) afterDelta=(%d,%d) active=%d result=%d client=%u clientValid=%d logic=%u logicValid=%d qpc=%lld sample=%ld",
        (long long)g_panDragSessionQpc.QuadPart,eventName,event,receiver,vtableValid?1:0,vtable,
        payloadValid?1:0,payloadValid?payloadX:0,payloadValid?payloadY:0,viewportValid?1:0,width,height,beforeValid?1:0,beforeAX,beforeAY,beforeCX,beforeCY,beforeDX,beforeDY,stateValid?1:0,ax,ay,cx,cy,deltaX,deltaY,
        InterlockedCompareExchange(&g_panDragActive,0,0),result,client,clientValid?1:0,logical,logicalValid?1:0,(long long)qpc.QuadPart,detail);
}
static int __fastcall PanProbeDragMessageHook(void* receiver,void*,void* message){
    using Fn=int(__thiscall*)(void*,void*);auto fn=reinterpret_cast<Fn>(g_panDragMessageOriginal);if(!fn)return 1;
    uint32_t eventId=0,payload=0;int32_t x=0,y=0;bool headerValid=message&&ReadU32Safe(reinterpret_cast<uint8_t*>(message),&eventId)&&ReadU32Safe(reinterpret_cast<uint8_t*>(message)+4,&payload);
    bool payloadValid=headerValid&&payload>0x00400000&&payload<=0xFFFFFFEBu&&
        ReadBytesSafe(reinterpret_cast<uint8_t*>(payload+0x0c),reinterpret_cast<uint8_t*>(&x),4)&&
        ReadBytesSafe(reinterpret_cast<uint8_t*>(payload+0x10),reinterpret_cast<uint8_t*>(&y),4);
    const uint32_t object=(uint32_t)(uintptr_t)receiver;int32_t beforeAX=0,beforeAY=0,beforeCX=0,beforeCY=0;
    const bool beforeValid=PanProbeReadDragState(object,&beforeAX,&beforeAY,&beforeCX,&beforeCY);
    const int result=fn(receiver,message);
    if(!InterlockedCompareExchange(&g_panProbeEnabled,0,0))return result;
    InterlockedIncrement(&g_panDragMessageCount);
    if(payloadValid)InterlockedIncrement(&g_panDragMessagePayloadValid);
    if(payloadValid){InterlockedExchange(&g_panDragLastPayloadX,x);InterlockedExchange(&g_panDragLastPayloadY,y);}
    if(eventId==0xD0AA15)InterlockedIncrement(&g_panDragMoveCount);
    else if(eventId==0xD0AA14){InterlockedIncrement(&g_panDragReleaseCount);InterlockedExchange(&g_panDragActive,0);}
    else InterlockedIncrement(&g_panDragOtherMessageCount);
    InterlockedExchange(&g_panDragLastEvent,(LONG)eventId);
    PanProbeLogDragLifecycle(eventId==0xD0AA15?"cursor_update":eventId==0xD0AA14?"release_or_cancel":"other_message",object,eventId,x,y,payloadValid,result,beforeValid,beforeAX,beforeAY,beforeCX,beforeCY,eventId!=0xD0AA14);
    return result;
}
static uint32_t __fastcall PanProbeDragInitHook(void* parent,void*,void* payload){
    using Fn=uint32_t(__thiscall*)(void*,void*);auto fn=reinterpret_cast<Fn>(g_panDragInitOriginal);if(!fn)return 0;
    int32_t x=0,y=0;bool payloadValid=payload&&ReadBytesSafe(reinterpret_cast<uint8_t*>(payload)+0x0c,reinterpret_cast<uint8_t*>(&x),4)&&ReadBytesSafe(reinterpret_cast<uint8_t*>(payload)+0x10,reinterpret_cast<uint8_t*>(&y),4);
    const uint32_t result=fn(parent,payload);
    if(!InterlockedCompareExchange(&g_panProbeEnabled,0,0))return result;
    InterlockedIncrement(&g_panDragInitCount);InterlockedExchange(&g_panDragActive,1);
    uint32_t child=0;if(parent)ReadU32Safe(reinterpret_cast<uint8_t*>(parent)+0x14,&child);
    PanProbeLogDragLifecycle("drag_controller_init",child,0,x,y,payloadValid,(int)result);
    return result;
}
static void PanProbeCaptureInput(uint32_t* r,size_t offset,uint8_t source){
    if(!InterlockedCompareExchange(&g_panProbeRequested,0,0))return;
    auto* vector=reinterpret_cast<float*>(r[3]+4+offset);PanProbeInputTls sample{};
    sample.source=source;sample.rawX=vector[0];sample.rawY=vector[1];sample.correctedX=sample.rawX;sample.correctedY=sample.rawY;
    if(source==PAN_SRC_DRAG){
        sample.receiver=r[1];
        const uintptr_t object=sample.receiver;
        sample.mouseStateValid=object>0x00400000&&object<=0xFFFFFFE7u&&
            ReadBytesSafe(reinterpret_cast<uint8_t*>(object+0x0c),reinterpret_cast<uint8_t*>(&sample.anchorX),4)&&
            ReadBytesSafe(reinterpret_cast<uint8_t*>(object+0x10),reinterpret_cast<uint8_t*>(&sample.anchorY),4)&&
            ReadBytesSafe(reinterpret_cast<uint8_t*>(object+0x14),reinterpret_cast<uint8_t*>(&sample.cursorX),4)&&
            ReadBytesSafe(reinterpret_cast<uint8_t*>(object+0x18),reinterpret_cast<uint8_t*>(&sample.cursorY),4);
        if(sample.mouseStateValid){
            InterlockedExchange(&g_panDragActive,1);
            sample.deltaX=PanProbeDelta32(sample.cursorX,sample.anchorX);sample.deltaY=PanProbeDelta32(sample.cursorY,sample.anchorY);
            const LONG oldX=InterlockedExchange(&g_panDragLastAnchorX,sample.anchorX);
            const LONG oldY=InterlockedExchange(&g_panDragLastAnchorY,sample.anchorY);
            const LONG oldReceiver=InterlockedExchange(&g_panDragLastReceiver,(LONG)sample.receiver);
            if(InterlockedCompareExchange(&g_panDragStateValid,0,0)&&oldReceiver==(LONG)sample.receiver&&
                (oldX!=sample.anchorX||oldY!=sample.anchorY))InterlockedIncrement(&g_panDragAnchorChanges);
            InterlockedExchange(&g_panDragLastCursorX,sample.cursorX);InterlockedExchange(&g_panDragLastCursorY,sample.cursorY);
            InterlockedExchange(&g_panDragLastDeltaX,sample.deltaX);InterlockedExchange(&g_panDragLastDeltaY,sample.deltaY);
            InterlockedExchange(&g_panDragStateValid,1);InterlockedIncrement(&g_panDragControllerUpdates);
        }
        uint32_t options=0;float fallback=0,nominal=30.0f;
        const bool axisX=ReadF32Safe(VA(0x00CB8E78),&sample.axisScaleX),axisY=ReadF32Safe(VA(0x00CB8E7C),&sample.axisScaleY);
        const bool optionsRead=ReadU32Safe(VA(0x00CCFE6C),&options);
        const bool optionsValid=optionsRead&&options>0x00400000&&options<=0xFFFFFFD0u;
        sample.optionsPointerValid=optionsValid;sample.dragOptionsPointer=options;
        const bool sensitivityRead=optionsValid
            ?ReadF32Safe(reinterpret_cast<uint8_t*>(options+0x2c),&sample.dragSensitivity)
            :(ReadF32Safe(VA(0x00BED250),&fallback)?(sample.dragSensitivity=fallback,true):false);
        sample.sensitivityFallback=!optionsValid;
        sample.dragSettingsValid=axisX&&axisY&&sensitivityRead;
        ReadF32Safe(VA(0x00CE5110),&nominal);
        sample.fpsCorrectionApplied=InterlockedCompareExchange(&g_cleanupPan,0,0)!=0;
        sample.fpsFactor=sample.fpsCorrectionApplied&&g_cleanupHz>0.0f?nominal/g_cleanupHz:1.0f;
    }
    QueryPerformanceCounter(&sample.qpc);sample.valid=true;g_panProbeInputTls=sample;
}
static void CleanupScaleVector(uint32_t* r,size_t offset,uint8_t source) {
    // PUSHFD followed by PUSHAD: saved ESP points at the flags word.
    auto* vector=reinterpret_cast<float*>(r[3]+4+offset);
    if(InterlockedCompareExchange(&g_panProbeRequested,0,0)){
        PanProbeCaptureInput(r,offset,source);
        if(source<PAN_SRC_COUNT){InterlockedIncrement(&g_panProbeProducerAttempts[source]);if(ra3_camera_pan_probe::IsNonzeroVector(vector[0],vector[1]))InterlockedIncrement(&g_panProbeProducerNonzero[source]);}
    }
    const float x=vector[0],y=vector[1];
    float nominal=30.0f;ReadBytesSafe(VA(0x00CE5110),reinterpret_cast<uint8_t*>(&nominal),4);
    if(g_cleanupPan && std::isfinite(nominal) && nominal>0.0f){
        const float rateScale=CleanupPanScale(nominal,g_cleanupHz);
        vector[0]*=rateScale;vector[1]*=rateScale;
    }
    float zoomScale=1.0f,cameraHeight=0.0f;
    if(source==PAN_SRC_DRAG && InterlockedCompareExchange(&g_zoomPan,0,0)){
        zoomScale=CleanupZoomPanScale(&cameraHeight);vector[0]*=zoomScale;vector[1]*=zoomScale;
    }
    if(g_cleanupPan || (source==PAN_SRC_DRAG&&InterlockedCompareExchange(&g_zoomPan,0,0))){
        LONG calls=InterlockedIncrement(&g_cleanupPanCalls);
        if((calls&63)==1 && TryAcquireSRWLockExclusive(&g_cleanupPanSampleLock)){
            g_cleanupPanSample={x,y,vector[0],vector[1],g_cleanupHz,cameraHeight,zoomScale};InterlockedExchange(&g_cleanupPanSampleValid,1);ReleaseSRWLockExclusive(&g_cleanupPanSampleLock);
        }
    }
    if(InterlockedCompareExchange(&g_panProbeRequested,0,0)&&source<PAN_SRC_COUNT){g_panProbeInputTls.correctedX=vector[0];g_panProbeInputTls.correctedY=vector[1];}
}
static void __cdecl CleanupPanObserve(uint32_t* r,uint8_t*) {CleanupScaleVector(r,0x18,PAN_SRC_EDGE);}
static void __cdecl CleanupDragObserve(uint32_t* r,uint8_t*) {CleanupScaleVector(r,8,PAN_SRC_DRAG);if(g_cleanupPan||g_zoomPan)InterlockedIncrement(&g_cleanupDragCalls);}
static void __cdecl CleanupCursorObserve(uint32_t* r,uint8_t*) {
    if(!g_cleanupCursor)return;
    uint32_t old=r[7];r[7]=CleanupCursorIndex(old);
    InterlockedIncrement(&g_cleanupCursorCalls);
    if(old!=r[7])InterlockedIncrement(&g_cleanupCursorWrapped);
}
static const CleanupSite kCleanupPan={0x00A59BD0,5,{0x8D,0x54,0x24,0x18,0x52}};
static const CleanupSite kCleanupRamp={0x00A599BC,6,{0xD9,0x05,0x10,0x51,0xCE,0x00}};
static const CleanupSite kCleanupDrag={0x00A598E5,5,{0x8D,0x44,0x24,0x08,0x50}};
static const CleanupSite kCleanupPanTransformCommit={0x004D9620,9,{0x8B,0x44,0x24,0x04,0xD9,0x00,0x56,0x8B,0xF1}};
static const CleanupSite kCleanupPanEdgeActivation={0x00A56580,10,{0x56,0x57,0x8B,0xF9,0x8B,0x0D,0xDC,0x4B,0xCE,0x00}};
// RMB drag message receiver (00A56060) and its controller constructor (00A56620).
// The first five/six bytes end on complete x86 instruction boundaries.
static const CleanupSite kCleanupDragMessage={0x00A56060,5,{0x8B,0x54,0x24,0x04,0x56}};
static const CleanupSite kCleanupDragInit={0x00A56620,6,{0x56,0x57,0x6A,0x1C,0x8B,0xF9}};
static const CleanupSite kCleanupCursor={0x00A56125,5,{0xE8,0xD6,0xDC,0xA7,0xFF}};
static const CleanupSite kCleanupJitter={0x00558EC0,7,{0x83,0xEC,0x10,0x53,0x56,0x8B,0xF1}};
static const CleanupSite kCleanupDrawableReturn={0x00564670,8,{0x83,0xEC,0x18,0x80,0x7C,0x24,0x1C,0x00}};
// FUN_00937B60 ordinary animation-channel delta. Mode 7 uses its own unpack
// progress helper and does not consume the scaled local animation step.
static const CleanupSite kCleanupModelAnimation={0x00937D72,6,{0xF3,0x0F,0x11,0x4C,0x24,0x10}};
// Exact two-instruction alpha load in DrawableTransform_Interpolate. Replaced
// with a local helper return (x87 ST0), then restores EDX as the original MOV did.
static const CleanupSite kCleanupUnitAlpha={0x00558FBF,9,{0x8B,0x15,0x3C,0xC4,0xCE,0x00,0xD9,0x42,0x60}};
static bool InstallJitterProbe();
static bool InstallDrawableUpdateFinalProbe();
static bool InstallModelAnimationRateFix();
static void LogJitterProbeIfDue();
static void LogDrawableUpdateFinalProbeIfDue();
static void LogModelAnimationRateFixIfDue();
static bool InstallUnitAlphaFix();
static uint8_t* g_cleanupPanCave=nullptr,*g_cleanupCursorCave=nullptr,*g_cleanupDragCave=nullptr;
static volatile LONG g_panProbeDetailBySource[PAN_SRC_COUNT]{};

static void PanProbeSaveFp(uint8_t* state){__asm { mov eax,state
    fxsave [eax] }}
static void PanProbeRestoreFp(uint8_t* state){__asm { mov eax,state
    fxrstor [eax] }}
static bool PanProbeReadManagerFloat(void* manager,size_t offset,float* out){return manager&&ReadF32Safe(reinterpret_cast<uint8_t*>(manager)+offset,out);}
struct PanProbeSettingsMaximum {uint32_t pointer=0;float value=0;bool pointerRead=false,valueRead=false;};
static PanProbeSettingsMaximum PanProbeReadConfiguredCameraMax(){
    PanProbeSettingsMaximum result{};
    result.pointerRead=ReadU32Safe(VA(0x00CEA820),&result.pointer);
    if(result.pointerRead&&result.pointer>0x00400000&&result.pointer<=0xFFFFFFF7u)
        result.valueRead=ReadF32Safe(reinterpret_cast<uint8_t*>(result.pointer)+0x8,&result.value);
    return result;
}
static bool PanProbeCallsitesMatch(){
    for(const auto& site:kPanProbeCallsites){uint8_t call[2]{},ret[3]{};
        if(!ReadBytesSafe(VA(site.call),call,sizeof(call))||!ReadBytesSafe(VA(site.ret),ret,sizeof(ret))||memcmp(call,site.callBytes,sizeof(call))||memcmp(ret,site.retBytes,sizeof(ret))){
            Log("CAMERA PAN PROBE CALLSITE MISMATCH call=%08X expected=%02X %02X actual=%02X %02X return=%08X expected=%02X %02X %02X actual=%02X %02X %02X",
                (unsigned)site.call,site.callBytes[0],site.callBytes[1],call[0],call[1],(unsigned)site.ret,site.retBytes[0],site.retBytes[1],site.retBytes[2],ret[0],ret[1],ret[2]);return false;
        }
    }
    Log("CAMERA PAN PROBE CALLSITE SIGNATURES MATCH edge=00A59BD5/BD7 drag=00A598EA/8EC aggregate=00A56483/485 (CALL opcodes and return instructions)");return true;
}
static void __fastcall PanProbeTransformCommitHook(void* object,void*,float* matrix){
    using Fn=void(__thiscall*)(void*,float*);auto fn=reinterpret_cast<Fn>(g_panTransformCommitOriginal);if(fn)fn(object,matrix);
    PanProbeCallTls* call=&g_panProbeCallTls;if(!InterlockedCompareExchange(&g_panProbeEnabled,0,0)||!call->active||!matrix)return;
    alignas(16) uint8_t fp[512];PanProbeSaveFp(fp);
    bool ok=ReadBytesSafe(reinterpret_cast<uint8_t*>(matrix),reinterpret_cast<uint8_t*>(call->commit),sizeof(call->commit));
    if(ok){for(float value:call->commit)if(!std::isfinite(value)){ok=false;break;}}
    if(ok){call->commitValid=true;QueryPerformanceCounter(&call->commitQpc);}
    PanProbeRestoreFp(fp);
}
static uint8_t __fastcall PanProbeManager50Hook(void* manager,void*,float* vector){
    using Fn=uint8_t(__thiscall*)(void*,float*);auto fn=reinterpret_cast<Fn>(g_panManager50Original);if(!fn)return 0;
    if(!InterlockedCompareExchange(&g_panProbeEnabled,0,0))return fn(manager,vector);
    uintptr_t returnVa=RA3_HOOK_RETURN_ADDRESS_VA();auto source=ra3_camera_pan_probe::SourceFromReturnAddress(returnVa);
    uint8_t sourceId=source==ra3_camera_pan_probe::Source::Edge?PAN_SRC_EDGE:source==ra3_camera_pan_probe::Source::Drag?PAN_SRC_DRAG:source==ra3_camera_pan_probe::Source::ControllerAggregate?PAN_SRC_AGGREGATE:PAN_SRC_UNKNOWN;
    alignas(16) uint8_t fp[512];PanProbeSaveFp(fp);
    PanProbeCallTls previousCall=g_panProbeCallTls;PanProbeCallTls call{};call.active=true;call.manager=manager;call.source=sourceId;QueryPerformanceCounter(&call.callQpc);
    float managerInput[2]{};bool inputValid=vector&&ReadBytesSafe(reinterpret_cast<uint8_t*>(vector),reinterpret_cast<uint8_t*>(managerInput),sizeof(managerInput));
    if(inputValid){call.correctedX=managerInput[0];call.correctedY=managerInput[1];}
    PanProbeInputTls input=g_panProbeInputTls;
    if((sourceId==PAN_SRC_EDGE||sourceId==PAN_SRC_DRAG)&&input.valid&&input.source==sourceId&&input.qpc.QuadPart<=call.callQpc.QuadPart&&call.callQpc.QuadPart-input.qpc.QuadPart<g_panProbeFrequency.QuadPart){
        call.inputQpc=input.qpc;call.rawX=input.rawX;call.rawY=input.rawY;call.correctedX=input.correctedX;call.correctedY=input.correctedY;
        call.mouseStateValid=input.mouseStateValid;call.dragReceiver=input.receiver;call.anchorX=input.anchorX;call.anchorY=input.anchorY;call.cursorX=input.cursorX;call.cursorY=input.cursorY;call.deltaX=input.deltaX;call.deltaY=input.deltaY;
        call.dragSettingsValid=input.dragSettingsValid;call.fpsCorrectionApplied=input.fpsCorrectionApplied;call.axisScaleX=input.axisScaleX;call.axisScaleY=input.axisScaleY;call.dragSensitivity=input.dragSensitivity;call.fpsFactor=input.fpsFactor;
        call.optionsPointerValid=input.optionsPointerValid;call.sensitivityFallback=input.sensitivityFallback;call.dragOptionsPointer=input.dragOptionsPointer;
        g_panProbeInputTls.valid=false;
    }else{call.inputQpc=call.callQpc;call.rawX=call.correctedX;call.rawY=call.correctedY;}
    float targetBefore[3]{},targetAfter[3]{};bool targetBeforeValid=PanProbeReadManagerFloat(manager,0x0c,&targetBefore[0])&&PanProbeReadManagerFloat(manager,0x10,&targetBefore[1])&&PanProbeReadManagerFloat(manager,0x14,&targetBefore[2]);
    float height=0,scale40=0,scale2710=0,scale263c=0,scale2704=0,maxHeight=0;
    const PanProbeSettingsMaximum settingsMax=PanProbeReadConfiguredCameraMax();maxHeight=settingsMax.value;
    PanProbeReadManagerFloat(manager,0x2624,&height);PanProbeReadManagerFloat(manager,0x40,&scale40);PanProbeReadManagerFloat(manager,0x2710,&scale2710);PanProbeReadManagerFloat(manager,0x263c,&scale263c);PanProbeReadManagerFloat(manager,0x2704,&scale2704);
    uint32_t client=0,logical=0;bool clientValid=false,logicalValid=false;PanProbeReadFrames(&client,&logical,&clientValid,&logicalValid);
    call.manager=manager;g_panProbeCallTls=call;
    PanProbeRestoreFp(fp);
    uint8_t result=fn(manager,vector);
    PanProbeSaveFp(fp);
    call=g_panProbeCallTls;g_panProbeCallTls=previousCall;
    bool targetAfterValid=PanProbeReadManagerFloat(manager,0x0c,&targetAfter[0])&&PanProbeReadManagerFloat(manager,0x10,&targetAfter[1])&&PanProbeReadManagerFloat(manager,0x14,&targetAfter[2]);
    ra3_camera_pan_probe::Vec3 targetDelta{};if(targetBeforeValid&&targetAfterValid)targetDelta=ra3_camera_pan_probe::Difference(PanProbeVec3(targetAfter),PanProbeVec3(targetBefore));
    const bool targetChanged=ra3_camera_pan_probe::Length(targetDelta)>1e-5;
    const bool inputNonzero=inputValid&&ra3_camera_pan_probe::IsNonzeroVector(managerInput[0],managerInput[1]);
    const double calculatedHeightScale=ra3_camera_pan_probe::HeightScale(scale40,scale2710);
    const double requestedWorldMagnitude=inputValid?ra3_camera_pan_probe::RequestedWorldMagnitude(managerInput[0],managerInput[1],calculatedHeightScale):0.0;
    const double appliedTargetMagnitude=ra3_camera_pan_probe::Length(targetDelta);
    const double appliedRatio=requestedWorldMagnitude>1e-9?appliedTargetMagnitude/requestedWorldMagnitude:0.0;
    ra3_camera_pan_probe::Vec3 cameraBefore{},cameraAfter{},cameraDelta{};bool cameraDeltaValid=false;
    if(call.commitValid){cameraAfter={call.commit[3],call.commit[7],call.commit[11]};AcquireSRWLockExclusive(&g_panProbeStatsLock);
        if(g_panProbeLastCameraValid&&g_panProbeLastCameraManager==manager){cameraBefore=g_panProbeLastCamera;cameraDelta=ra3_camera_pan_probe::Difference(cameraAfter,cameraBefore);cameraDeltaValid=true;}
        g_panProbeLastCamera=cameraAfter;g_panProbeLastCameraManager=manager;g_panProbeLastCameraValid=true;ReleaseSRWLockExclusive(&g_panProbeStatsLock);}
    uint8_t statSource=sourceId<PAN_SRC_COUNT?sourceId:PAN_SRC_UNKNOWN;
    PanProbeDetail detail{};detail.valid=true;detail.cameraDeltaValid=cameraDeltaValid;detail.mouseStateValid=call.mouseStateValid;detail.dragSettingsValid=call.dragSettingsValid;detail.fpsCorrectionApplied=call.fpsCorrectionApplied;detail.source=statSource;detail.client=client;detail.logical=logical;detail.dragReceiver=call.dragReceiver;detail.anchorX=call.anchorX;detail.anchorY=call.anchorY;detail.cursorX=call.cursorX;detail.cursorY=call.cursorY;detail.deltaX=call.deltaX;detail.deltaY=call.deltaY;detail.axisScaleX=call.axisScaleX;detail.axisScaleY=call.axisScaleY;detail.dragSensitivity=call.dragSensitivity;detail.fpsFactor=call.fpsFactor;detail.input=call.inputQpc;detail.call=call.callQpc;detail.commit=call.commitQpc;
    detail.raw[0]=call.rawX;detail.raw[1]=call.rawY;detail.corrected[0]=call.correctedX;detail.corrected[1]=call.correctedY;if(inputValid){detail.manager[0]=managerInput[0];detail.manager[1]=managerInput[1];}
    memcpy(detail.targetBefore,targetBefore,sizeof(targetBefore));memcpy(detail.targetAfter,targetAfter,sizeof(targetAfter));detail.targetDelta[0]=(float)targetDelta.x;detail.targetDelta[1]=(float)targetDelta.y;detail.targetDelta[2]=(float)targetDelta.z;
    detail.cameraBefore[0]=(float)cameraBefore.x;detail.cameraBefore[1]=(float)cameraBefore.y;detail.cameraBefore[2]=(float)cameraBefore.z;detail.cameraAfter[0]=(float)cameraAfter.x;detail.cameraAfter[1]=(float)cameraAfter.y;detail.cameraAfter[2]=(float)cameraAfter.z;detail.cameraDelta[0]=(float)cameraDelta.x;detail.cameraDelta[1]=(float)cameraDelta.y;detail.cameraDelta[2]=(float)cameraDelta.z;
    detail.height=height;detail.maxHeight=maxHeight;detail.scale40=scale40;detail.scale2710=scale2710;detail.scale263c=scale263c;detail.scale2704=scale2704;
    AcquireSRWLockExclusive(&g_panProbeStatsLock);auto& stats=g_panProbeStats[statSource];stats.calls++;if(targetBeforeValid&&targetAfterValid)stats.targetSamples++;if(call.commitValid)stats.commitSamples++;if(inputValid){stats.validInputSamples++;stats.managerX+=managerInput[0];stats.managerY+=managerInput[1];stats.requestedMagnitude+=requestedWorldMagnitude;stats.appliedMagnitude+=appliedTargetMagnitude;stats.appliedRatio+=appliedRatio;stats.movementMagnitudeSamples++;}if(inputNonzero)stats.nonzeroVectors++;if(targetChanged)stats.targetChangedCalls++;if(call.commitValid)stats.commitObservedCalls++;if(cameraDeltaValid&&ra3_camera_pan_probe::Length(cameraDelta)>1e-5)stats.committedMotionCalls++;stats.returnMaskCounts[result&0x0f]++;stats.rawX+=call.rawX;stats.rawY+=call.rawY;stats.correctedX+=call.correctedX;stats.correctedY+=call.correctedY;
    stats.targetX+=targetDelta.x;stats.targetY+=targetDelta.y;stats.targetZ+=targetDelta.z;stats.targetPath+=ra3_camera_pan_probe::Length(targetDelta);
    if(cameraDeltaValid){stats.cameraX+=cameraDelta.x;stats.cameraY+=cameraDelta.y;stats.cameraZ+=cameraDelta.z;stats.cameraPath+=ra3_camera_pan_probe::Length(cameraDelta);}
    stats.height=height;stats.maxHeight=maxHeight;stats.settingsPointer=settingsMax.pointer;stats.settingsPointerRead=settingsMax.pointerRead;stats.settingsValueRead=settingsMax.valueRead;stats.scale40=scale40;stats.scale2710=scale2710;stats.scale263c=scale263c;stats.scale2704=scale2704;stats.clientFrame=client;stats.logicalFrame=logical;stats.frameValid=clientValid&&logicalValid;ReleaseSRWLockExclusive(&g_panProbeStatsLock);
    if((ra3_camera_pan_probe::Length(targetDelta)>1e-5||ra3_camera_pan_probe::Length(cameraDelta)>1e-5)&&InterlockedIncrement(&g_panProbeDetailBySource[statSource])<=4){
        double qpcHz=g_panProbeFrequency.QuadPart>0?(double)g_panProbeFrequency.QuadPart:1.0;double inputLatency=call.callQpc.QuadPart>=call.inputQpc.QuadPart?(double)(call.callQpc.QuadPart-call.inputQpc.QuadPart)/qpcHz:0.0;double commitLatency=call.commitValid&&call.commitQpc.QuadPart>=call.callQpc.QuadPart?(double)(call.commitQpc.QuadPart-call.callQpc.QuadPart)/qpcHz:0.0;
        const float reconstructedX=call.mouseStateValid&&call.dragSettingsValid?(float)call.deltaX*call.axisScaleX*call.dragSensitivity:0.0f;
        const float reconstructedY=call.mouseStateValid&&call.dragSettingsValid?(float)call.deltaY*call.axisScaleY*call.dragSensitivity:0.0f;
        Log("CAMERA PAN SAMPLE src=%s sessionQpc=%lld ret=%08X returnMask=%02X qpcInput=%lld qpcMethod=%lld qpcCommit=%lld inputToMethod=%.6f methodToCommit=%.6f client=%u logic=%u raw=(%.5f,%.5f) corrected=(%.5f,%.5f) manager=(%.5f,%.5f) managerNonzero=%d rmbStateValid=%d rmbReceiver=%08X anchor=(%d,%d) cursor=(%d,%d) pixelDelta=(%d,%d) axisScaleValid=%d axisScale=(%.7f,%.7f) dragSettingValid=%d optionsPtrRead=%d optionsPtr=%08X settingFallback=%d dragSensitivity=%.7f reconstructedRaw=(%.5f,%.5f) correctionApplied=%d fpsFactor=%.6f rmbActive=%d requestedPreAdjustmentMagnitude=%.5f targetBefore=(%.3f,%.3f,%.3f) targetAfter=(%.3f,%.3f,%.3f) targetAppliedDelta=(%.5f,%.5f,%.5f) appliedMagnitude=%.5f appliedOverRequested=%.5f targetChanged=%d cameraTransformDeltaValid=%d cameraTransformTBefore=(%.3f,%.3f,%.3f) cameraTransformTAfter=(%.3f,%.3f,%.3f) height=%.3f settingsPtrRead=%d settingsPtr=%08X settingsValueRead=%d configuredCameraMax=%.3f managerField2704=%.3f field263c=%.3f scale40=%.6f scale2710=%.6f calculatedHeightScale=%.6f",
            PanProbeSourceName(statSource),(long long)g_panDragSessionQpc.QuadPart,(unsigned)returnVa,(unsigned)result,(long long)call.inputQpc.QuadPart,(long long)call.callQpc.QuadPart,(long long)call.commitQpc.QuadPart,inputLatency,commitLatency,client,logical,call.rawX,call.rawY,call.correctedX,call.correctedY,detail.manager[0],detail.manager[1],inputNonzero?1:0,call.mouseStateValid?1:0,call.dragReceiver,call.anchorX,call.anchorY,call.cursorX,call.cursorY,call.deltaX,call.deltaY,call.dragSettingsValid?1:0,call.axisScaleX,call.axisScaleY,call.dragSettingsValid?1:0,call.optionsPointerValid?1:0,call.dragOptionsPointer,call.sensitivityFallback?1:0,call.dragSensitivity,reconstructedX,reconstructedY,call.fpsCorrectionApplied?1:0,call.fpsFactor,InterlockedCompareExchange(&g_panDragActive,0,0),requestedWorldMagnitude,targetBefore[0],targetBefore[1],targetBefore[2],targetAfter[0],targetAfter[1],targetAfter[2],detail.targetDelta[0],detail.targetDelta[1],detail.targetDelta[2],appliedTargetMagnitude,appliedRatio,targetChanged?1:0,cameraDeltaValid?1:0,detail.cameraBefore[0],detail.cameraBefore[1],detail.cameraBefore[2],detail.cameraAfter[0],detail.cameraAfter[1],detail.cameraAfter[2],height,settingsMax.pointerRead?1:0,settingsMax.pointer,settingsMax.valueRead?1:0,maxHeight,scale2704,scale263c,scale40,scale2710,calculatedHeightScale);
    }
    PanProbeRestoreFp(fp);return result;
}
static bool PanProbeReadViewport(int* width,int* height){
    uint32_t object=0,vtable=0,widthFn=0,heightFn=0;
    if(!width||!height||!ReadU32Safe(VA(0x00CE4BDC),&object)||!object||
       !ReadU32Safe(reinterpret_cast<uint8_t*>(object),&vtable)||!vtable||
       !ReadU32Safe(reinterpret_cast<uint8_t*>(vtable+0x44),&widthFn)||
       !ReadU32Safe(reinterpret_cast<uint8_t*>(vtable+0x48),&heightFn)||!widthFn||!heightFn)return false;
    uintptr_t w=AddressToGhidraVA(widthFn),h=AddressToGhidraVA(heightFn);
    if(w<0x00400000||w>=0x00C00000||h<0x00400000||h>=0x00C00000)return false;
    __try{*width=reinterpret_cast<int(__thiscall*)(void*)>(w)(reinterpret_cast<void*>(object));
          *height=reinterpret_cast<int(__thiscall*)(void*)>(h)(reinterpret_cast<void*>(object));}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return *width>6&&*width<=32768&&*height>6&&*height<=32768;
}
static int __fastcall PanProbeEdgeActivationHook(void* controller,void*,int* cursorPosition){
    using Fn=int(__thiscall*)(void*,int*);
    auto fn=reinterpret_cast<Fn>(g_panEdgeActivationOriginal);
    if(!fn)return 1;
    int xy[2]{};
    const bool positionValid=cursorPosition&&ReadBytesSafe(reinterpret_cast<uint8_t*>(cursorPosition),reinterpret_cast<uint8_t*>(xy),sizeof(xy));
    const int result=fn(controller,cursorPosition);
    if(!InterlockedCompareExchange(&g_panProbeEnabled,0,0))return result;
    InterlockedIncrement(&g_panEdgeGateCalls);
    if(!positionValid){InterlockedIncrement(&g_panEdgeGatePositionInvalid);return result;}
    InterlockedExchange(&g_panEdgeGateLastX,xy[0]);InterlockedExchange(&g_panEdgeGateLastY,xy[1]);InterlockedExchange(&g_panEdgeGateLastResult,result);
    int width=0,height=0;const bool viewportValid=PanProbeReadViewport(&width,&height);
    if(!viewportValid)InterlockedIncrement(&g_panEdgeGateViewportInvalid);
    else {InterlockedExchange(&g_panEdgeGateLastWidth,width);InterlockedExchange(&g_panEdgeGateLastHeight,height);}
    const bool edgeCandidate=viewportValid&&ra3_camera_pan_probe::IsEdgeCandidate(xy[0],xy[1],width,height);
    if(edgeCandidate)InterlockedIncrement(&g_panEdgeGateEdgeCandidate);else if(viewportValid)InterlockedIncrement(&g_panEdgeGateInterior);
    if(result!=0){InterlockedIncrement(&g_panEdgeGateRejected);if(edgeCandidate)InterlockedIncrement(&g_panEdgeGateGuardedEdge);return result;}
    InterlockedIncrement(&g_panEdgeGateAccepted);
    // FUN_00A518B0 stores signed edge directions at child +0x14/+0x18.
    uint32_t child=0;int32_t dx=0,dy=0,startFrame=0,previousFrame=0;
    if(ReadU32Safe(reinterpret_cast<uint8_t*>(controller)+0x14,&child)&&child){
        const bool directionValid=ReadBytesSafe(reinterpret_cast<uint8_t*>(child+0x14),reinterpret_cast<uint8_t*>(&dx),sizeof(dx))&&
                                  ReadBytesSafe(reinterpret_cast<uint8_t*>(child+0x18),reinterpret_cast<uint8_t*>(&dy),sizeof(dy));
        const bool stampsValid=ReadBytesSafe(reinterpret_cast<uint8_t*>(child+0x0c),reinterpret_cast<uint8_t*>(&startFrame),sizeof(startFrame))&&
                               ReadBytesSafe(reinterpret_cast<uint8_t*>(child+0x10),reinterpret_cast<uint8_t*>(&previousFrame),sizeof(previousFrame));
        if(directionValid){
            if(dx<0)InterlockedIncrement(&g_panEdgeGateDirLeft);else if(dx>0)InterlockedIncrement(&g_panEdgeGateDirRight);
            if(dy<0)InterlockedIncrement(&g_panEdgeGateDirTop);else if(dy>0)InterlockedIncrement(&g_panEdgeGateDirBottom);
            if(dx!=0&&dy!=0)InterlockedIncrement(&g_panEdgeGateDirCorner);
        }
        if(stampsValid){
            InterlockedIncrement(&g_panEdgeGateStartSamples);
            const LONG prior=InterlockedExchange(&g_panEdgeGateLastStartFrame,startFrame);
            InterlockedExchange(&g_panEdgeGateLastPreviousFrame,previousFrame);
            if(prior>=0){if(prior==startFrame)InterlockedIncrement(&g_panEdgeGateStartSame);else InterlockedIncrement(&g_panEdgeGateStartChanges);}
        }
    }
    return result;
}
static uint8_t* CleanupEmit(uint8_t* cave,const CleanupSite& site,void* callback,bool callFirst) {
    uint8_t* p=cave;
    if(callFirst){*p++=0xE8;*reinterpret_cast<int32_t*>(p)=static_cast<int32_t>(VA(0x004D3E00)-(p+4));p+=4;}
    const uint8_t save[]={0x9C,0x60,0x8B,0xDC,0x81,0xEC,0x10,0x02,0,0,0x83,0xE4,0xF0,
        0x0F,0xAE,0x04,0x24,0xDB,0xE3,0xFC,0x54,0x53,0xB8};
    memcpy(p,save,sizeof(save));p+=sizeof(save);*reinterpret_cast<uint32_t*>(p)=reinterpret_cast<uint32_t>(callback);p+=4;
    const uint8_t restore[]={0xFF,0xD0,0x83,0xC4,8,0x0F,0xAE,0x0C,0x24,0x8B,0xE3,0x61,0x9D};
    memcpy(p,restore,sizeof(restore));p+=sizeof(restore);
    if(!callFirst){memcpy(p,site.original,site.size);p+=site.size;}
    *p++=0xE9;*reinterpret_cast<int32_t*>(p)=static_cast<int32_t>(VA(site.address+site.size)-(p+4));return p+4;
}
static bool CleanupFreeze(HANDLE* peers,size_t* count,bool pan,bool cursor,bool probe=false,bool unitAlpha=false,bool finalProbe=false,bool modelAnimation=false,bool cameraProbe=false,bool panProbe=false) {
    *count=0;HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);if(snap==INVALID_HANDLE_VALUE)return false;
    THREADENTRY32 t{};t.dwSize=sizeof(t);bool ok=Thread32First(snap,&t)!=0;
    while(ok){
        if(t.th32OwnerProcessID==GetCurrentProcessId() && t.th32ThreadID!=GetCurrentThreadId()){
            if(*count==128){ok=false;break;}
            HANDLE h=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,t.th32ThreadID);
            if(!h || SuspendThread(h)==DWORD(-1)){if(h)CloseHandle(h);ok=false;break;}
            peers[(*count)++]=h;CONTEXT c{};c.ContextFlags=CONTEXT_CONTROL;
            if(!GetThreadContext(h,&c)){ok=false;break;}
            for(const auto& s:{kCleanupPan,kCleanupRamp,kCleanupDrag,kCleanupCursor,kCleanupJitter,kCleanupUnitAlpha,kCleanupDrawableReturn,kCleanupModelAnimation,kCleanupPanTransformCommit,kCleanupPanEdgeActivation,kCleanupDragMessage,kCleanupDragInit}){
                bool selected=s.address==kCleanupJitter.address?probe:s.address==kCleanupUnitAlpha.address?unitAlpha:s.address==kCleanupDrawableReturn.address?finalProbe:s.address==kCleanupModelAnimation.address?modelAnimation:s.address==kCleanupPanTransformCommit.address?cameraProbe:s.address==kCleanupPanEdgeActivation.address?panProbe:(s.address==kCleanupDragMessage.address||s.address==kCleanupDragInit.address)?panProbe:s.address==kCleanupCursor.address?cursor:pan;
                uintptr_t at=reinterpret_cast<uintptr_t>(VA(s.address));
                if(selected && c.Eip>=at && c.Eip<at+s.size)ok=false;
            }
            if(!ok)break;
        }
        if(!Thread32Next(snap,&t)){ok=GetLastError()==ERROR_NO_MORE_FILES;break;}
    }
    CloseHandle(snap);return ok;
}
static bool InstallPanProbeHooks(){
    if(!InterlockedCompareExchange(&g_panProbeRequested,0,0))return false;
    if(InterlockedCompareExchange(&g_panProbeEnabled,0,0))return true;
    if(g_addr.engineFamily!=ENGINE_RA3||!g_gameBase||!g_gameProfileName||strcmp(g_gameProfileName,"RA3 1.13")!=0){
        if(!InterlockedCompareExchange(&g_panProbeInstallFailed,1,0))Log("CAMERA PAN PROBE REFUSED: requires RA3 1.13 profile");return false;
    }
    if(!PanProbeCallsitesMatch()){InterlockedExchange(&g_panProbeInstallFailed,1);Log("CAMERA PAN PROBE REFUSED: classified return sites no longer match code");return false;}
    if(!PresentationSignature(kCleanupPanEdgeActivation.address,kCleanupPanEdgeActivation.original,kCleanupPanEdgeActivation.size)){
        if(!InterlockedCompareExchange(&g_panProbeInstallFailed,1,0))Log("CAMERA PAN PROBE REFUSED: edge activation signature mismatch at %08X",(unsigned)kCleanupPanEdgeActivation.address);return false;
    }
    uint32_t managerAddress=0,managerVtable=0,tableTarget=0;
    if(!ReadU32Safe(VA(kPanCameraManagerGlobal),&managerAddress)||!managerAddress||!ReadU32Safe(reinterpret_cast<uint8_t*>(managerAddress),&managerVtable)||!managerVtable){
        DWORD now=GetTickCount();if(now-g_panProbeRetryTick>=2000){g_panProbeRetryTick=now;Log("CAMERA PAN PROBE waiting for live camera manager global=%08X",(unsigned)kPanCameraManagerGlobal);}return false;
    }
    uintptr_t actualVtableVa=AddressToGhidraVA(managerVtable);
    if(!ra3_camera_pan_probe::ManagerVtableMatches(actualVtableVa)){
        if(!InterlockedCompareExchange(&g_panProbeInstallFailed,1,0))Log("CAMERA PAN PROBE REFUSED: live manager type mismatch object=%08X vtable=%08X expected=%08X",managerAddress,(unsigned)actualVtableVa,(unsigned)kPanCameraManagerVtable);return false;
    }
    if(!ReadU32Safe(reinterpret_cast<uint8_t*>(VA(kPanCameraManagerVtable)+20*sizeof(void*)),&tableTarget)||AddressToGhidraVA(tableTarget)!=kPanCameraManagerMethod50){
        if(!InterlockedCompareExchange(&g_panProbeInstallFailed,1,0))Log("CAMERA PAN PROBE REFUSED: vtable+0x50 mismatch expected=%08X actual=%08X",(unsigned)kPanCameraManagerMethod50,(unsigned)AddressToGhidraVA(tableTarget));return false;
    }
    if(!PresentationSignature(kCleanupPanTransformCommit.address,kCleanupPanTransformCommit.original,kCleanupPanTransformCommit.size)){
        if(!InterlockedCompareExchange(&g_panProbeInstallFailed,1,0))Log("CAMERA PAN PROBE REFUSED: transform-commit signature mismatch at %08X",(unsigned)kPanTransformCommitAddress);return false;
    }
    for(const auto& site:{kCleanupDragMessage,kCleanupDragInit})if(!PresentationSignature(site.address,site.original,site.size)){
        if(!InterlockedCompareExchange(&g_panProbeInstallFailed,1,0))Log("CAMERA PAN PROBE REFUSED: RMB lifecycle signature mismatch address=%08X",(unsigned)site.address);return false;
    }
    HANDLE peers[128];size_t count=0;bool ok=CleanupFreeze(peers,&count,false,false,false,false,false,false,true,true);
    bool transformAttempted=false,vtableAttempted=false,edgeActivationAttempted=false,dragMessageAttempted=false,dragInitAttempted=false;void** table=reinterpret_cast<void**>(VA(kPanCameraManagerVtable));
    if(ok){uint32_t current=0;ok=ReadU32Safe(reinterpret_cast<uint8_t*>(VA(kPanCameraManagerVtable)+20*sizeof(void*)),&current)&&AddressToGhidraVA(current)==kPanCameraManagerMethod50&&PresentationSignature(kCleanupPanTransformCommit.address,kCleanupPanTransformCommit.original,kCleanupPanTransformCommit.size);}
    if(ok){transformAttempted=true;ok=CreateTrampoline(VA(kPanTransformCommitAddress),reinterpret_cast<void*>(&PanProbeTransformCommitHook),sizeof(ra3_camera_pan_probe::kTransformCommitSignature),"RA3 camera pan transform commit observer",&g_panTransformCommitOriginal);g_panProbeTransformTrampoline=static_cast<uint8_t*>(g_panTransformCommitOriginal);}
    if(ok){vtableAttempted=true;ok=PatchVtableSlot(table,20,reinterpret_cast<void*>(&PanProbeManager50Hook),&g_panManager50Original,"RA3 camera manager +0x50 observer");}
    if(ok){edgeActivationAttempted=true;ok=CreateTrampoline(VA(kCleanupPanEdgeActivation.address),reinterpret_cast<void*>(&PanProbeEdgeActivationHook),kCleanupPanEdgeActivation.size,"RA3 edge-pan activation observer",&g_panEdgeActivationOriginal);}
    if(ok){dragMessageAttempted=true;ok=CreateTrampoline(VA(kCleanupDragMessage.address),reinterpret_cast<void*>(&PanProbeDragMessageHook),kCleanupDragMessage.size,"RA3 RMB drag message observer",&g_panDragMessageOriginal);}
    if(ok){dragInitAttempted=true;ok=CreateTrampoline(VA(kCleanupDragInit.address),reinterpret_cast<void*>(&PanProbeDragInitHook),kCleanupDragInit.size,"RA3 RMB drag anchor-init observer",&g_panDragInitOriginal);}
    if(ok){QueryPerformanceFrequency(&g_panProbeFrequency);QueryPerformanceCounter(&g_panProbeWindowStart);g_panDragSessionQpc=g_panProbeWindowStart;g_panProbeLogTick=GetTickCount();InterlockedExchange(&g_panProbeEnabled,1);}
    bool restored=true;
    if(!ok){
        if(vtableAttempted&&g_panManager50Original){DWORD old=0;if(VirtualProtect(&table[20],sizeof(void*),PAGE_EXECUTE_READWRITE,&old)){table[20]=g_panManager50Original;DWORD ignored=0;VirtualProtect(&table[20],sizeof(void*),old,&ignored);FlushInstructionCache(GetCurrentProcess(),&table[20],sizeof(void*));}else restored=false;g_panManager50Original=nullptr;}
        if(edgeActivationAttempted&&g_panEdgeActivationOriginal){restored=DualSilentWrite(VA(kCleanupPanEdgeActivation.address),kCleanupPanEdgeActivation.original,kCleanupPanEdgeActivation.size)&&restored;VirtualFree(g_panEdgeActivationOriginal,0,MEM_RELEASE);g_panEdgeActivationOriginal=nullptr;}
        if(dragInitAttempted&&g_panDragInitOriginal){restored=DualSilentWrite(VA(kCleanupDragInit.address),kCleanupDragInit.original,kCleanupDragInit.size)&&restored;VirtualFree(g_panDragInitOriginal,0,MEM_RELEASE);g_panDragInitOriginal=nullptr;}
        if(dragMessageAttempted&&g_panDragMessageOriginal){restored=DualSilentWrite(VA(kCleanupDragMessage.address),kCleanupDragMessage.original,kCleanupDragMessage.size)&&restored;VirtualFree(g_panDragMessageOriginal,0,MEM_RELEASE);g_panDragMessageOriginal=nullptr;}
        if(transformAttempted&&g_panTransformCommitOriginal){restored=DualSilentWrite(VA(kPanTransformCommitAddress),kPanTransformCommitSignature,sizeof(ra3_camera_pan_probe::kTransformCommitSignature))&&restored;VirtualFree(g_panTransformCommitOriginal,0,MEM_RELEASE);g_panTransformCommitOriginal=nullptr;g_panProbeTransformTrampoline=nullptr;}
    }
    DualResumePeers(peers,count);
    if(ok)Log("CAMERA PAN PROBE INSTALL SUCCESS build=rmb-drag-lifecycle-2026-10-10-v5 sessionQpc=%lld liveManager=%08X vtable=%08X slot=+0x50 target=%08X transformCommit=%08X edgeActivation=00A56580 rmbInit=00A56620 rmbMessage=00A56060 signature=MATCH inputSites=A59BD0,A598E5 callsiteChecks=3; observation-only",
        (long long)g_panDragSessionQpc.QuadPart,managerAddress,(unsigned)actualVtableVa,(unsigned)kPanCameraManagerMethod50,(unsigned)kPanTransformCommitAddress);
    else if(!InterlockedCompareExchange(&g_panProbeInstallFailed,1,0))Log("CAMERA PAN PROBE INSTALL FAILED rollback=%s",restored?"complete":"incomplete");
    return ok;
}
static bool InstallCleanup(bool pan,bool cursor,bool panProbe=false,bool zoomPan=false) {
    if(!pan && !cursor && !panProbe && !zoomPan)return true;
    if(g_addr.engineFamily!=ENGINE_RA3||!g_gameBase||!g_gameProfileName||strcmp(g_gameProfileName,"RA3 1.13")!=0){
        Log("CLEANUP REFUSED: RA3 1.13 profile required");return false;
    }
    if((pan||zoomPan||cursor)&&(!g_dualInstalled || !g_dualMutate || !g_pcEnabled || !IsRa3FastClientPreset(g_selectedFpsPreset) || g_addr.gameLogicUpdateFunc!=0x00521E90)){
        Log("CLEANUP REFUSED: active RA3 1.13 dualclock15/presentation bridge required");return false;
    }
    // Complete selected-set preflight before writes; rate correction needs the ramp,
    // while observation alone only needs the two vector-construction sites.
    for(const auto& s:{kCleanupPan,kCleanupRamp,kCleanupDrag,kCleanupCursor}){
        bool selected=s.address==kCleanupCursor.address?cursor:s.address==kCleanupRamp.address?pan:s.address==kCleanupDrag.address?(pan||panProbe||zoomPan):(pan||panProbe);
        if(selected && !PresentationSignature(s.address,s.original,s.size))return false;
    }
    uint8_t* pc=nullptr,*cc=nullptr,*dc=nullptr;
    if(pan||panProbe)pc=static_cast<uint8_t*>(VirtualAlloc(nullptr,128,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    if(cursor)cc=static_cast<uint8_t*>(VirtualAlloc(nullptr,128,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    if(pan||panProbe||zoomPan)dc=static_cast<uint8_t*>(VirtualAlloc(nullptr,128,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    bool ok=(!(pan||panProbe)||pc) && (!(pan||panProbe||zoomPan)||dc) && (!cursor||cc);
    if(ok && (pan||panProbe))CleanupEmit(pc,kCleanupPan,reinterpret_cast<void*>(&CleanupPanObserve),false);
    if(ok && cursor)CleanupEmit(cc,kCleanupCursor,reinterpret_cast<void*>(&CleanupCursorObserve),true);
    if(ok && (pan||panProbe||zoomPan))CleanupEmit(dc,kCleanupDrag,reinterpret_cast<void*>(&CleanupDragObserve),false);
    for(auto* cave:{pc,cc,dc})if(cave && ok){DWORD old;ok=VirtualProtect(cave,128,PAGE_EXECUTE_READ,&old)!=0 && FlushInstructionCache(GetCurrentProcess(),cave,128)!=0;}
    HANDLE peers[128];size_t count=0;if(ok)ok=CleanupFreeze(peers,&count,pan||panProbe||zoomPan,cursor);
    bool tried[4]{};CleanupSite sites[]={kCleanupRamp,kCleanupPan,kCleanupDrag,kCleanupCursor};
    for(int i=0;i<4 && ok;++i){
        const auto& s=sites[i];bool selected=i==0?pan:i==1?(pan||panProbe):i==2?(pan||panProbe||zoomPan):cursor;if(!selected)continue;
        ok=BytesEqual(VA(s.address),s.original,s.size);if(!ok)break;
        uint8_t patch[8]{};
        if(i==0){patch[0]=0xD9;patch[1]=0x05;*reinterpret_cast<uint32_t*>(patch+2)=reinterpret_cast<uint32_t>(&g_cleanupHz);}
        else {patch[0]=0xE9;*reinterpret_cast<int32_t*>(patch+1)=static_cast<int32_t>((i==1?pc:i==2?dc:cc)-(VA(s.address)+5));}
        tried[i]=true;ok=DualSilentWrite(VA(s.address),patch,s.size);
    }
    bool restored=true;if(!ok)for(int i=3;i>=0;--i)if(tried[i] && !DualSilentWrite(VA(sites[i].address),sites[i].original,sites[i].size))restored=false;
    if(ok){g_cleanupPanCave=pc;g_cleanupCursorCave=cc;g_cleanupDragCave=dc;g_cleanupPan=pan;g_zoomPan=zoomPan;g_cleanupCursor=cursor;}
    DualResumePeers(peers,count);
    if(!ok && restored){if(pc)VirtualFree(pc,0,MEM_RELEASE);if(cc)VirtualFree(cc,0,MEM_RELEASE);if(dc)VirtualFree(dc,0,MEM_RELEASE);}
    Log("CLEANUP INSTALL %s pan=%d zoomPan=%d zoomPanMaxScale=%.3f zoomPanSpeed=%.3f cursor=%d panProbeInput=%d rollback=%s sites=pan:A599BC,A59BD0,A598E5 zoomPan=RMB-only-at-A598E5 cursor:A56125",ok?"SUCCESS":"FAILED",g_cleanupPan,g_zoomPan,g_zoomPanMaxScale,g_zoomPanSpeedScale,g_cleanupCursor,panProbe,restored?"complete":"INCOMPLETE; caves retained");return ok;
}
static void LogPanProbeIfDue(){
    if(!InterlockedCompareExchange(&g_panProbeEnabled,0,0)||g_panProbeFrequency.QuadPart<=0)return;
    DWORD nowTick=GetTickCount();if(nowTick-g_panProbeLogTick<2000)return;g_panProbeLogTick=nowTick;
    LARGE_INTEGER now{};if(!QueryPerformanceCounter(&now))return;double seconds=(double)(now.QuadPart-g_panProbeWindowStart.QuadPart)/(double)g_panProbeFrequency.QuadPart;if(seconds<=0.0)return;g_panProbeWindowStart=now;
    PanProbeSourceStats snapshot[PAN_SRC_COUNT]{};AcquireSRWLockExclusive(&g_panProbeStatsLock);memcpy(snapshot,g_panProbeStats,sizeof(snapshot));memset(g_panProbeStats,0,sizeof(g_panProbeStats));ReleaseSRWLockExclusive(&g_panProbeStatsLock);
    float hz=PresentationHz();
    for(uint8_t source=0;source<PAN_SRC_COUNT;++source){const auto& s=snapshot[source];ra3_camera_pan_probe::Vec3 target{s.targetX,s.targetY,s.targetZ},camera{s.cameraX,s.cameraY,s.cameraZ};double targetNet=ra3_camera_pan_probe::UnitsPerSecond(target,seconds),cameraNet=ra3_camera_pan_probe::UnitsPerSecond(camera,seconds);double targetPath=s.targetPath/seconds,cameraPath=s.cameraPath/seconds;
        double callsPerSecond=(double)s.calls/seconds,avgDiv=s.calls?(double)s.calls:1.0;
        LONG producerAttempts=source==PAN_SRC_AGGREGATE?(LONG)s.calls:InterlockedExchange(&g_panProbeProducerAttempts[source],0);
        LONG producerNonzero=source==PAN_SRC_AGGREGATE?(LONG)s.nonzeroVectors:InterlockedExchange(&g_panProbeProducerNonzero[source],0);
        uint64_t maskAny=0,maskMinX=0,maskMaxX=0,maskMinY=0,maskMaxY=0;for(uint8_t mask=1;mask<16;++mask){uint64_t n=s.returnMaskCounts[mask];maskAny+=n;if(mask&1)maskMinX+=n;if(mask&2)maskMaxX+=n;if(mask&4)maskMinY+=n;if(mask&8)maskMaxY+=n;}
        double heightScale=ra3_camera_pan_probe::HeightScale(s.scale40,s.scale2710),movementDiv=s.movementMagnitudeSamples?(double)s.movementMagnitudeSamples:1.0;
        Log("CAMERA PAN WINDOW src=%s elapsed=%.3fs clientHz=%.3f producerAttempts=%ld producerNonzero=%ld managerCalls=%llu managerCallsPerSec=%.3f validInput=%llu managerNonzero=%llu targetChangedCalls=%llu commitObservedCalls=%llu committedMotionCalls=%llu boundsMaskAny=%llu boundsBelowMinX=%llu boundsAtAboveMaxX=%llu boundsBelowMinY=%llu boundsAtAboveMaxY=%llu targetSamples=%llu commitSamples=%llu avgRaw=(%.5f,%.5f) avgCorrected=(%.5f,%.5f) avgManager=(%.5f,%.5f) avgRequestedPreAdjustmentMagnitude=%.5f avgTargetAppliedMagnitude=%.5f avgAppliedOverRequested=%.5f targetAppliedNet=(%.4f,%.4f,%.4f) targetAppliedUnitsPerSec=%.4f targetPathUnitsPerSec=%.4f committedTransformTNet=(%.4f,%.4f,%.4f) committedTransformTNetUnitsPerSec=%.4f committedTransformTPathUnitsPerSec=%.4f height=%.3f configuredCameraMax=%.3f settingsPtrRead=%d settingsPtr=%08X settingsValueRead=%d managerField2704=%.3f field263c=%.3f scale40=%.6f scale2710=%.6f calculatedHeightScale=%.6f clientFrame=%u logicFrame=%u framesValid=%d detailRemaining=%ld",
            PanProbeSourceName(source),seconds,hz,producerAttempts,producerNonzero,(unsigned long long)s.calls,callsPerSecond,(unsigned long long)s.validInputSamples,(unsigned long long)s.nonzeroVectors,(unsigned long long)s.targetChangedCalls,(unsigned long long)s.commitObservedCalls,(unsigned long long)s.committedMotionCalls,(unsigned long long)maskAny,(unsigned long long)maskMinX,(unsigned long long)maskMaxX,(unsigned long long)maskMinY,(unsigned long long)maskMaxY,(unsigned long long)s.targetSamples,(unsigned long long)s.commitSamples,s.rawX/avgDiv,s.rawY/avgDiv,s.correctedX/avgDiv,s.correctedY/avgDiv,s.managerX/avgDiv,s.managerY/avgDiv,s.requestedMagnitude/movementDiv,s.appliedMagnitude/movementDiv,s.appliedRatio/movementDiv,target.x,target.y,target.z,targetNet,targetPath,camera.x,camera.y,camera.z,cameraNet,cameraPath,s.height,s.maxHeight,s.settingsPointerRead?1:0,s.settingsPointer,s.settingsValueRead?1:0,s.scale2704,s.scale263c,s.scale40,s.scale2710,heightScale,s.clientFrame,s.logicalFrame,s.frameValid?1:0,4-InterlockedCompareExchange(&g_panProbeDetailBySource[source],0,0));
    }
    LONG dragInits=InterlockedExchange(&g_panDragInitCount,0),dragMessages=InterlockedExchange(&g_panDragMessageCount,0),dragMoves=InterlockedExchange(&g_panDragMoveCount,0),dragReleases=InterlockedExchange(&g_panDragReleaseCount,0),dragOther=InterlockedExchange(&g_panDragOtherMessageCount,0),dragPayloadValid=InterlockedExchange(&g_panDragMessagePayloadValid,0),dragReanchors=InterlockedExchange(&g_panDragAnchorChanges,0),dragUpdates=InterlockedExchange(&g_panDragControllerUpdates,0);
    LONG dragStateValid=InterlockedCompareExchange(&g_panDragStateValid,0,0),dragAnchorX=InterlockedCompareExchange(&g_panDragLastAnchorX,0,0),dragAnchorY=InterlockedCompareExchange(&g_panDragLastAnchorY,0,0),dragCursorX=InterlockedCompareExchange(&g_panDragLastCursorX,0,0),dragCursorY=InterlockedCompareExchange(&g_panDragLastCursorY,0,0),dragDeltaX=InterlockedCompareExchange(&g_panDragLastDeltaX,0,0),dragDeltaY=InterlockedCompareExchange(&g_panDragLastDeltaY,0,0),dragReceiver=InterlockedCompareExchange(&g_panDragLastReceiver,0,0),dragEvent=InterlockedCompareExchange(&g_panDragLastEvent,0,0),dragPayloadX=InterlockedCompareExchange(&g_panDragLastPayloadX,0,0),dragPayloadY=InterlockedCompareExchange(&g_panDragLastPayloadY,0,0);
    Log("RMB DRAG INPUT WINDOW sessionQpc=%lld elapsed=%.3fs pid=%lu observer=rmb-drag-lifecycle-2026-10-10-v5 active=%d initAnchorEvents=%ld cursorUpdateEvents=%ld releaseOrCancelEvents=%ld otherMessages=%ld messagePayloadValid=%ld controllerUpdates=%ld observedAnchorChanges=%ld lastStateValid=%d receiver=%08X eventId=%08X payloadXY=(%d,%d) anchorXY=(%d,%d) cursorXY=(%d,%d) deltaXY=(%d,%d) clientHz=%.3f cameraHeight=%.3f; coords are raw game payload units, not assumed screen pixels",
        (long long)g_panDragSessionQpc.QuadPart,seconds,(unsigned long)GetCurrentProcessId(),InterlockedCompareExchange(&g_panDragActive,0,0),dragInits,dragMoves,dragReleases,dragOther,dragPayloadValid,dragUpdates,dragReanchors,dragStateValid?1:0,(unsigned)dragReceiver,(unsigned)dragEvent,dragPayloadX,dragPayloadY,dragAnchorX,dragAnchorY,dragCursorX,dragCursorY,dragDeltaX,dragDeltaY,hz,snapshot[PAN_SRC_DRAG].height);
    LONG edgeCalls=InterlockedExchange(&g_panEdgeGateCalls,0),edgeAccepted=InterlockedExchange(&g_panEdgeGateAccepted,0),edgeRejected=InterlockedExchange(&g_panEdgeGateRejected,0),edgeInvalid=InterlockedExchange(&g_panEdgeGatePositionInvalid,0);
    LONG interior=InterlockedExchange(&g_panEdgeGateInterior,0),edgeCandidate=InterlockedExchange(&g_panEdgeGateEdgeCandidate,0),guardedEdge=InterlockedExchange(&g_panEdgeGateGuardedEdge,0),viewportInvalid=InterlockedExchange(&g_panEdgeGateViewportInvalid,0);
    LONG stampSamples=InterlockedExchange(&g_panEdgeGateStartSamples,0),stampChanges=InterlockedExchange(&g_panEdgeGateStartChanges,0),stampSame=InterlockedExchange(&g_panEdgeGateStartSame,0),lastStart=InterlockedCompareExchange(&g_panEdgeGateLastStartFrame,-1,-1),lastPrevious=InterlockedCompareExchange(&g_panEdgeGateLastPreviousFrame,-1,-1);
    LONG edgeLeft=InterlockedExchange(&g_panEdgeGateDirLeft,0),edgeRight=InterlockedExchange(&g_panEdgeGateDirRight,0),edgeTop=InterlockedExchange(&g_panEdgeGateDirTop,0),edgeBottom=InterlockedExchange(&g_panEdgeGateDirBottom,0),edgeCorner=InterlockedExchange(&g_panEdgeGateDirCorner,0);
    LONG lastX=InterlockedCompareExchange(&g_panEdgeGateLastX,0,0),lastY=InterlockedCompareExchange(&g_panEdgeGateLastY,0,0),lastResult=InterlockedExchange(&g_panEdgeGateLastResult,-1),lastWidth=InterlockedCompareExchange(&g_panEdgeGateLastWidth,0,0),lastHeight=InterlockedCompareExchange(&g_panEdgeGateLastHeight,0,0);
    Log("CAMERA EDGE ACTIVATION WINDOW elapsed=%.3fs calls=%ld positionInvalid=%ld viewportInvalid=%ld interiorOrGuard=%ld edgeCandidates=%ld resultZeroAccepted=%ld resultOneAtEdgeGuarded=%ld directionLeft=%ld directionRight=%ld directionTop=%ld directionBottom=%ld directionCorner=%ld acceptedStampSamples=%ld acceptedStampChanges=%ld acceptedSameStamp=%ld lastStartFrame=%ld lastPreviousFrame=%ld lastPosition=(%ld,%ld) lastResult=%ld viewport=(%ld,%ld) edgeBandPx=3 note=eachResultZeroReplacesChildAndReinitializesRamp",seconds,edgeCalls,edgeInvalid,viewportInvalid,interior,edgeCandidate,edgeAccepted,guardedEdge,edgeLeft,edgeRight,edgeTop,edgeBottom,edgeCorner,stampSamples,stampChanges,stampSame,lastStart,lastPrevious,lastX,lastY,lastResult,lastWidth,lastHeight);
}
static void ConfigureCleanupOnce(){
    g_cleanupHz=PresentationHz();g_cleanupLogTick=GetTickCount();
    bool pan=IniInt("ra3_experimental_camera_pan_rate_fix",0)!=0,cursor=IniInt("ra3_experimental_pan_cursor_fix",0)!=0;
    g_zoomPanMaxScale=IniFloat("ra3_experimental_zoom_pan_max_scale",512.0f);
    g_zoomPanSpeedScale=IniFloat("ra3_experimental_zoom_pan_speed_scale",1.0f);
    const bool zoomPanRequested=IniInt("ra3_experimental_zoom_pan_compensation",0)!=0;
    if(!ra3_zoom_pan::IsSafeSpeedScale(g_zoomPanSpeedScale)){
        Log("ZOOM PAN SPEED SCALE REFUSED: invalid value %.6f; using 1.0",g_zoomPanSpeedScale);
        g_zoomPanSpeedScale=1.0f;
    }
    bool zoomPan=zoomPanRequested&&ra3_zoom_pan::IsSafeConfiguredCap(g_zoomPanMaxScale);
    if(zoomPanRequested&&!zoomPan)Log("ZOOM PAN COMPENSATION REFUSED: invalid max scale %.6f; safe range is [1,512]",g_zoomPanMaxScale);
    if(zoomPan){
        // Cleanup is configured on the first D3D device creation, which can
        // precede CameraSettings construction/parsing. Install the transform
        // probe independently of that settings pointer and use the verified
        // RA3 1.13 stock maximum as the normalization baseline. If the
        // settings object is already live, accept only a plausible vanilla
        // value; never normalize against the extended 4400-unit value.
        constexpr float kVerifiedRa3_113VanillaMaxHeight=550.0f;
        float vanillaMax=kVerifiedRa3_113VanillaMaxHeight;
        const bool probeInstalled=InstallRa3CameraHeightProbe();
        float settingsMax=0.0f;
        const bool settingsMaxValid=GetRa3VanillaCameraMaxHeight(&settingsMax) &&
            settingsMax>=300.0f && settingsMax<=700.0f;
        if(settingsMaxValid)vanillaMax=settingsMax;
        if(!probeInstalled){
            zoomPan=false;
            Log("ZOOM PAN COMPENSATION REFUSED: live camera-height probe unavailable; original RMB vector retained");
        }else{
            g_ra3VanillaCameraMaxHeight=vanillaMax;
            Log("ZOOM PAN CAMERA HEIGHT SOURCE=00612600 output liveVerticalDelta; vanillaMax=%.3f source=%s; invalid manager+0x2624 value not used",
                vanillaMax,settingsMaxValid?"live CameraSettings":"verified RA3 1.13 baseline");
        }
    }
    bool panProbe=IniInt("ra3_experimental_camera_pan_probe",0)!=0;InterlockedExchange(&g_panProbeRequested,panProbe?1:0);g_panProbeRetryTick=0;InterlockedExchange(&g_panProbeInstallFailed,0);
    bool jitter=IniInt("ra3_experimental_unit_jitter_probe",0)!=0;
    bool unitFix=IniInt("ra3_experimental_unit_interpolation_fix",0)!=0;
    bool finalProbe=IniInt("ra3_experimental_unit_transform_stage_probe",0)!=0;
    bool modelAnimation=IniInt("ra3_experimental_model_animation_rate_fix",0)!=0;
    Log("CLEANUP BUILD=zoom-pan-live-height-v2 INI=%s PAN=%d ZOOM_PAN=%d ZOOM_PAN_MAX=%.3f ZOOM_PAN_SPEED=%.3f CURSOR=%d PAN_PROBE=%d BAR=%ld JITTER_PROBE=%d UNIT_FIX=%d FINAL_STAGE_PROBE=%d MODEL_ANIM_FIX=%d; zoom pan=RMB-only cubic compensation; live height source=00612600; rate correction remains once",g_iniPath,pan,zoomPan,g_zoomPanMaxScale,g_zoomPanSpeedScale,cursor,panProbe,g_pcBar,jitter,unitFix,finalProbe,modelAnimation);
    bool cleanupInstalled=InstallCleanup(pan,cursor,panProbe,zoomPan);
    if(zoomPan&&!cleanupInstalled)Log("ZOOM PAN COMPENSATION REFUSED: required signature or dual-clock dependency unavailable; original RMB vector retained");
    if(panProbe&&cleanupInstalled)InstallPanProbeHooks();
    else if(panProbe){InterlockedExchange(&g_panProbeRequested,0);InterlockedExchange(&g_panProbeInstallFailed,1);Log("CAMERA PAN PROBE REFUSED: pan input observer signature/install preflight failed");}
    if(jitter){bool installed=InstallJitterProbe();Log("UNIT JITTER BUILD=experimental-jitter-probe-2026-10-05-v1 INI=%s FLAG=1 FIX_FLAG=%d TARGET=00558EC0 hook=%s; observation only",g_iniPath,unitFix,installed?"INSTALLED":"FAILED");}
    if(unitFix){bool installed=InstallUnitAlphaFix();Log("UNIT INTERPOLATION FIX BUILD=unit-alpha-endpoint-pair-2026-10-06-v2 INI=%s FLAG=1 TARGET=00558FBF rateHz=%.3f logicHz=15 identity=previous+current position/orientation endpoints logicalStamp=EXCLUDED hook=%s",g_iniPath,PresentationHz(),installed?"INSTALLED":"FAILED");}
    if(finalProbe){if(!jitter){bool installed=InstallJitterProbe();Log("UNIT JITTER INPUT PROBE hook=%s",installed?"INSTALLED":"FAILED");}bool installed=InstallDrawableUpdateFinalProbe();Log("UNIT TRANSFORM STAGE PROBE BUILD=transform-stage-2026-10-06-v1 TARGET=00564670 hook=%s",installed?"INSTALLED":"FAILED");}
    if(modelAnimation){bool installed=InstallModelAnimationRateFix();Log("MODEL ANIMATION RATE FIX BUILD=model-animation-rate-2026-10-06-v1 FLAG=1 target=00937D72 scale=%.6f hook=%s mode7=UNCHANGED",ModelAnimationRateScale(PresentationHz()),installed?"INSTALLED":"FAILED");}
}
static void LogCleanupIfDue(){
    if(InterlockedCompareExchange(&g_panProbeRequested,0,0)&&!InterlockedCompareExchange(&g_panProbeEnabled,0,0)&&!InterlockedCompareExchange(&g_panProbeInstallFailed,0,0))InstallPanProbeHooks();
    LogPanProbeIfDue();
    LogJitterProbeIfDue();
    LogDrawableUpdateFinalProbeIfDue();
    LogModelAnimationRateFixIfDue();
    if(!g_cleanupPan && !g_zoomPan && !g_cleanupCursor && !IniInt("ra3_experimental_unit_interpolation_fix",0) && !IniInt("ra3_experimental_model_animation_rate_fix",0))return;
    // Rate source is the existing stable 2-second client sample, not draw-call QPC.
    float hz=PresentationHz();if(IsSupportedPresentationRate(hz))g_cleanupHz=hz;
    DWORD now=GetTickCount(),ms=now-g_cleanupLogTick;if(ms<2000)return;g_cleanupLogTick=now;
    CleanupPanSample s{};if(TryAcquireSRWLockExclusive(&g_cleanupPanSampleLock)){s=g_cleanupPanSample;ReleaseSRWLockExclusive(&g_cleanupPanSampleLock);}
    LONG cleanupPanCalls=InterlockedExchange(&g_cleanupPanCalls,0),cleanupDragCalls=InterlockedExchange(&g_cleanupDragCalls,0);LONG sampleValid=InterlockedExchange(&g_cleanupPanSampleValid,0);
    if((g_cleanupPan || g_zoomPan || g_cleanupCursor)&& (cleanupPanCalls||cleanupDragCalls||InterlockedCompareExchange(&g_cleanupCursorCalls,0,0)))Log("CLEANUP windowMs=%lu clientHz=%.3f totalPanCalls=%ld dragPanCalls=%ld rawPan=(%.5f,%.5f) correctedPan=(%.5f,%.5f) sampleHz=%.3f zoomPanHeight=%.3f zoomPanScale=%.4f cursorCalls=%ld wrappedIndices=%ld sampleValid=%ld",ms,g_cleanupHz,cleanupPanCalls,cleanupDragCalls,sampleValid?s.rawX:0.0f,sampleValid?s.rawY:0.0f,sampleValid?s.x:0.0f,sampleValid?s.y:0.0f,sampleValid?s.hz:0.0f,sampleValid?s.cameraHeight:0.0f,sampleValid?s.zoomScale:1.0f,InterlockedExchange(&g_cleanupCursorCalls,0),InterlockedExchange(&g_cleanupCursorWrapped,0),sampleValid);
    if(InterlockedCompareExchange(&g_unitAlphaFix,0,0))Log("UNIT INTERPOLATION windowMs=%lu clientHz=%.3f calls=%ld pairResets=%ld alphaFallbacks=%ld monotonicClamps=%ld",ms,PresentationHz(),InterlockedExchange(&g_unitAlphaCalls,0),InterlockedExchange(&g_unitAlphaResets,0),InterlockedExchange(&g_unitAlphaFallbacks,0),InterlockedExchange(&g_unitAlphaClamps,0));
}
// One observation point, after the original drawable interpolation returns.
// Four receivers, up to four consecutive client samples per receiver/window;
// 128 detailed records total, plus aggregate-only summaries. No hot-path logging.
static void* g_jitterOriginal=nullptr;
static volatile LONG g_jitterEnabled=0,g_jitterCalls=0,g_jitterReadFailed=0,g_jitterWindow=0;
static volatile LONG g_jitterFinalMatches=0;
static DWORD g_jitterLogTick=0;
static uint32_t g_jitterDetailed=0;
static SRWLOCK g_jitterLock=SRWLOCK_INIT;
struct JitterUnlock {~JitterUnlock(){ReleaseSRWLockExclusive(&g_jitterLock);}};
struct JitterSample {
    uint32_t drawable,object,objectVtable,logical,client,snapshotStamp,phase,age;
    float alpha,effectiveAlpha,positionHistoryDeltaSquared,rotationHistoryDeltaSquared;
    float sim[3],simMatrix[3],previous[3],current[3],predicted[3],draw[3],renderMatrixPosition[3];
    float simRotation[9],previousRotation[9],currentRotation[9],drawRotation[9],simYaw,drawYaw;
    float finalDraw[3],finalMatrixPosition[3],postPositionDeltaSquared,postRotationDeltaSquared;
    uint8_t finalMatched;
    uint8_t flags[4],positionChanging,rotationChanging;
};
struct JitterSlot {uint32_t object=0,window=0,client=0,count=0;JitterSample samples[4]{};};
static JitterSlot g_jitterSlots[4];
static void* g_drawableUpdateOriginal=nullptr;
static uint8_t* g_drawableUpdateCave=nullptr;
static volatile LONG g_drawableFinalEnabled=0,g_drawableFinalCalls=0,g_drawableFinalSamples=0,g_drawableFinalPosChanged=0,g_drawableFinalRotChanged=0,g_drawableFinalWindow=0;
static uint32_t g_drawableFinalDetailed=0;
static DWORD g_drawableFinalLogTick=0;
static volatile LONG g_modelAnimationFix=0,g_modelAnimationCalls=0;
static float g_modelAnimationScale=0.5f;
static DWORD g_modelAnimationLogTick=0;
static uint8_t* g_modelAnimationCave=nullptr;
struct DrawableFinalSample {uint32_t drawable=0,object=0,client=0,logical=0,snapshotLogical=0;float pos[3]{},matrixPos[3]{},rotation[9]{};};
struct DrawableFinalSlot {uint32_t object=0,window=0,count=0;DrawableFinalSample sample[4]{};};
static DrawableFinalSlot g_drawableFinalSlots[4];
static void JitterCopy3(float* to,const uint8_t* from,size_t offset){memcpy(to,from+offset,12);}
static float UnitAlphaLastForDrawable(uint32_t drawable,float fallback) {
    if(!g_unitAlphaFix)return fallback;
    AcquireSRWLockShared(&g_unitAlphaLock);
    float value=fallback;size_t first=(drawable>>4)%kUnitAlphaCacheCount;
    for(size_t n=0;n<kUnitAlphaCacheCount;++n){const UnitAlphaCache& s=g_unitAlphaCache[(first+n)%kUnitAlphaCacheCount];
        if(s.drawable==drawable){value=s.clock.lastAlpha;break;}}
    ReleaseSRWLockShared(&g_unitAlphaLock);return value;
}
static void __cdecl JitterObserve(uint32_t* r,uint8_t*){
    if(!g_jitterEnabled)return;
    InterlockedIncrement(&g_jitterCalls);
    uint32_t drawable=r[9]; // saved entry receiver, above PUSHFD/PUSHAD.
    if(!TryAcquireSRWLockExclusive(&g_jitterLock))return;
    JitterUnlock unlock;
    uint32_t object=DualRead32(drawable+0x138);if(!object)return;
    uint32_t window=InterlockedCompareExchange(&g_jitterWindow,0,0);
    JitterSlot* slot=nullptr;bool available=false;
    for(auto& s:g_jitterSlots){if(s.object==object)slot=&s;if(!s.object || s.window+2<window)available=true;}
    if((slot && slot->window==window && slot->count==4) || (!slot && !available) || g_jitterDetailed>=128)return;
    uint8_t d[0x140];if(!ReadBytesSafe(reinterpret_cast<uint8_t*>(drawable),d,sizeof(d))){InterlockedIncrement(&g_jitterReadFailed);return;}
    uint8_t o[0x238];if(!ReadBytesSafe(reinterpret_cast<uint8_t*>(object),o,sizeof(o))){InterlockedIncrement(&g_jitterReadFailed);return;}
    float movement=0,turning=0;
    for(int i=0;i<3;++i){float previous,current;memcpy(&previous,d+0xD0+i*4,4);memcpy(&current,d+0xDC+i*4,4);float delta=current-previous;movement+=delta*delta;}
    for(int row=0;row<3;++row)for(int col=0;col<3;++col){float previous,current;memcpy(&previous,d+0x64+row*16+col*4,4);memcpy(&current,d+0x94+row*16+col*4,4);float delta=current-previous;turning+=delta*delta;}
    const bool positionChanging=std::isfinite(movement) && movement>=0.000004f;
    const bool rotationChanging=std::isfinite(turning) && turning>=0.000004f;
    if(!positionChanging && !rotationChanging)return;
    if(!slot)for(auto& s:g_jitterSlots)if(!s.object || s.window+2<window){s={};s.object=object;slot=&s;break;}
    if(!slot || g_jitterDetailed>=128)return;
    uint32_t cowner=DualRead32(reinterpret_cast<uintptr_t>(VA(0xCE4C10))),client=cowner?DualRead32(cowner+0x48):0;
    if(slot->window!=window){slot->window=window;slot->count=0;slot->client=UINT32_MAX;}
    if(slot->client==client || slot->count==4)return;
    JitterSample s{};s.drawable=drawable;s.object=object;s.objectVtable=DualRead32(object);s.positionHistoryDeltaSquared=movement;s.rotationHistoryDeltaSquared=turning;s.positionChanging=positionChanging;s.rotationChanging=rotationChanging;
    uint32_t logic=DualRead32(reinterpret_cast<uintptr_t>(VA(0xCE21A4))),engine=DualRead32(reinterpret_cast<uintptr_t>(VA(0xCEC43C)));
    s.logical=logic?DualRead32(logic+0x50):0;s.client=client;
    memcpy(&s.snapshotStamp,o+0x218,4);uint32_t stamp;memcpy(&stamp,d+0x130,4);s.age=client-stamp;
    s.phase=engine?DualRead32(engine+0x58):0;
    uint32_t bits=engine?DualRead32(engine+0x60):0;memcpy(&s.alpha,&bits,4);s.effectiveAlpha=UnitAlphaLastForDrawable(drawable,s.alpha);
    JitterCopy3(s.sim,o,0x38);JitterCopy3(s.previous,d,0xD0);JitterCopy3(s.current,d,0xDC);
    JitterCopy3(s.predicted,d,0xE8);JitterCopy3(s.draw,d,0x124);
    for(int row=0;row<3;++row){memcpy(&s.simMatrix[row],o+0x14+row*16,4);memcpy(&s.renderMatrixPosition[row],d+0x100+row*16,4);for(int col=0;col<3;++col){int index=row*3+col;memcpy(&s.simRotation[index],o+8+row*16+col*4,4);memcpy(&s.previousRotation[index],d+0x64+row*16+col*4,4);memcpy(&s.currentRotation[index],d+0x94+row*16+col*4,4);memcpy(&s.drawRotation[index],d+0xF4+row*16+col*4,4);}}
    s.simYaw=static_cast<float>(atan2(s.simRotation[3],s.simRotation[0]));
    s.drawYaw=static_cast<float>(atan2(s.drawRotation[3],s.drawRotation[0]));
    memcpy(s.flags,d+0x13C,4);slot->samples[slot->count++]=s;slot->client=client;
}
static void __cdecl DrawableUpdateFinalObserve(uint32_t* r){
    InterlockedIncrement(&g_drawableFinalCalls);if(!g_drawableFinalEnabled)return;
    uint32_t drawable=DualRead32(r[3]+4);if(!drawable)return;
    uint32_t cowner=DualRead32(reinterpret_cast<uintptr_t>(VA(0xCE4C10))),client=cowner?DualRead32(cowner+0x48):0;
    if(!TryAcquireSRWLockExclusive(&g_jitterLock))return;JitterUnlock unlock;
    JitterSample* paired=nullptr;
    for(auto& js:g_jitterSlots)for(uint32_t i=0;i<js.count;++i){JitterSample& q=js.samples[i];if(q.drawable==drawable&&q.client==client&&!q.finalMatched){paired=&q;break;}}
    if(!paired)return; // Only read full transforms for the four tracked receivers.
    uint8_t d[0x140];if(!ReadBytesSafe(reinterpret_cast<uint8_t*>(drawable),d,sizeof(d)))return;
    uint32_t object=paired->object;if(!object)return;
    uint32_t window=InterlockedCompareExchange(&g_drawableFinalWindow,0,0);DrawableFinalSlot* slot=nullptr;
    for(auto& s:g_drawableFinalSlots)if(s.object==object)slot=&s;
    if(!slot)for(auto& s:g_drawableFinalSlots)if(!s.object || s.window+2<window){s={};s.object=object;slot=&s;break;}
    if(!slot)return;if(slot->window!=window){slot->window=window;slot->count=0;}
    if(slot->count>=4 || g_drawableFinalDetailed+g_drawableFinalSamples>=128)return;
    DrawableFinalSample s{};s.drawable=drawable;s.object=object;s.client=client;
    uint32_t logic=DualRead32(reinterpret_cast<uintptr_t>(VA(0xCE21A4)));s.logical=logic?DualRead32(logic+0x50):0;s.snapshotLogical=DualRead32(object+0x218);
    for(int k=0;k<3;++k){memcpy(&s.pos[k],d+0x124+k*4,4);memcpy(&s.matrixPos[k],d+0x100+k*16,4);}
    for(int row=0;row<3;++row)for(int col=0;col<3;++col)memcpy(&s.rotation[row*3+col],d+0xF4+row*16+col*4,4);
    slot->sample[slot->count++]=s;InterlockedIncrement(&g_drawableFinalSamples);
    // A difference here identifies a downstream drawable/module write.
    float pd=0,rd=0;for(int k=0;k<3;++k){float dx=s.pos[k]-paired->draw[k];pd+=dx*dx;}
    for(int k=0;k<9;++k){float dx=s.rotation[k]-paired->drawRotation[k];rd+=dx*dx;}
    if(pd>1.0e-8f)InterlockedIncrement(&g_drawableFinalPosChanged);if(rd>1.0e-8f)InterlockedIncrement(&g_drawableFinalRotChanged);
    paired->finalMatched=1;memcpy(paired->finalDraw,s.pos,sizeof(s.pos));memcpy(paired->finalMatrixPosition,s.matrixPos,sizeof(s.matrixPos));paired->postPositionDeltaSquared=pd;paired->postRotationDeltaSquared=rd;InterlockedIncrement(&g_jitterFinalMatches);
}
__declspec(naked) static void JitterThunk(){__asm{
    push ecx
    call dword ptr [g_jitterOriginal]
    pushfd
    pushad
    mov ebx,esp
    sub esp,210h
    and esp,0FFFFFFF0h
    fxsave [esp]
    fninit
    cld
    push esp
    push ebx
    call JitterObserve
    add esp,8
    fxrstor [esp]
    mov esp,ebx
    popad
    popfd
    lea esp,[esp+4]
    ret
}}
__declspec(naked) static void DrawableUpdateFinalThunk(){__asm{
    push ecx
    push dword ptr [esp+8]
    call dword ptr [g_drawableUpdateOriginal]
    pushfd
    pushad
    mov ebx,esp
    sub esp,210h
    and esp,0FFFFFFF0h
    fxsave [esp]
    fninit
    cld
    push ebx
    mov eax,offset DrawableUpdateFinalObserve
    call eax
    add esp,4
    fxrstor [esp]
    mov esp,ebx
    popad
    popfd
    lea esp,[esp+4]
    ret 4
}}
static bool InstallDrawableUpdateFinalProbe(){
    if(!g_dualInstalled || !g_dualMutate || !g_pcEnabled || g_addr.gameLogicUpdateFunc!=0x00521E90)return false;
    if(!PresentationSignature(kCleanupDrawableReturn.address,kCleanupDrawableReturn.original,kCleanupDrawableReturn.size))return false;
    auto* cave=static_cast<uint8_t*>(VirtualAlloc(nullptr,64,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));if(!cave)return false;
    memcpy(cave,kCleanupDrawableReturn.original,kCleanupDrawableReturn.size);cave[8]=0xE9;
    *reinterpret_cast<int32_t*>(cave+9)=static_cast<int32_t>(VA(kCleanupDrawableReturn.address+kCleanupDrawableReturn.size)-(cave+13));
    DWORD old=0;bool ok=VirtualProtect(cave,64,PAGE_EXECUTE_READ,&old)!=0 && FlushInstructionCache(GetCurrentProcess(),cave,64)!=0;
    HANDLE peers[128];size_t count=0;if(ok)ok=CleanupFreeze(peers,&count,false,false,false,false,true);
    bool attempted=false,restored=true;
    if(ok){ok=BytesEqual(VA(kCleanupDrawableReturn.address),kCleanupDrawableReturn.original,kCleanupDrawableReturn.size);if(ok){
        uint8_t patch[8]={0xE9,0,0,0,0,0x90,0x90,0x90};*reinterpret_cast<int32_t*>(patch+1)=static_cast<int32_t>(reinterpret_cast<uint8_t*>(&DrawableUpdateFinalThunk)-(VA(kCleanupDrawableReturn.address)+5));
        attempted=true;ok=DualSilentWrite(VA(kCleanupDrawableReturn.address),patch,sizeof(patch));
    }}
    if(!ok && attempted)restored=DualSilentWrite(VA(kCleanupDrawableReturn.address),kCleanupDrawableReturn.original,kCleanupDrawableReturn.size);
    if(ok){g_drawableUpdateOriginal=cave;g_drawableUpdateCave=cave;g_drawableFinalLogTick=GetTickCount();InterlockedExchange(&g_drawableFinalEnabled,1);}
    DualResumePeers(peers,count);if(!ok && restored)VirtualFree(cave,0,MEM_RELEASE);
    Log("UNIT TRANSFORM FINAL-STAGE PROBE %s site=00564670 signature=%s rollback=%s; observation after complete drawable/module/animation update",ok?"INSTALLED":"FAILED",ok?"MATCH":"MISMATCH",restored?"complete":"INCOMPLETE; cave retained");return ok;
}
static void LogDrawableUpdateFinalProbeIfDue(){
    if(!g_drawableFinalEnabled)return;DWORD now=GetTickCount(),ms=now-g_drawableFinalLogTick;if(ms<2000)return;g_drawableFinalLogTick=now;
    if(!TryAcquireSRWLockExclusive(&g_jitterLock))return;JitterUnlock unlock;
    Log("UNIT TRANSFORM FINAL windowMs=%lu updateCalls=%ld samples=%ld matchedInput=%ld postPositionChanged=%ld postRotationChanged=%ld cap=%u",ms,InterlockedExchange(&g_drawableFinalCalls,0),InterlockedExchange(&g_drawableFinalSamples,0),InterlockedExchange(&g_jitterFinalMatches,0),InterlockedExchange(&g_drawableFinalPosChanged,0),InterlockedExchange(&g_drawableFinalRotChanged,0),g_drawableFinalDetailed);
    for(const auto& slot:g_drawableFinalSlots)if(slot.window==static_cast<uint32_t>(InterlockedCompareExchange(&g_drawableFinalWindow,0,0)))for(uint32_t i=0;i<slot.count && g_drawableFinalDetailed<128;++i){const auto& s=slot.sample[i];++g_drawableFinalDetailed;
        Log("UNIT TRANSFORM FINAL sample=%u drawable=%08X object=%08X C=%u L=%u snapshotL=%u final=(%.5g,%.5g,%.5g) matrix=(%.5g,%.5g,%.5g) rotation=[%.4g,%.4g,%.4g;%.4g,%.4g,%.4g;%.4g,%.4g,%.4g]",g_drawableFinalDetailed,s.drawable,s.object,s.client,s.logical,s.snapshotLogical,s.pos[0],s.pos[1],s.pos[2],s.matrixPos[0],s.matrixPos[1],s.matrixPos[2],s.rotation[0],s.rotation[1],s.rotation[2],s.rotation[3],s.rotation[4],s.rotation[5],s.rotation[6],s.rotation[7],s.rotation[8]);}
    InterlockedIncrement(&g_drawableFinalWindow);
}
static bool InstallModelAnimationRateFix(){
    if(!g_dualInstalled || !g_dualMutate || !g_pcEnabled || g_addr.gameLogicUpdateFunc!=0x00521E90)return false;
    if(!PresentationSignature(kCleanupModelAnimation.address,kCleanupModelAnimation.original,kCleanupModelAnimation.size)){
        Log("MODEL ANIMATION RATE FIX REFUSED site=00937D72 expected=F3 0F 11 4C 24 10 signature=MISMATCH");return false;
    }
    auto* cave=static_cast<uint8_t*>(VirtualAlloc(nullptr,96,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));if(!cave)return false;
    uint8_t* p=cave;memcpy(p,kCleanupModelAnimation.original,kCleanupModelAnimation.size);p+=kCleanupModelAnimation.size;
    // 00937D6E stores the progress delta at entry ESP+0x14.
    // After reserving 16 bytes the delta is at ESP+0x24.
    // 00937D8E adds that delta. XMM1 holds the track limit.
    const uint8_t pre[]={0x8D,0x64,0x24,0xF0,0x0F,0x11,0x1C,0x24,0xF3,0x0F,0x10,0x5C,0x24,0x24,0xF3,0x0F,0x59,0x1D};memcpy(p,pre,sizeof(pre));p+=sizeof(pre);
    *reinterpret_cast<uint32_t*>(p)=reinterpret_cast<uint32_t>(&g_modelAnimationScale);p+=4;
    const uint8_t post[]={0xF3,0x0F,0x11,0x5C,0x24,0x24,0x0F,0x10,0x1C,0x24,0x8D,0x64,0x24,0x10,0x9C,0xF0,0xFF,0x05};memcpy(p,post,sizeof(post));p+=sizeof(post);
    *reinterpret_cast<uint32_t*>(p)=reinterpret_cast<uint32_t>(&g_modelAnimationCalls);p+=4;*p++=0x9D;*p++=0xE9;*reinterpret_cast<int32_t*>(p)=static_cast<int32_t>(VA(kCleanupModelAnimation.address+kCleanupModelAnimation.size)-(p+4));p+=4;
    DWORD old=0;bool ok=VirtualProtect(cave,96,PAGE_EXECUTE_READ,&old)!=0 && FlushInstructionCache(GetCurrentProcess(),cave,96)!=0;
    HANDLE peers[128];size_t count=0;if(ok)ok=CleanupFreeze(peers,&count,false,false,false,false,false,true);
    bool attempted=false,restored=true;
    if(ok){ok=BytesEqual(VA(kCleanupModelAnimation.address),kCleanupModelAnimation.original,kCleanupModelAnimation.size);if(ok){
        uint8_t patch[6]={0xE9,0,0,0,0,0x90};*reinterpret_cast<int32_t*>(patch+1)=static_cast<int32_t>(cave-(VA(kCleanupModelAnimation.address)+5));attempted=true;ok=DualSilentWrite(VA(kCleanupModelAnimation.address),patch,sizeof(patch));
    }}
    if(!ok&&attempted)restored=DualSilentWrite(VA(kCleanupModelAnimation.address),kCleanupModelAnimation.original,kCleanupModelAnimation.size);
    if(ok){g_modelAnimationCave=cave;g_modelAnimationScale=ModelAnimationRateScale(PresentationHz());g_modelAnimationLogTick=GetTickCount();InterlockedExchange(&g_modelAnimationFix,1);}
    DualResumePeers(peers,count);if(!ok&&restored)VirtualFree(cave,0,MEM_RELEASE);
    Log("MODEL ANIMATION RATE FIX INSTALL %s site=00937D72 signature=%s scale=%.6f rollback=%s; ordinary drawable animation step only; mode7 unpack helper untouched",ok?"SUCCESS":"FAILED",ok?"MATCH":"MISMATCH",g_modelAnimationScale,restored?"complete":"INCOMPLETE; cave retained");return ok;
}
static void LogModelAnimationRateFixIfDue(){
    if(!g_modelAnimationFix)return;DWORD now=GetTickCount(),ms=now-g_modelAnimationLogTick;if(ms<2000)return;g_modelAnimationLogTick=now;
    float hz=PresentationHz();if(IsSupportedPresentationRate(hz))g_modelAnimationScale=ModelAnimationRateScale(hz);
    Log("MODEL ANIMATION RATE windowMs=%lu clientHz=%.3f scale=%.6f calls=%ld target=00937D72 mode7=UNCHANGED",ms,hz,g_modelAnimationScale,InterlockedExchange(&g_modelAnimationCalls,0));
}
static bool InstallJitterProbe(){
    if(!g_dualInstalled || !g_dualMutate || !g_pcEnabled || g_addr.gameLogicUpdateFunc!=0x00521E90)return false;
    if(!PresentationSignature(kCleanupJitter.address,kCleanupJitter.original,kCleanupJitter.size))return false;
    auto* cave=static_cast<uint8_t*>(VirtualAlloc(nullptr,32,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));if(!cave)return false;
    memcpy(cave,kCleanupJitter.original,7);cave[7]=0xE9;*reinterpret_cast<int32_t*>(cave+8)=static_cast<int32_t>(VA(kCleanupJitter.address+7)-(cave+12));
    DWORD old=0;bool ok=VirtualProtect(cave,32,PAGE_EXECUTE_READ,&old)!=0 && FlushInstructionCache(GetCurrentProcess(),cave,32)!=0;
    HANDLE peers[128];size_t count=0;if(ok)ok=CleanupFreeze(peers,&count,false,false,true);
    g_jitterOriginal=cave;bool attempted=false,restored=true;
    if(ok){ok=BytesEqual(VA(kCleanupJitter.address),kCleanupJitter.original,7);if(ok){
        uint8_t patch[7]={0xE9,0,0,0,0,0x90,0x90};*reinterpret_cast<int32_t*>(patch+1)=static_cast<int32_t>(reinterpret_cast<uint8_t*>(&JitterThunk)-(VA(kCleanupJitter.address)+5));
        attempted=true;ok=DualSilentWrite(VA(kCleanupJitter.address),patch,7);
    }}
    if(!ok && attempted)restored=DualSilentWrite(VA(kCleanupJitter.address),kCleanupJitter.original,7);
    if(ok){g_jitterEnabled=1;g_jitterLogTick=GetTickCount();}
    DualResumePeers(peers,count);if(!ok && restored){VirtualFree(cave,0,MEM_RELEASE);g_jitterOriginal=nullptr;}
    Log("UNIT JITTER PROBE %s @00558EC0 after original; 4 receivers,4 consecutive clients/2sec,128 detail maximum; NO interpolation writes",ok?"INSTALLED":"FAILED");return ok;
}
static void LogJitterProbeIfDue(){
    if(!g_jitterEnabled)return;DWORD now=GetTickCount(),ms=now-g_jitterLogTick;if(ms<2000)return;g_jitterLogTick=now;
    if(!TryAcquireSRWLockExclusive(&g_jitterLock))return;
    JitterUnlock unlock;
    LONG window=InterlockedCompareExchange(&g_jitterWindow,0,0);
    Log("UNIT JITTER windowMs=%lu calls=%ld readFailures=%ld detailed=%u/128 eligible=translation-or-rotation-only; alpha and transforms unchanged",ms,InterlockedExchange(&g_jitterCalls,0),InterlockedExchange(&g_jitterReadFailed,0),g_jitterDetailed);
    for(const auto& slot:g_jitterSlots)if(slot.window==static_cast<uint32_t>(window))for(uint32_t i=0;i<slot.count && g_jitterDetailed<128;++i){
        JitterSample s=slot.samples[i];++g_jitterDetailed;
        Log("UNIT JITTER sample=%u drawable=%08X object=%08X vtable=%08X L=%u C=%u snapshotL=%u phase=%u alpha=%.6f usedAlpha=%.6f ageC=%u flags=%02X%02X%02X%02X posDelta2=%.8g rotDelta2=%.8g positionChanging=%u rotationChanging=%u sim=(%.4g,%.4g,%.4g) simPosM=(%.4g,%.4g,%.4g) previous=(%.4g,%.4g,%.4g) current=(%.4g,%.4g,%.4g) predicted=(%.4g,%.4g,%.4g) draw=(%.4g,%.4g,%.4g) renderM=(%.4g,%.4g,%.4g) simYaw=%.6g drawYaw=%.6g simRot=[%.4g,%.4g,%.4g;%.4g,%.4g,%.4g;%.4g,%.4g,%.4g] prevRot=[%.4g,%.4g,%.4g;%.4g,%.4g,%.4g;%.4g,%.4g,%.4g] currRot=[%.4g,%.4g,%.4g;%.4g,%.4g,%.4g;%.4g,%.4g,%.4g] drawRot=[%.4g,%.4g,%.4g;%.4g,%.4g,%.4g;%.4g,%.4g,%.4g]",g_jitterDetailed,s.drawable,s.object,s.objectVtable,s.logical,s.client,s.snapshotStamp,s.phase,s.alpha,s.effectiveAlpha,s.age,s.flags[0],s.flags[1],s.flags[2],s.flags[3],s.positionHistoryDeltaSquared,s.rotationHistoryDeltaSquared,static_cast<uint32_t>(s.positionChanging),static_cast<uint32_t>(s.rotationChanging),s.sim[0],s.sim[1],s.sim[2],s.simMatrix[0],s.simMatrix[1],s.simMatrix[2],s.previous[0],s.previous[1],s.previous[2],s.current[0],s.current[1],s.current[2],s.predicted[0],s.predicted[1],s.predicted[2],s.draw[0],s.draw[1],s.draw[2],s.renderMatrixPosition[0],s.renderMatrixPosition[1],s.renderMatrixPosition[2],s.simYaw,s.drawYaw,s.simRotation[0],s.simRotation[1],s.simRotation[2],s.simRotation[3],s.simRotation[4],s.simRotation[5],s.simRotation[6],s.simRotation[7],s.simRotation[8],s.previousRotation[0],s.previousRotation[1],s.previousRotation[2],s.previousRotation[3],s.previousRotation[4],s.previousRotation[5],s.previousRotation[6],s.previousRotation[7],s.previousRotation[8],s.currentRotation[0],s.currentRotation[1],s.currentRotation[2],s.currentRotation[3],s.currentRotation[4],s.currentRotation[5],s.currentRotation[6],s.currentRotation[7],s.currentRotation[8],s.drawRotation[0],s.drawRotation[1],s.drawRotation[2],s.drawRotation[3],s.drawRotation[4],s.drawRotation[5],s.drawRotation[6],s.drawRotation[7],s.drawRotation[8]);
        if(g_drawableFinalEnabled)Log("UNIT TRANSFORM COMPARE drawable=%08X object=%08X C=%u L=%u matched=%u interpolated=(%.5g,%.5g,%.5g) final=(%.5g,%.5g,%.5g) postDelta2=(%.8g,%.8g)",s.drawable,s.object,s.client,s.logical,s.finalMatched,s.draw[0],s.draw[1],s.draw[2],s.finalDraw[0],s.finalDraw[1],s.finalDraw[2],s.postPositionDeltaSquared,s.postRotationDeltaSquared);
    }
    InterlockedIncrement(&g_jitterWindow);
}

// Logical snapshots have no client timestamp. Pair identity therefore comes
// only from the actual previous/current position and orientation endpoints.
// In particular, the logical stamp is deliberately excluded: it can advance
// while the same endpoint pair is still being presented.
static bool UnitAlphaReadEndpointPair(uint32_t drawable,uint8_t tuple[kUnitAlphaPairBytes]) {
    size_t at=0;
    if(!ReadBytesSafe(reinterpret_cast<uint8_t*>(drawable+0xD0),tuple+at,12))return false;at+=12;
    if(!ReadBytesSafe(reinterpret_cast<uint8_t*>(drawable+0xDC),tuple+at,12))return false;at+=12;
    for(uint32_t row=0;row<3;++row){
        if(!ReadBytesSafe(reinterpret_cast<uint8_t*>(drawable+0x64+row*16),tuple+at,12))return false;at+=12;
    }
    for(uint32_t row=0;row<3;++row){
        if(!ReadBytesSafe(reinterpret_cast<uint8_t*>(drawable+0x94+row*16),tuple+at,12))return false;at+=12;
    }
    return at==kUnitAlphaPairBytes;
}
static float UnitAlphaForDrawable(uint32_t drawable) {
    uint32_t engine=DualRead32(reinterpret_cast<uintptr_t>(VA(0x00CEC43C)));
    uint32_t originalBits=engine?DualRead32(engine+0x60):0x3F800000u;float original;memcpy(&original,&originalBits,4);
    InterlockedIncrement(&g_unitAlphaCalls);
    if(!g_unitAlphaFix || !g_dualMutate || !g_pcEnabled || !drawable) {
        InterlockedIncrement(&g_unitAlphaFallbacks);return original;
    }
    float hz=PresentationHz();
    uint32_t cowner=DualRead32(reinterpret_cast<uintptr_t>(VA(0x00CE4C10)));
    uint32_t client=cowner?DualRead32(cowner+0x48):0;
    uint32_t object=DualRead32(drawable+0x138);
    if(!IsSupportedPresentationRate(hz) || !client || !object) {
        InterlockedIncrement(&g_unitAlphaFallbacks);return original;
    }
    uint8_t endpointPair[kUnitAlphaPairBytes];
    if(!UnitAlphaReadEndpointPair(drawable,endpointPair)) {InterlockedIncrement(&g_unitAlphaFallbacks);return original;}
    AcquireSRWLockExclusive(&g_unitAlphaLock);
    struct Unlock {~Unlock(){ReleaseSRWLockExclusive(&g_unitAlphaLock);}} unlock;
    size_t first=(drawable>>4)%kUnitAlphaCacheCount,chosen=first,empty=kUnitAlphaCacheCount;
    for(size_t n=0;n<kUnitAlphaCacheCount;++n){size_t i=(first+n)%kUnitAlphaCacheCount;
        if(g_unitAlphaCache[i].drawable==drawable){chosen=i;break;}
        if(!g_unitAlphaCache[i].drawable && empty==kUnitAlphaCacheCount)empty=i;
    }
    if(g_unitAlphaCache[chosen].drawable!=drawable && empty!=kUnitAlphaCacheCount)chosen=empty;
    UnitAlphaCache& slot=g_unitAlphaCache[chosen];
    if(slot.drawable!=drawable){slot=UnitAlphaCache{};slot.drawable=drawable;}
    UnitAlphaStepResult step=UnitAlphaStep(slot.clock,endpointPair,client,hz,15.0f);
    if(step.reset)InterlockedIncrement(&g_unitAlphaResets);
    if(step.clamped)InterlockedIncrement(&g_unitAlphaClamps);
    return step.alpha;
}
static bool InstallUnitAlphaFix() {
    bool signatureOk=PresentationSignature(kCleanupUnitAlpha.address,kCleanupUnitAlpha.original,kCleanupUnitAlpha.size);
    if(!g_dualInstalled || !g_dualMutate || !g_pcEnabled || !IsRa3FastClientPreset(g_selectedFpsPreset) ||
       g_addr.gameLogicUpdateFunc!=0x00521E90 || !signatureOk) {
        Log("UNIT INTERPOLATION FIX REFUSED: requires RA3 1.13 dualclock15 experiment, 60/120 fast preset, and exact alpha-load signature");return false;
    }
    auto* cave=static_cast<uint8_t*>(VirtualAlloc(nullptr,128,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));if(!cave)return false;
    uint8_t* p=cave;
    const uint8_t pre[]={0x9C,0x60,0x8B,0xDC,0x81,0xEC,0x30,0x02,0,0,0x83,0xE4,0xF0,
        0x0F,0xAE,0x04,0x24,0xDB,0xE3,0xFC,0xFF,0x73,0x04,0xB8};
    memcpy(p,pre,sizeof(pre));p+=sizeof(pre);*reinterpret_cast<uint32_t*>(p)=reinterpret_cast<uint32_t>(&UnitAlphaForDrawable);p+=4;
    const uint8_t mid[]={0xFF,0xD0,0x83,0xC4,0x04,0xD9,0x9C,0x24,0x20,0x02,0,0,0x0F,0xAE,0x0C,0x24,
        0xD9,0x84,0x24,0x20,0x02,0,0,0x8B,0xE3,0x61,0x9D,0x8B,0x15,0x3C,0xC4,0xCE,0};
    memcpy(p,mid,sizeof(mid));p+=sizeof(mid);*p++=0xE9;*reinterpret_cast<int32_t*>(p)=static_cast<int32_t>(VA(kCleanupUnitAlpha.address+kCleanupUnitAlpha.size)-(p+4));p+=4;
    DWORD old=0;bool ok=VirtualProtect(cave,128,PAGE_EXECUTE_READ,&old)!=0 && FlushInstructionCache(GetCurrentProcess(),cave,128)!=0;
    HANDLE peers[128];size_t count=0;if(ok)ok=CleanupFreeze(peers,&count,false,false,false,true);
    bool attempted=false,restored=true;
    if(ok){ok=BytesEqual(VA(kCleanupUnitAlpha.address),kCleanupUnitAlpha.original,kCleanupUnitAlpha.size);if(ok){
        uint8_t patch[9];memset(patch,0x90,sizeof(patch));patch[0]=0xE9;*reinterpret_cast<int32_t*>(patch+1)=static_cast<int32_t>(cave-(VA(kCleanupUnitAlpha.address)+5));
        attempted=true;ok=DualSilentWrite(VA(kCleanupUnitAlpha.address),patch,sizeof(patch));
    }}
    if(!ok && attempted)restored=DualSilentWrite(VA(kCleanupUnitAlpha.address),kCleanupUnitAlpha.original,kCleanupUnitAlpha.size);
    if(ok){g_unitAlphaCave=cave;InterlockedExchange(&g_unitAlphaFix,1);}else if(restored)VirtualFree(cave,0,MEM_RELEASE);
    DualResumePeers(peers,count);
    Log("UNIT INTERPOLATION INSTALL %s site=00558FBF signature=%s rollback=%s cave=%p; per-drawable client-frame fraction replaces global phase fraction only here",ok?"SUCCESS":"FAILED",signatureOk?"MATCH":"MISMATCH",restored?"complete":"INCOMPLETE; cave retained",ok?cave:nullptr);
    return ok;
}

