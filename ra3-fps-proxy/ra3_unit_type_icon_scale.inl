// RA3 1.13 zoom-dependent replacement of two verified texture crops.
#include "ra3_unit_type_icon_scale_math.h"
#include <intrin.h>

static constexpr uintptr_t VA_RA3_CAMERA_TRANSFORM_BUILD = 0x00612600;
static constexpr size_t RA3_CAMERA_TRANSFORM_HOOK_LENGTH = 14;
static constexpr uintptr_t VA_RA3_CAMERA_SETTINGS_DEFAULTS_ICON = 0x00CEA820;
static constexpr size_t RA3_CAMERA_SETTINGS_MAX_HEIGHT_OFFSET_ICON = 0x8;

static LONG g_ra3UnitTypeIconScaleActive = 0;
static LONG g_ra3UnitTypeIconScaleLogCount = 0;
static LONG g_ra3UnitTypeIconProbeLogCount = 0;
static LONG g_ra3UnitTypeIconScaleEverBelowOne = 0;
static LONG g_ra3UnitTypeIconLastHeightBits = 0;
static LONG g_ra3UnitTypeIconLastScaleBits = 0;
static LONG g_ra3LiveCameraVerticalHeightBits = 0;
static LONG g_ra3UnitTypeIconRangeBits = 0;
static float g_ra3UnitTypeIconScaleAt2x = 0.70f;
static float g_ra3VanillaCameraMaxHeight = 0.0f;
static void* g_ra3CameraTransformOriginal = nullptr;

using Ra3CameraTransformFn = void (__stdcall*)(int*);
static LONG FloatToBits(float value) { LONG bits = 0; memcpy(&bits, &value, sizeof(bits)); return bits; }
static float BitsToFloat(LONG bits) { float value = 0.0f; memcpy(&value, &bits, sizeof(value)); return value; }

static bool GetRa3VanillaCameraMaxHeight(float* out) {
    if (!out) return false;
    uint32_t defaults = 0;
    float maximum = 0.0f;
    if (!ReadU32Safe(VA(VA_RA3_CAMERA_SETTINGS_DEFAULTS_ICON), &defaults) || !defaults ||
        !ReadF32Safe(reinterpret_cast<uint8_t*>(defaults + RA3_CAMERA_SETTINGS_MAX_HEIGHT_OFFSET_ICON),
                      &maximum) || !std::isfinite(maximum) || maximum <= 0.0f) {
        return false;
    }
    *out = maximum;
    return true;
}

static bool GetRa3LiveCameraVerticalHeight(float* out) {
    if (!out) return false;
    const float height = BitsToFloat(InterlockedCompareExchange(
        &g_ra3LiveCameraVerticalHeightBits, 0, 0));
    if (!std::isfinite(height) || height <= 0.0f || height > 1000000.0f) return false;
    *out = height;
    return true;
}

static void __stdcall Hook_Ra3CameraTransformBuild(int* state) {
    auto original = reinterpret_cast<Ra3CameraTransformFn>(g_ra3CameraTransformOriginal);
    if (!original) return;
    original(state);
    if (!state) return;

    // The exact 1.13 function writes [1] = |cameraPos - lookTarget| and
    // [2..4]/[5..7] = the two current world points used to build the view.
    // Their Z delta is the live vertical camera-to-target separation.
    float range = BitsToFloat(InterlockedCompareExchange(&g_ra3UnitTypeIconRangeBits, 0, 0));
    float height = BitsToFloat(InterlockedCompareExchange(&g_ra3LiveCameraVerticalHeightBits, 0, 0));
    __try {
        range = *reinterpret_cast<float*>(state + 1);
        height = std::fabs(*reinterpret_cast<float*>(state + 4) -
                           *reinterpret_cast<float*>(state + 7));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (!std::isfinite(range) || !std::isfinite(height) || range <= 0.0f ||
        height <= 0.0f || range > 1000000.0f || height > range + 1.0f) {
        return;
    }
    InterlockedExchange(&g_ra3UnitTypeIconRangeBits, FloatToBits(range));
    InterlockedExchange(&g_ra3LiveCameraVerticalHeightBits, FloatToBits(height));

    const bool iconScalingActive = InterlockedCompareExchange(&g_ra3UnitTypeIconScaleActive, 0, 0) != 0;
    const float scale = iconScalingActive ? ra3_unit_type_icon::ScaleForCameraHeight(
        height, g_ra3VanillaCameraMaxHeight, g_ra3UnitTypeIconScaleAt2x) : 1.0f;
    if (iconScalingActive && scale < 0.9999f) InterlockedExchange(&g_ra3UnitTypeIconScaleEverBelowOne, 1);
    const float previousHeight = BitsToFloat(InterlockedExchange(
        &g_ra3UnitTypeIconLastHeightBits, FloatToBits(height)));
    const float previousScale = BitsToFloat(InterlockedExchange(
        &g_ra3UnitTypeIconLastScaleBits, FloatToBits(scale)));
    LONG logIndex = InterlockedIncrement(&g_ra3UnitTypeIconProbeLogCount);
    const bool firstSample = logIndex == 1;
    const bool materiallyChanged = std::isfinite(previousHeight) && previousHeight > 0.0f &&
        (std::fabs(height - previousHeight) >= 20.0f || std::fabs(scale - previousScale) >= 0.01f);
    if (logIndex <= 12 && (firstSample || materiallyChanged)) {
        Log("RA3 camera sample #%ld: liveVerticalDelta=%.3f eyeTargetRange=%.3f vanillaMax=%.3f iconScalingActive=%d iconScale=%.3f everBelowOne=%ld",
            logIndex, height, range, g_ra3VanillaCameraMaxHeight, iconScalingActive ? 1 : 0, scale,
            InterlockedCompareExchange(&g_ra3UnitTypeIconScaleEverBelowOne, 0, 0));
    }
}

static void LogRa3UnitTypeIconScaleSummaryIfDue() {
    static DWORD lastLog = 0;
    static LONG logged = 0;
    if (!InterlockedCompareExchange(&g_ra3UnitTypeIconScaleActive, 0, 0) || logged >= 12) return;
    const DWORD now = GetTickCount();
    if (lastLog && now - lastLog < 2000) return;
    lastLog = now;
    const float height = BitsToFloat(InterlockedCompareExchange(&g_ra3LiveCameraVerticalHeightBits, 0, 0));
    const float range = BitsToFloat(InterlockedCompareExchange(&g_ra3UnitTypeIconRangeBits, 0, 0));
    const float scale = ra3_unit_type_icon::ScaleForCameraHeight(
        height, g_ra3VanillaCameraMaxHeight, g_ra3UnitTypeIconScaleAt2x);
    ++logged;
    Log("RA3 camera summary #%ld iconScaleActive=%ld cameraSampleCount=%ld liveVerticalDelta=%.3f eyeTargetRange=%.3f vanillaMax=%.3f iconScale=%.3f everBelowOne=%ld scaledAtlasBinds=%ld",
        logged, InterlockedCompareExchange(&g_ra3UnitTypeIconScaleActive, 0, 0),
        InterlockedCompareExchange(&g_ra3UnitTypeIconProbeLogCount, 0, 0), height, range,
        g_ra3VanillaCameraMaxHeight, scale,
        InterlockedCompareExchange(&g_ra3UnitTypeIconScaleEverBelowOne, 0, 0),
        InterlockedCompareExchange(&g_ra3UnitTypeIconScaleLogCount, 0, 0));
}

struct IconCrop {
    int side, x, y, width, height;
    uint32_t fingerprint;
    const char* name;
};
static constexpr IconCrop iconCrops[] = {
    {256,200,200,27,33,0x226ce604u,"backing-080"},
    {128,1,34,25,32,0xc43182c4u,"rifle-081"}
};
static const GUID iconCacheKey = {0x15651703,0x267b,0x4aff,{0xb0,0x60,0xa8,0x4a,0x80,0x14,0x38,0x93}};
struct IconIdentity { int layer; DWORD checkedAt; };
static int IdentifyIconCrop(IDirect3DTexture9* texture) {
    IconIdentity id{};
    DWORD bytes=sizeof(id);
    const DWORD now=GetTickCount();
    if (SUCCEEDED(texture->GetPrivateData(iconCacheKey,&id,&bytes)) &&
        (id.layer!=-1 || now-id.checkedAt<10000)) return id.layer;
    D3DSURFACE_DESC desc{};
    if (FAILED(texture->GetLevelDesc(0,&desc))) return -1;
    id={-2,now}; // Dimensions and format are immutable.
    for (int i=0;i<2;++i) {
        const auto& c=iconCrops[i];
        if (desc.Width!=c.side || desc.Height!=c.side || desc.Format!=D3DFMT_A8R8G8B8 ||
            desc.Pool!=D3DPOOL_MANAGED || texture->GetLevelCount()!=1 || desc.Usage!=0) continue;
        id.layer=-1;
        RECT crop={c.x,c.y,c.x+c.width,c.y+c.height};
        D3DLOCKED_RECT lock{};
        if (FAILED(texture->LockRect(0,&lock,&crop,D3DLOCK_READONLY))) break;
        uint32_t fingerprint=2166136261u;
        for (int y=0;y<c.height;++y) {
            auto* row=static_cast<const uint8_t*>(lock.pBits)+y*lock.Pitch;
            for (int j=0;j<c.width*4;++j) fingerprint=(fingerprint^row[j])*16777619u;
        }
        if (SUCCEEDED(texture->UnlockRect(0)) && fingerprint==c.fingerprint) id.layer=i;
        break;
    }
    texture->SetPrivateData(iconCacheKey,&id,sizeof(id),0);
    return id.layer;
}

// Box filter in premultiplied alpha, returning straight-alpha BGRA for RA3.
static void ResizeIconCrop(const D3DLOCKED_RECT& src,const D3DLOCKED_RECT& dst,
                           const IconCrop& c,int w,int h) {
    const int left=(c.width-w)/2, top=(c.height-h)/2;
    for (int y=0;y<c.height;++y) {
        auto* row=static_cast<uint8_t*>(dst.pBits)+(c.y+y)*dst.Pitch+c.x*4;
        memset(row,0,c.width*4);
    }
    for (int y=0;y<h;++y) for (int x=0;x<w;++x) {
        double x0=double(x)*c.width/w,x1=double(x+1)*c.width/w;
        double y0=double(y)*c.height/h,y1=double(y+1)*c.height/h;
        double alpha=0, rgb[3]{};
        for (int sy=int(y0);sy<int(ceil(y1));++sy) for (int sx=int(x0);sx<int(ceil(x1));++sx) {
            double area=(std::min(x1,double(sx+1))-std::max(x0,double(sx)))*
                        (std::min(y1,double(sy+1))-std::max(y0,double(sy)));
            auto* p=static_cast<const uint8_t*>(src.pBits)+(c.y+sy)*src.Pitch+(c.x+sx)*4;
            double a=p[3]*area;
            alpha+=a;
            for (int k=0;k<3;++k) rgb[k]+=a*p[k];
        }
        auto* out=static_cast<uint8_t*>(dst.pBits)+(c.y+top+y)*dst.Pitch+(c.x+left+x)*4;
        out[3]=uint8_t(lround(alpha/((x1-x0)*(y1-y0))));
        if (alpha>0) for (int k=0;k<3;++k) out[k]=uint8_t(lround(rgb[k]/alpha));
    }
}

static IDirect3DTexture9* IconAtlasVariant(IDirect3DDevice9* device,IDirect3DTexture9* texture,
                                           const IconCrop& c,int step) {
    GUID key=iconCacheKey;
    key.Data1+=1+step;
    IDirect3DTexture9* variant=nullptr;
    DWORD size=sizeof(variant);
    if (SUCCEEDED(texture->GetPrivateData(key,&variant,&size))) return variant;
    if (FAILED(device->CreateTexture(c.side,c.side,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&variant,nullptr))) return nullptr;
    D3DLOCKED_RECT src{},dst{};
    HRESULT hr=texture->LockRect(0,&src,nullptr,D3DLOCK_READONLY);
    if (SUCCEEDED(hr)) {
        hr=variant->LockRect(0,&dst,nullptr,0);
        if (SUCCEEDED(hr)) {
            for (int y=0;y<c.side;++y)
                memcpy(static_cast<uint8_t*>(dst.pBits)+y*dst.Pitch,
                       static_cast<const uint8_t*>(src.pBits)+y*src.Pitch,c.side*4);
            ResizeIconCrop(src,dst,c,(c.width*step+10)/20,(c.height*step+10)/20);
            hr=variant->UnlockRect(0);
        }
        if (FAILED(texture->UnlockRect(0))) hr=E_FAIL;
    }
    if (FAILED(hr) || FAILED(texture->SetPrivateData(key,variant,sizeof(IUnknown*),D3DSPD_IUNKNOWN))) {
        variant->Release();
        return nullptr;
    }
    return variant;
}

using IconSetTexture=HRESULT (STDMETHODCALLTYPE*)(IDirect3DDevice9*,DWORD,IDirect3DBaseTexture9*);
struct IconDeviceDispatch { void** table; IconSetTexture bind; };
static IconDeviceDispatch iconDevices[8]{};
static SRWLOCK iconDispatchLock=SRWLOCK_INIT;
// A distinct forwarder retains the correct downstream target even if another
// overlay subsequently copies the device table.
template<size_t Index>
static HRESULT STDMETHODCALLTYPE BindIconTexture(IDirect3DDevice9* device,DWORD stage,IDirect3DBaseTexture9* base) {
    auto original=iconDevices[Index].bind;
    float height=0;
    if (stage!=0 || !base || !GetRa3LiveCameraVerticalHeight(&height) ||
        base->GetType()!=D3DRTYPE_TEXTURE) return original(device,stage,base);
    const float scale=ra3_unit_type_icon::ScaleForCameraHeight(height,g_ra3VanillaCameraMaxHeight,g_ra3UnitTypeIconScaleAt2x);
    const int step=int(lround(scale*20));
    if (step>=20) return original(device,stage,base);
    static LONG observedSteps[20]{};
    if (!InterlockedCompareExchange(&observedSteps[step],1,0))
        Log("RA3 UnitTypeIcon extended zoom texture bind height=%.2f scale=%.2f",height,step/20.f);
    auto* texture=static_cast<IDirect3DTexture9*>(base);
    const int layer=IdentifyIconCrop(texture);
    if (layer<0 || layer>=2) return original(device,stage,base);
    const auto& c=iconCrops[layer];
    auto* variant=IconAtlasVariant(device,texture,c,step);
    if (!variant) return original(device,stage,base);
    HRESULT hr=original(device,stage,variant);
    variant->Release();
    if (FAILED(hr)) return original(device,stage,base);
    InterlockedIncrement(&g_ra3UnitTypeIconScaleLogCount);
    static LONG logged[2][20]{};
    if (InterlockedIncrement(&logged[layer][step])==1)
        Log("RA3 UnitTypeIcon atlas bound layer=%s height=%.2f scale=%.2f crop=%dx%d resized=%dx%d",
            c.name,height,step/20.f,c.width,c.height,(c.width*step+10)/20,(c.height*step+10)/20);
    return hr;
}
static void RecordRa3UnitTypeIconDevice(IDirect3DDevice9* device) {
    if (!device || !InterlockedCompareExchange(&g_ra3UnitTypeIconScaleActive,0,0)) return;
    void** table=*reinterpret_cast<void***>(device);
    AcquireSRWLockExclusive(&iconDispatchLock);
    static constexpr IconSetTexture hooks[]={BindIconTexture<0>,BindIconTexture<1>,BindIconTexture<2>,BindIconTexture<3>,
                                            BindIconTexture<4>,BindIconTexture<5>,BindIconTexture<6>,BindIconTexture<7>};
    static_assert(sizeof(hooks)/sizeof(*hooks)==sizeof(iconDevices)/sizeof(*iconDevices));
    for (size_t i=0;i<sizeof(hooks)/sizeof(*hooks);++i) {
        auto& entry=iconDevices[i];
        if (entry.table==table || table[65]==reinterpret_cast<void*>(hooks[i])) break;
        if (entry.table) continue;
        DWORD protection=0, ignored=0;
        if (VirtualProtect(table+65,sizeof(void*),PAGE_EXECUTE_READWRITE,&protection)) {
            void* expected=table[65];
            entry={table,reinterpret_cast<IconSetTexture>(expected)};
            void* prior=InterlockedCompareExchangePointer(&table[65],reinterpret_cast<void*>(hooks[i]),expected);
            if (prior!=expected) entry={};
            VirtualProtect(table+65,sizeof(void*),protection,&ignored);
            if (entry.table) Log("RA3 UnitTypeIcon atlas binding observer installed device=%p table=%p",device,table);
        }
        break;
    }
    ReleaseSRWLockExclusive(&iconDispatchLock);
}
static bool InstallRa3CameraHeightProbe() {
    if (g_ra3CameraTransformOriginal) return true;
    const uint8_t expected[RA3_CAMERA_TRANSFORM_HOOK_LENGTH] = {
        0x81,0xEC,0x90,0x00,0x00,0x00, 0x56, 0x8B,0xB4,0x24,0x98,0x00,0x00,0x00
    };
    uint8_t* site = VA(VA_RA3_CAMERA_TRANSFORM_BUILD);
    if (!site || !BytesEqual(site, expected, sizeof(expected))) {
        Log("RA3 UnitTypeIcon: camera-transform signature mismatch at %08X; scale disabled",
            static_cast<unsigned>(VA_RA3_CAMERA_TRANSFORM_BUILD));
        return false;
    }
    return CreateTrampoline(site, reinterpret_cast<void*>(&Hook_Ra3CameraTransformBuild),
        sizeof(expected), "RA3 1.13 live camera-height probe", &g_ra3CameraTransformOriginal);
}

static void ConfigureRa3UnitTypeIconScale() {
    if (InterlockedCompareExchange(&g_ra3UnitTypeIconScaleActive, 0, 0)) {

        return;
    }
    const bool requested = IniInt("ra3_unit_type_icon_zoom_scale", 0) != 0;
    g_ra3UnitTypeIconScaleAt2x = IniFloat("ra3_unit_type_icon_scale_at_2x", 0.70f);
    if (!std::isfinite(g_ra3UnitTypeIconScaleAt2x) || g_ra3UnitTypeIconScaleAt2x < 0.50f ||
        g_ra3UnitTypeIconScaleAt2x > 1.0f) {
        Log("RA3 UnitTypeIcon: invalid scale-at-2x %.3f; feature disabled",
            g_ra3UnitTypeIconScaleAt2x);
        g_ra3UnitTypeIconScaleAt2x = 0.70f;
        return;
    }
    if (!requested) {
        Log("RA3 UnitTypeIcon zoom scaling: inactive (default off)");
        return;
    }
    if (!g_ra3ExtendedZoomEnabled || g_ra3ZoomMaxMultiplier <= 1.0f ||
        !InterlockedCompareExchange(&g_ra3ZoomHookInstalled, 0, 0) ||
        g_addr.engineFamily != ENGINE_RA3 || !g_gameBase ||
        !g_gameProfileName || strcmp(g_gameProfileName, "RA3 1.13") != 0 ||
        g_addr.gameLogicUpdateFunc != 0x00521E90) {
        Log("RA3 UnitTypeIcon: requested but RA3 1.13 extended zoom prerequisites are not active; disabled");
        return;
    }
    if (!GetRa3VanillaCameraMaxHeight(&g_ra3VanillaCameraMaxHeight)) {
        Log("RA3 UnitTypeIcon: could not read vanilla camera maximum; scale disabled");
        return;
    }
    if (!InstallRa3CameraHeightProbe()) {
        Log("RA3 UnitTypeIcon: camera probe unavailable; atlas binding disabled");
        return;
    }
    InterlockedExchange(&g_ra3UnitTypeIconScaleActive, 1);
    Log("RA3 UnitTypeIcon: opt-in active; scale=1.0 through live vertical height %.1f, %.2f at 2x then distance falloff to 0.20 floor; atlas UVs/transparency retained",
        g_ra3VanillaCameraMaxHeight, g_ra3UnitTypeIconScaleAt2x);
}

