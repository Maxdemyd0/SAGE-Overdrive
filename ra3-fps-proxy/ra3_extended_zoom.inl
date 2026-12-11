// RA3 1.13-only camera range extensions. Maximum and minimum zoom are
// independent, optional parser-field overrides; both default to disabled.

#include "ra3_extended_zoom_math.h"
#include "ra3_visible_footprint_math.h"
#include "ra3_terrain_skirt_math.h"

static constexpr uintptr_t VA_RA3_CAMERA_MAX_HEIGHT_FIELD_PARSE = 0x005E1B5E;
static constexpr uintptr_t VA_RA3_CAMERA_MIN_HEIGHT_FIELD_PARSE = 0x005E1B1E;
static constexpr uintptr_t VA_RA3_CAMERA_SETTINGS_DEFAULTS = 0x00CEA820;
static constexpr size_t RA3_CAMERA_MAX_HEIGHT_OFFSET = 0x8;
static constexpr size_t RA3_CAMERA_MIN_HEIGHT_OFFSET = 0x4;
static constexpr size_t RA3_CAMERA_MAX_HEIGHT_HOOK_LENGTH = 8;
static constexpr size_t RA3_CAMERA_MIN_HEIGHT_HOOK_LENGTH = 8;

static int g_ra3ExtendedZoomEnabled = 0;
static float g_ra3ZoomMaxMultiplier = 8.0f;
static LONG g_ra3ZoomHookInstalled = 0;
static LONG g_ra3ZoomApplyCount = 0;
static LONG g_ra3ZoomLogCount = 0;
static float g_ra3ZoomLastVanillaMax = 0.0f;
static float g_ra3ZoomLastExtendedMax = 0.0f;
static int g_ra3ExtendedMinZoomEnabled = 0;
static float g_ra3ZoomMinHeight = 175.0f;
static LONG g_ra3MinZoomHookInstalled = 0;
static LONG g_ra3MinZoomApplyCount = 0;
static LONG g_ra3MinZoomLogCount = 0;
static float g_ra3ZoomLastVanillaMin = 0.0f;
static float g_ra3ZoomLastExtendedMin = 0.0f;

// Keeps the complete camera ground footprint inside the camera's existing
// valid-region polygon when the extended maximum is actually in use. This is
// deliberately separate from the zoom parser and is disabled by default.
static constexpr uintptr_t VA_RA3_CAMERA_FINAL_TRANSFORM_COMMIT = 0x0061598A;
static constexpr uintptr_t VA_RA3_CAMERA_FINAL_TRANSFORM_RESUME = 0x00615996;
static constexpr uintptr_t VA_RA3_CAMERA_MATRIX_BUILD = 0x006152D0;
static constexpr uintptr_t VA_RA3_CAMERA_TRANSFORM_COMMIT = 0x004D9620;
static constexpr uintptr_t VA_RA3_CAMERA_SCREEN_RAY = 0x005FD690;
static constexpr uintptr_t VA_RA3_CAMERA_REGION_POINT = 0x00883F60;
static constexpr size_t RA3_CAMERA_FOOTPRINT_HOOK_LENGTH = 12;
static int g_ra3ZoomBoundaryGuardEnabled = 0;
static LONG g_ra3ZoomBoundaryGuardInstalled = 0;
static LONG g_ra3ZoomBoundaryGuardCorrections = 0;
static LONG g_ra3ZoomBoundaryGuardLogs = 0;

// Extend existing outer terrain boundary vertices beyond the finite map edge.
static constexpr uintptr_t VA_RA3_TERRAIN_MESH_UNLOCK_SITE = 0x00601D42;
static constexpr size_t RA3_TERRAIN_MESH_UNLOCK_HOOK_LENGTH = 7;
static int g_ra3TerrainEdgeSkirtEnabled = 0;
static int g_ra3TerrainEdgeSkirtCells = 12;
static LONG g_ra3TerrainEdgeSkirtInstalled = 0;
static LONG g_ra3TerrainEdgeSkirtChangedVertices = 0;
static LONG g_ra3TerrainEdgeSkirtLogs = 0;

// Experimental drawable-frustum bypass for RA3 1.13. This skips only the
// shared per-drawable frustum classifier used by the drawable visibility and
// culling-list passes. Terrain grid/chunk bounds remain untouched.
static constexpr uintptr_t VA_RA3_DRAWABLE_CULL_CLASSIFIER = 0x0054B4E0;
static constexpr size_t RA3_DRAWABLE_CULL_CLASSIFIER_HOOK_LENGTH = 5;
static int g_ra3DisableDrawableCullingEnabled = 0;
static LONG g_ra3DrawableCullHookInstalled = 0;
using Ra3DrawableCullClassifierFn = uint8_t(__cdecl*)(uint32_t drawable, uint32_t planeSet);
static Ra3DrawableCullClassifierFn g_originalRa3DrawableCullClassifier = nullptr;

extern "C" uint8_t __cdecl Hook_Ra3DrawableCullClassifier(uint32_t drawable, uint32_t planeSet) {
    if (g_ra3DisableDrawableCullingEnabled) {
        return 1;
    }
    return g_originalRa3DrawableCullClassifier
        ? g_originalRa3DrawableCullClassifier(drawable, planeSet)
        : 0;
}

static bool InstallRa3DrawableCullBypass() {
    if (InterlockedCompareExchange(&g_ra3DrawableCullHookInstalled, 0, 0)) return true;
    if (g_addr.engineFamily != ENGINE_RA3 || !g_gameBase || !g_gameProfileName ||
        strcmp(g_gameProfileName, "RA3 1.13") != 0) {
        Log("RA3 drawable-culling bypass: refused; RA3 1.13 profile required");
        return false;
    }

    // SUB ESP,10h; PUSH ESI; PUSH EDI. These five complete bytes are replayed
    // by the generated trampoline when the feature is off.
    const uint8_t expected[RA3_DRAWABLE_CULL_CLASSIFIER_HOOK_LENGTH] = {
        0x83, 0xEC, 0x10, 0x56, 0x57
    };
    uint8_t* site = VA(VA_RA3_DRAWABLE_CULL_CLASSIFIER);
    if (!BytesEqual(site, expected, sizeof(expected))) {
        uint8_t actual[sizeof(expected)]{};
        ReadBytesSafe(site, actual, sizeof(actual));
        Log("RA3 drawable-culling bypass: signature mismatch at %08X got=%02X %02X %02X %02X %02X; disabled",
            static_cast<unsigned>(VA_RA3_DRAWABLE_CULL_CLASSIFIER),
            actual[0], actual[1], actual[2], actual[3], actual[4]);
        return false;
    }

    void* original = nullptr;
    if (!CreateTrampoline(site, reinterpret_cast<void*>(&Hook_Ra3DrawableCullClassifier),
                          sizeof(expected), "RA3 drawable-culling classifier", &original)) {
        Log("RA3 drawable-culling bypass: hook installation failed; engine culling retained");
        return false;
    }
    g_originalRa3DrawableCullClassifier = reinterpret_cast<Ra3DrawableCullClassifierFn>(original);
    InterlockedExchange(&g_ra3DrawableCullHookInstalled, 1);
    Log("RA3 drawable-culling bypass: installed at %08X; disabled=%d; both drawable cull consumers covered; terrain chunk limits unchanged",
        static_cast<unsigned>(VA_RA3_DRAWABLE_CULL_CLASSIFIER),
        g_ra3DisableDrawableCullingEnabled);
    return true;
}

static void ConfigureRa3DrawableCulling() {
    g_ra3DisableDrawableCullingEnabled = IniInt("ra3_experimental_disable_drawable_culling", 0) != 0;
    if (!g_ra3DisableDrawableCullingEnabled) {
        Log("RA3 drawable-culling bypass: inactive; vanilla drawable culling retained");
        return;
    }
    InstallRa3DrawableCullBypass();
}

struct Ra3CameraVec3 {
    float x;
    float y;
    float z;
};

using Ra3BuildCameraMatrixFn = void(__thiscall*)(void*, float*);
using Ra3CommitCameraTransformFn = void(__thiscall*)(void*, float*);
using Ra3CameraScreenRayFn = void(__thiscall*)(void*, int*, float*, float*);
using Ra3CameraRegionPointFn = uint8_t(__thiscall*)(void*, float*);

static bool Ra3CameraFootprintBuildAndCommit(uint32_t manager) {
    float matrix[16]{};
    __try {
        auto build = reinterpret_cast<Ra3BuildCameraMatrixFn>(VA(VA_RA3_CAMERA_MATRIX_BUILD));
        auto commit = reinterpret_cast<Ra3CommitCameraTransformFn>(VA(VA_RA3_CAMERA_TRANSFORM_COMMIT));
        build(reinterpret_cast<void*>(manager), matrix);
        commit(reinterpret_cast<void*>(manager + 0x11C), matrix);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

static bool Ra3CameraFootprintRegionContains(uint32_t manager, float x, float y) {
    float point[2] = { x, y };
    uint8_t accepted = 0;
    __try {
        auto query = reinterpret_cast<Ra3CameraRegionPointFn>(VA(VA_RA3_CAMERA_REGION_POINT));
        accepted = query(reinterpret_cast<void*>(manager + 0x26FC), point);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return accepted != 0;
}

static bool Ra3CameraFootprintGetRay(uint32_t manager, int x, int y,
                                     Ra3CameraVec3* origin, Ra3CameraVec3* endpoint) {
    if (!origin || !endpoint) return false;
    int point[2] = { x, y };
    __try {
        auto ray = reinterpret_cast<Ra3CameraScreenRayFn>(VA(VA_RA3_CAMERA_SCREEN_RAY));
        ray(reinterpret_cast<void*>(manager), point,
            reinterpret_cast<float*>(origin), reinterpret_cast<float*>(endpoint));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return std::isfinite(origin->x) && std::isfinite(origin->y) && std::isfinite(origin->z) &&
           std::isfinite(endpoint->x) && std::isfinite(endpoint->y) && std::isfinite(endpoint->z);
}

static bool Ra3CameraFootprintPointInside(uint32_t manager, int screenX, int screenY,
                                         float groundZ) {
    Ra3CameraVec3 origin{};
    Ra3CameraVec3 endpoint{};
    if (!Ra3CameraFootprintGetRay(manager, screenX, screenY, &origin, &endpoint)) return false;
    const float dz = endpoint.z - origin.z;
    if (!std::isfinite(dz) || std::fabs(dz) < 0.0001f) return false;
    const float t = (groundZ - origin.z) / dz;
    if (!std::isfinite(t) || t < 0.0f || t > 1.0f) return false;
    const float x = origin.x + (endpoint.x - origin.x) * t;
    const float y = origin.y + (endpoint.y - origin.y) * t;
    return std::isfinite(x) && std::isfinite(y) &&
           Ra3CameraFootprintRegionContains(manager, x, y);
}

static bool Ra3CameraFootprintFits(uint32_t manager, float groundZ) {
    uint32_t vtable = 0;
    uint32_t widthFnAddress = 0;
    uint32_t heightFnAddress = 0;
    int width = 0;
    int height = 0;
    float originX = 0.0f;
    float originY = 0.0f;
    if (!ReadU32Safe(reinterpret_cast<uint8_t*>(manager), &vtable) || !vtable) return false;
    if (!ReadU32Safe(reinterpret_cast<uint8_t*>(vtable + 0x2C), &widthFnAddress) || !widthFnAddress ||
        !ReadU32Safe(reinterpret_cast<uint8_t*>(vtable + 0x34), &heightFnAddress) || !heightFnAddress) return false;
    __try {
        height = reinterpret_cast<int(__thiscall*)(void*)>(heightFnAddress)(reinterpret_cast<void*>(manager));
        width = reinterpret_cast<int(__thiscall*)(void*, int)>(widthFnAddress)(
            reinterpret_cast<void*>(manager), height);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384 ||
        !ReadF32Safe(reinterpret_cast<uint8_t*>(manager + 0x20), &originX) ||
        !ReadF32Safe(reinterpret_cast<uint8_t*>(manager + 0x24), &originY) ||
        !std::isfinite(originX) || !std::isfinite(originY)) return false;

    const int left = static_cast<int>(originX);
    const int top = static_cast<int>(originY);
    const int xs[3] = { left, left + width / 2, left + width };
    const int ys[3] = { top, top + height / 2, top + height };
    for (int yi = 0; yi < 3; ++yi) {
        for (int xi = 0; xi < 3; ++xi) {
            if (!Ra3CameraFootprintPointInside(manager, xs[xi], ys[yi], groundZ)) return false;
        }
    }
    return true;
}

static void ApplyRa3ZoomBoundaryGuard(uint32_t manager) {
    if (!g_ra3ZoomBoundaryGuardEnabled || !g_ra3ExtendedZoomEnabled ||
        g_addr.engineFamily != ENGINE_RA3 || !g_gameBase ||
        !InterlockedCompareExchange(&g_ra3ZoomBoundaryGuardInstalled, 0, 0) ||
        !std::isfinite(g_ra3ZoomLastVanillaMax) || g_ra3ZoomLastVanillaMax <= 0.0f) return;

    float cameraZ = 0.0f;
    float groundZ = 0.0f;
    float targetX = 0.0f;
    float targetY = 0.0f;
    if (!ReadF32Safe(reinterpret_cast<uint8_t*>(manager + 0x17C), &cameraZ) ||
        !ReadF32Safe(reinterpret_cast<uint8_t*>(manager + 0x263C), &groundZ) ||
        !ReadF32Safe(reinterpret_cast<uint8_t*>(manager + 0x0C), &targetX) ||
        !ReadF32Safe(reinterpret_cast<uint8_t*>(manager + 0x10), &targetY) ||
        !std::isfinite(cameraZ) || !std::isfinite(groundZ) ||
        !std::isfinite(targetX) || !std::isfinite(targetY) ||
        cameraZ - groundZ <= g_ra3ZoomLastVanillaMax + 1.0f) return;

    // Fast path: normal camera movement is untouched unless a sampled view
    // footprint crosses the engine's existing region polygon.
    if (Ra3CameraFootprintFits(manager, groundZ)) return;

    float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
    if (!ReadF32Safe(reinterpret_cast<uint8_t*>(manager + 0x271C), &minX) ||
        !ReadF32Safe(reinterpret_cast<uint8_t*>(manager + 0x2720), &minY) ||
        !ReadF32Safe(reinterpret_cast<uint8_t*>(manager + 0x2724), &maxX) ||
        !ReadF32Safe(reinterpret_cast<uint8_t*>(manager + 0x2728), &maxY) ||
        !std::isfinite(minX) || !std::isfinite(minY) || !std::isfinite(maxX) ||
        !std::isfinite(maxY) || minX >= maxX || minY >= maxY) return;

    const ra3_visible_footprint::Point2 original{ targetX, targetY };
    const ra3_visible_footprint::Point2 interior{ (minX + maxX) * 0.5f, (minY + maxY) * 0.5f };
    if (!Ra3CameraFootprintRegionContains(manager, interior.x, interior.y)) return;

    // Coarse inward search is only reached at an invalid visible boundary.
    // Eight candidate transforms bound work and avoid repeated polygon scans
    // on the common in-map path.
    const auto candidateFits = [manager, groundZ](ra3_visible_footprint::Point2 candidate) {
        *reinterpret_cast<float*>(manager + 0x0C) = candidate.x;
        *reinterpret_cast<float*>(manager + 0x10) = candidate.y;
        return Ra3CameraFootprintBuildAndCommit(manager) &&
               Ra3CameraFootprintFits(manager, groundZ);
    };
    float fraction = 0.0f;
    if (ra3_visible_footprint::FindFirstValidFraction(
            original, interior, candidateFits, &fraction, 8) && fraction > 0.0f) {
        const ra3_visible_footprint::Point2 candidate =
            ra3_visible_footprint::Lerp(original, interior, fraction);
        *reinterpret_cast<float*>(manager + 0x0C) = candidate.x;
        *reinterpret_cast<float*>(manager + 0x10) = candidate.y;
        if (!Ra3CameraFootprintBuildAndCommit(manager)) {
            *reinterpret_cast<float*>(manager + 0x0C) = original.x;
            *reinterpret_cast<float*>(manager + 0x10) = original.y;
            Ra3CameraFootprintBuildAndCommit(manager);
            return;
        }
        const LONG n = InterlockedIncrement(&g_ra3ZoomBoundaryGuardCorrections);
        const LONG logN = InterlockedIncrement(&g_ra3ZoomBoundaryGuardLogs);
        if (logN <= 8) {
            Log("RA3 extended-zoom boundary guard: correction=%ld height=%.2f target=(%.2f,%.2f)->(%.2f,%.2f) fraction=%.3f",
                n, cameraZ - groundZ, original.x, original.y,
                candidate.x, candidate.y, fraction);
        }
        return;
    }

    // Do not strand the camera at the last failed probe point.
    *reinterpret_cast<float*>(manager + 0x0C) = original.x;
    *reinterpret_cast<float*>(manager + 0x10) = original.y;
    Ra3CameraFootprintBuildAndCommit(manager);
    const LONG logN = InterlockedIncrement(&g_ra3ZoomBoundaryGuardLogs);
    if (logN <= 8) {
        Log("RA3 extended-zoom boundary guard: no sampled fit at height=%.2f; target restored, lower zoom may be required",
            cameraZ - groundZ);
    }
}

extern "C" __declspec(naked) static void Hook_Ra3ZoomBoundaryGuard() {
    __asm {
        pushfd
        pushad
        sub esp, 0220h
        lea eax, [esp + 10h]
        and eax, 0FFFFFFF0h
        mov dword ptr [esp], eax
        fxsave [eax]

        // Replay the final transform commit overwritten by this hook.
        lea eax, [esp + 0258h] // original [ESP+0x14] matrix argument
        push eax
        lea ecx, [esi + 11Ch]
        mov eax, 004D9620h
        call eax
        // 004D9620 is __thiscall and ends with RET 4; it already removes
        // the matrix argument. Do not adjust ESP here or the saved FX state,
        // registers, and flags become misaligned before restoration.

        push esi
        call ApplyRa3ZoomBoundaryGuard
        add esp, 4

        mov eax, dword ptr [esp]
        fxrstor [eax]
        add esp, 0220h
        popad
        popfd
        mov eax, 00615996h
        jmp eax
    }
}

static bool InstallRa3ZoomBoundaryGuardHook() {
    if (InterlockedCompareExchange(&g_ra3ZoomBoundaryGuardInstalled, 0, 0)) return true;
    if (g_addr.engineFamily != ENGINE_RA3 || !g_gameBase ||
        g_addr.gameLogicUpdateFunc != 0x00521E90 || !g_gameProfileName ||
        strcmp(g_gameProfileName, "RA3 1.13") != 0 ||
        !g_ra3ExtendedZoomEnabled ||
        !InterlockedCompareExchange(&g_ra3ZoomHookInstalled, 0, 0)) {
        Log("RA3 zoom boundary guard: refused; requires validated RA3 1.13 extended-zoom capability");
        return false;
    }

    const uint8_t expected[RA3_CAMERA_FOOTPRINT_HOOK_LENGTH] = {
        0x8D, 0x4C, 0x24, 0x14, // LEA ECX,[ESP+14h]
        0x51,                   // PUSH ECX
        0x8B, 0xCF,             // MOV ECX,EDI (manager transform object)
        0xE8, 0x8A, 0x3C, 0xEC, 0xFF // CALL 004D9620h
    };
    uint8_t* site = VA(VA_RA3_CAMERA_FINAL_TRANSFORM_COMMIT);
    if (!BytesEqual(site, expected, sizeof(expected))) {
        Log("RA3 zoom boundary guard: signature mismatch at %08X; feature disabled",
            static_cast<unsigned>(VA_RA3_CAMERA_FINAL_TRANSFORM_COMMIT));
        return false;
    }
    if (!WriteJmp(site, reinterpret_cast<void*>(&Hook_Ra3ZoomBoundaryGuard),
                  sizeof(expected), "RA3 1.13 extended-zoom visible-footprint guard")) {
        Log("RA3 zoom boundary guard: hook write failed; feature disabled");
        return false;
    }
    InterlockedExchange(&g_ra3ZoomBoundaryGuardInstalled, 1);
    Log("RA3 zoom boundary guard: installed at %08X; opt-in; max-only footprint checks",
        static_cast<unsigned>(VA_RA3_CAMERA_FINAL_TRANSFORM_COMMIT));
    return true;
}

static void ConfigureRa3ZoomBoundaryGuard() {
    g_ra3ZoomBoundaryGuardEnabled = IniInt("ra3_zoom_visible_footprint_guard", 0) != 0;
    if (!g_ra3ZoomBoundaryGuardEnabled) {
        Log("RA3 zoom boundary guard: inactive");
        return;
    }
    if (!g_ra3ExtendedZoomEnabled) {
        Log("RA3 zoom boundary guard: refused; ra3_extended_zoom must be enabled");
        g_ra3ZoomBoundaryGuardEnabled = 0;
        return;
    }
    InstallRa3ZoomBoundaryGuardHook();
}

static void ApplyRa3TerrainEdgeSkirt(uint32_t chunkAddress, uint32_t vertexEndAddress) {
    if (!g_ra3TerrainEdgeSkirtEnabled || g_addr.engineFamily != ENGINE_RA3 ||
        !g_gameBase || !InterlockedCompareExchange(&g_ra3TerrainEdgeSkirtInstalled, 0, 0) ||
        !std::isfinite(g_ra3ZoomLastVanillaMax) || !std::isfinite(g_ra3ZoomLastExtendedMax) ||
        g_ra3ZoomLastVanillaMax <= 0.0f ||
        g_ra3ZoomLastExtendedMax <= g_ra3ZoomLastVanillaMax) return;
    __try {
        uint32_t terrain = 0;
        if (!ReadU32Safe(reinterpret_cast<uint8_t*>(chunkAddress + 0x38), &terrain) || !terrain) return;
        uint32_t width = 0, height = 0;
        int32_t origin = 0, chunkBaseX = 0, chunkBaseY = 0;
        float cell = 0.0f;
        if (!ReadU32Safe(reinterpret_cast<uint8_t*>(terrain + 0x24), &width) ||
            !ReadU32Safe(reinterpret_cast<uint8_t*>(terrain + 0x28), &height) ||
            !ReadBytesSafe(reinterpret_cast<uint8_t*>(terrain + 0x2C), reinterpret_cast<uint8_t*>(&origin), sizeof(origin)) ||
            !ReadBytesSafe(reinterpret_cast<uint8_t*>(terrain + 0x17148), reinterpret_cast<uint8_t*>(&chunkBaseX), sizeof(chunkBaseX)) ||
            !ReadBytesSafe(reinterpret_cast<uint8_t*>(terrain + 0x1714C), reinterpret_cast<uint8_t*>(&chunkBaseY), sizeof(chunkBaseY)) ||
            !ReadF32Safe(VA(0x00BED704), &cell) ||
            width < 2 || height < 2 || width > 8192 || height > 8192 ||
            chunkBaseX < -100000 || chunkBaseX > 100000 ||
            chunkBaseY < -100000 || chunkBaseY > 100000 ||
            origin < -100000 || origin > 100000 ||
            !std::isfinite(cell) || cell <= 0.0f || cell > 1000.0f) return;
        uint16_t vertexCount = 0;
        if (!ReadBytesSafe(reinterpret_cast<uint8_t*>(chunkAddress + 0x12),
                           reinterpret_cast<uint8_t*>(&vertexCount), sizeof(vertexCount)) ||
            vertexCount == 0 || (vertexCount & 3) != 0 || vertexCount > 65532) return;
        const uint64_t gridCapacity = static_cast<uint64_t>(width) * height * 4ULL;
        if (vertexCount > gridCapacity) return;
        const float extension = std::min(static_cast<float>(g_ra3TerrainEdgeSkirtCells) * cell, 4096.0f);
        // Vertices in FUN_006015B0 are emitted in the chunk-local index space
        // (localIndex - terrainOrigin), while the source lookup adds the
        // chunk's +0x17148/+0x1714C grid base. Include that base when mapping
        // the finite map edge into the local vertex coordinates.
        const float originX = (static_cast<float>(origin) + static_cast<float>(chunkBaseX)) * cell;
        const float originY = (static_cast<float>(origin) + static_cast<float>(chunkBaseY)) * cell;
        const ra3_terrain_skirt::Bounds bounds{
            -originX, -originY,
            (static_cast<float>(width - 1) - static_cast<float>(origin) - static_cast<float>(chunkBaseX)) * cell,
            (static_cast<float>(height - 1) - static_cast<float>(origin) - static_cast<float>(chunkBaseY)) * cell
        };
        if (!ra3_terrain_skirt::Valid(bounds, extension)) return;
        const uint64_t bytes = static_cast<uint64_t>(vertexCount) * 0x24ULL;
        if (bytes > vertexEndAddress || vertexEndAddress < bytes) return;
        auto* vertices = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(vertexEndAddress - bytes));
        MEMORY_BASIC_INFORMATION vertexMbi{};
        if (!VirtualQuery(vertices, &vertexMbi, sizeof(vertexMbi)) ||
            vertexMbi.State != MEM_COMMIT ||
            !IsWritableMemoryProtect(vertexMbi.Protect) ||
            !IsCommittedReadableAddress(vertices, static_cast<size_t>(bytes))) return;
        const float tolerance = std::max(0.001f, cell * 0.001f);
        LONG changed = 0;
        LONG matchedMinX = 0, matchedMaxX = 0, matchedMinY = 0, matchedMaxY = 0;
        float observedMinX = std::numeric_limits<float>::infinity();
        float observedMinY = std::numeric_limits<float>::infinity();
        float observedMaxX = -std::numeric_limits<float>::infinity();
        float observedMaxY = -std::numeric_limits<float>::infinity();
        for (uint32_t i = 0; i < vertexCount; ++i) {
            auto* vertex = vertices + static_cast<size_t>(i) * 0x24;
            float x = 0.0f, y = 0.0f;
            memcpy(&x, vertex + 0x00, sizeof(x));
            memcpy(&y, vertex + 0x04, sizeof(y));
            if (std::isfinite(x) && std::isfinite(y)) {
                observedMinX = std::min(observedMinX, x);
                observedMinY = std::min(observedMinY, y);
                observedMaxX = std::max(observedMaxX, x);
                observedMaxY = std::max(observedMaxY, y);
                matchedMinX += std::fabs(x - bounds.minX) <= tolerance;
                matchedMaxX += std::fabs(x - bounds.maxX) <= tolerance;
                matchedMinY += std::fabs(y - bounds.minY) <= tolerance;
                matchedMaxY += std::fabs(y - bounds.maxY) <= tolerance;
            }
            const uint8_t mask = ra3_terrain_skirt::ExtendBoundaryXY(&x, &y, bounds, extension, tolerance);
            if (mask) {
                memcpy(vertex + 0x00, &x, sizeof(x));
                memcpy(vertex + 0x04, &y, sizeof(y));
                ++changed;
            }
        }
        if (changed > 0) {
            InterlockedExchangeAdd(&g_ra3TerrainEdgeSkirtChangedVertices, changed);
            LONG n = InterlockedIncrement(&g_ra3TerrainEdgeSkirtLogs);
            if (n <= 8) Log("RA3 terrain extension: changed=%ld extension=%.2f grid=%ux%u base=(%d,%d) origin=%d bounds=(%.2f,%.2f)-(%.2f,%.2f) vertices=(%.2f,%.2f)-(%.2f,%.2f)",
                            changed, extension, width, height, chunkBaseX, chunkBaseY, origin,
                            bounds.minX, bounds.minY, bounds.maxX, bounds.maxY,
                            observedMinX, observedMinY, observedMaxX, observedMaxY);
        } else {
            LONG n = InterlockedIncrement(&g_ra3TerrainEdgeSkirtLogs);
            if (n <= 8) Log("RA3 terrain extension: no boundary verts matched; grid=%ux%u base=(%d,%d) origin=%d bounds=(%.2f,%.2f)-(%.2f,%.2f) vertices=(%.2f,%.2f)-(%.2f,%.2f) edgeMatches=(%ld,%ld,%ld,%ld)",
                            width, height, chunkBaseX, chunkBaseY, origin,
                            bounds.minX, bounds.minY, bounds.maxX, bounds.maxY,
                            observedMinX, observedMinY, observedMaxX, observedMaxY,
                            matchedMinX, matchedMaxX, matchedMinY, matchedMaxY);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LONG n = InterlockedIncrement(&g_ra3TerrainEdgeSkirtLogs);
        if (n <= 8) Log("RA3 terrain-only skirt: skipped malformed/unreadable mesh buffer");
    }
}

extern "C" __declspec(naked) static void Hook_Ra3TerrainEdgeSkirtBeforeUnlock() {
    __asm {
        pushfd
        pushad
        sub esp, 220h
        lea eax, [esp + 10h]
        and eax, 0FFFFFFF0h
        mov dword ptr [esp], eax
        fxsave [eax]
        push ebp
        push ebx
        call ApplyRa3TerrainEdgeSkirt
        add esp, 8
        mov eax, dword ptr [esp]
        fxrstor [eax]
        add esp, 220h
        popad
        popfd
        mov eax, dword ptr [esi]
        mov edx, dword ptr [eax + 10h]
        mov ecx, esi
        mov eax, 00601D49h
        jmp eax
    }
}

static bool InstallRa3TerrainEdgeSkirtHook() {
    if (InterlockedCompareExchange(&g_ra3TerrainEdgeSkirtInstalled, 0, 0)) return true;
    if (g_addr.engineFamily != ENGINE_RA3 || !g_gameBase || !g_gameProfileName ||
        strcmp(g_gameProfileName, "RA3 1.13") != 0) {
        Log("RA3 terrain-only skirt: refused; RA3 1.13 identity required");
        return false;
    }
    const uint8_t expected[RA3_TERRAIN_MESH_UNLOCK_HOOK_LENGTH] = {
        0x8B, 0x06,       // MOV EAX,[ESI]
        0x8B, 0x50, 0x10, // MOV EDX,[EAX+10h]
        0x8B, 0xCE        // MOV ECX,ESI
    };
    uint8_t* site = VA(VA_RA3_TERRAIN_MESH_UNLOCK_SITE);
    if (!BytesEqual(site, expected, sizeof(expected))) {
        Log("RA3 terrain-only skirt: signature mismatch at %08X; feature disabled",
            static_cast<unsigned>(VA_RA3_TERRAIN_MESH_UNLOCK_SITE));
        return false;
    }
    if (!WriteJmp(site, reinterpret_cast<void*>(&Hook_Ra3TerrainEdgeSkirtBeforeUnlock),
                  sizeof(expected), "RA3 terrain-only perimeter experiment")) {
        Log("RA3 terrain-only skirt: hook write failed; feature disabled");
        return false;
    }
    InterlockedExchange(&g_ra3TerrainEdgeSkirtInstalled, 1);
    Log("RA3 terrain-only skirt: installed opt-in mesh hook at %08X",
        static_cast<unsigned>(VA_RA3_TERRAIN_MESH_UNLOCK_SITE));
    return true;
}

static void ConfigureRa3TerrainEdgeSkirt() {
    g_ra3TerrainEdgeSkirtEnabled = IniInt("ra3_terrain_edge_skirt_test", 0) != 0;
    g_ra3TerrainEdgeSkirtCells = IniInt("ra3_terrain_edge_skirt_cells", 12);
    if (g_ra3TerrainEdgeSkirtCells < 1 || g_ra3TerrainEdgeSkirtCells > 256) {
        Log("RA3 terrain-only skirt: invalid cell extension %d; feature disabled", g_ra3TerrainEdgeSkirtCells);
        g_ra3TerrainEdgeSkirtEnabled = 0;
        return;
    }
    if (g_ra3TerrainEdgeSkirtEnabled && (!g_ra3ExtendedZoomEnabled ||
        !InterlockedCompareExchange(&g_ra3ZoomHookInstalled, 0, 0))) {
        Log("RA3 terrain-only skirt: requires active extended-zoom hook; feature disabled");
        g_ra3TerrainEdgeSkirtEnabled = 0;
        return;
    }
    if (!g_ra3TerrainEdgeSkirtEnabled) {
        Log("RA3 terrain-only skirt: inactive");
        return;
    }
    InstallRa3TerrainEdgeSkirtHook();
}
static void ApplyRa3CameraMaxHeight(float* field, const uint8_t* parsedValuePresent) {
    if (!field || g_addr.engineFamily != ENGINE_RA3 || !g_gameBase || !g_ra3ZoomHookInstalled) {
        return;
    }

    float vanillaMax = *field;
    if (!parsedValuePresent || *parsedValuePresent == 0) {
        uint32_t defaults = 0;
        float defaultMax = 0.0f;
        if (!ReadU32Safe(VA(VA_RA3_CAMERA_SETTINGS_DEFAULTS), &defaults) || !defaults ||
            !ReadF32Safe(reinterpret_cast<uint8_t*>(defaults + RA3_CAMERA_MAX_HEIGHT_OFFSET), &defaultMax)) {
            return;
        }
        vanillaMax = defaultMax;
    }

    if (!g_ra3ExtendedZoomEnabled) {
        *field = vanillaMax;
        return;
    }

    float extendedMax = 0.0f;
    if (!ra3_zoom::ExtendCameraMaxHeight(vanillaMax, g_ra3ZoomMaxMultiplier, &extendedMax)) {
        return;
    }

    *field = extendedMax;
    g_ra3ZoomLastVanillaMax = vanillaMax;
    g_ra3ZoomLastExtendedMax = extendedMax;
    InterlockedIncrement(&g_ra3ZoomApplyCount);

    LONG logIndex = InterlockedIncrement(&g_ra3ZoomLogCount);
    if (logIndex <= 8) {
        Log("RA3 extended zoom: cameraMaxHeight %.3f -> %.3f (x%.2f), min unchanged",
            vanillaMax, extendedMax, g_ra3ZoomMaxMultiplier);
    }
}

static void ApplyRa3CameraMinHeight(float* field, const uint8_t* parsedValuePresent) {
    if (!field || g_addr.engineFamily != ENGINE_RA3 || !g_gameBase ||
        !InterlockedCompareExchange(&g_ra3MinZoomHookInstalled, 0, 0)) {
        return;
    }

    float vanillaMin = *field;
    if (!parsedValuePresent || *parsedValuePresent == 0) {
        uint32_t defaults = 0;
        if (!ReadU32Safe(VA(VA_RA3_CAMERA_SETTINGS_DEFAULTS), &defaults) || !defaults ||
            !ReadF32Safe(reinterpret_cast<uint8_t*>(defaults + RA3_CAMERA_MIN_HEIGHT_OFFSET), &vanillaMin)) {
            return;
        }
    }

    if (!g_ra3ExtendedMinZoomEnabled) {
        *field = vanillaMin;
        return;
    }

    // Use this CameraSettings object's maximum when initialized. A zero or
    // non-finite field is treated as not-yet-populated and falls back to the
    // engine's own CameraSettings defaults object.
    float effectiveMax = 0.0f;
    if (!ReadF32Safe(reinterpret_cast<uint8_t*>(field) +
                     (RA3_CAMERA_MAX_HEIGHT_OFFSET - RA3_CAMERA_MIN_HEIGHT_OFFSET),
                     &effectiveMax) || !std::isfinite(effectiveMax) || effectiveMax <= 0.0f) {
        uint32_t defaults = 0;
        if (!ReadU32Safe(VA(VA_RA3_CAMERA_SETTINGS_DEFAULTS), &defaults) || !defaults ||
            !ReadF32Safe(reinterpret_cast<uint8_t*>(defaults + RA3_CAMERA_MAX_HEIGHT_OFFSET),
                          &effectiveMax)) {
            return;
        }
    }

    float extendedMin = 0.0f;
    if (!ra3_zoom::ApplyCameraMinHeight(vanillaMin, g_ra3ZoomMinHeight,
                                        effectiveMax, &extendedMin)) {
        LONG logIndex = InterlockedIncrement(&g_ra3MinZoomLogCount);
        if (logIndex <= 8) {
            Log("RA3 extended min zoom: refused requested=%.3f vanilla=%.3f effectiveMax=%.3f; min unchanged",
                g_ra3ZoomMinHeight, vanillaMin, effectiveMax);
        }
        return;
    }

    *field = extendedMin;
    g_ra3ZoomLastVanillaMin = vanillaMin;
    g_ra3ZoomLastExtendedMin = extendedMin;
    InterlockedIncrement(&g_ra3MinZoomApplyCount);

    LONG logIndex = InterlockedIncrement(&g_ra3MinZoomLogCount);
    if (logIndex <= 8) {
        Log("RA3 extended min zoom: cameraMinHeight %.3f -> %.3f (effectiveMax=%.3f)",
            vanillaMin, extendedMin, effectiveMax);
    }
}

extern "C" __declspec(naked) static void Hook_Ra3CameraMaxHeightFieldParse() {
    __asm {
        // Original FSTP stores the parsed cameraMaxHeight value at ESI+8.
        fstp dword ptr [esi + 8]

        // Preserve the original caller state around the bounded field edit.
        pushfd
        pushad
        sub esp, 0220h
        lea eax, [esp + 10h]
        and eax, 0FFFFFFF0h
        mov dword ptr [esp], eax
        fxsave [eax]

        lea eax, [esp + 024Bh] // original [ESP+7] present/absent byte
        push eax
        lea eax, [esi + 8]
        push eax
        call ApplyRa3CameraMaxHeight
        add esp, 8

        mov eax, dword ptr [esp]
        fxrstor [eax]
        add esp, 0220h
        popad
        popfd

        // Reproduce the overwritten parser CMP so the function returns with
        // the same EFLAGS state as the original path.
        cmp byte ptr [esp + 7], 0

        // Original parser epilogue.
        pop esi
        pop ecx
        ret
    }
}

extern "C" __declspec(naked) static void Hook_Ra3CameraMinHeightFieldParse() {
    __asm {
        // Original FSTP stores the parsed cameraMinHeight value at ESI+4.
        fstp dword ptr [esi + 4]

        // Preserve the original caller state around the bounded field edit.
        pushfd
        pushad
        sub esp, 0220h
        lea eax, [esp + 10h]
        and eax, 0FFFFFFF0h
        mov dword ptr [esp], eax
        fxsave [eax]

        lea eax, [esp + 024Bh] // original [ESP+7] present/absent byte
        push eax
        lea eax, [esi + 4]
        push eax
        call ApplyRa3CameraMinHeight
        add esp, 8

        mov eax, dword ptr [esp]
        fxrstor [eax]
        add esp, 0220h
        popad
        popfd

        // Reproduce the overwritten parser CMP and original epilogue.
        cmp byte ptr [esp + 7], 0
        pop esi
        pop ecx
        ret
    }
}

static bool InstallRa3ExtendedZoomHook() {
    if (InterlockedCompareExchange(&g_ra3ZoomHookInstalled, 0, 0)) return true;
    if (g_addr.engineFamily != ENGINE_RA3 || !g_gameBase ||
        g_addr.gameLogicUpdateFunc != 0x00521E90 ||
        !g_gameProfileName || strcmp(g_gameProfileName, "RA3 1.13") != 0) {
        Log("RA3 extended zoom: refused; profile is not RA3 1.13");
        return false;
    }

    uint8_t expected[RA3_CAMERA_MAX_HEIGHT_HOOK_LENGTH] = {
        0xD9, 0x5E, 0x08,       // FSTP dword ptr [ESI+8]
        0x80, 0x7C, 0x24, 0x07, 0x00 // CMP byte ptr [ESP+7],0
    };
    uint8_t* site = VA(VA_RA3_CAMERA_MAX_HEIGHT_FIELD_PARSE);
    if (!BytesEqual(site, expected, sizeof(expected))) {
        uint8_t actual[sizeof(expected)]{};
        ReadBytesSafe(site, actual, sizeof(actual));
        Log("RA3 extended zoom: signature mismatch at %08X expected=%02X %02X %02X %02X %02X %02X %02X %02X actual=%02X %02X %02X %02X %02X %02X %02X %02X; disabled",
            static_cast<unsigned>(VA_RA3_CAMERA_MAX_HEIGHT_FIELD_PARSE),
            expected[0], expected[1], expected[2], expected[3], expected[4], expected[5], expected[6], expected[7],
            actual[0], actual[1], actual[2], actual[3], actual[4], actual[5], actual[6], actual[7]);
        return false;
    }

    if (!WriteJmp(site, reinterpret_cast<void*>(&Hook_Ra3CameraMaxHeightFieldParse),
                  RA3_CAMERA_MAX_HEIGHT_HOOK_LENGTH, "RA3 1.13 extended cameraMaxHeight parser")) {
        Log("RA3 extended zoom: hook write failed; disabled");
        return false;
    }

    InterlockedExchange(&g_ra3ZoomHookInstalled, 1);
    Log("RA3 extended zoom: hook installed site=%08X field=cameraMaxHeight object+0x8 multiplier=%.2f; cameraMinHeight untouched",
        static_cast<unsigned>(VA_RA3_CAMERA_MAX_HEIGHT_FIELD_PARSE),
        g_ra3ZoomMaxMultiplier);
    return true;
}

static void ConfigureRa3ExtendedZoom() {
    g_ra3ExtendedZoomEnabled = IniInt("ra3_extended_zoom", 0) != 0;
    g_ra3ZoomMaxMultiplier = ra3_zoom::ValidateMultiplier(IniFloat("ra3_zoom_max_multiplier", 8.0f));

    if (!g_ra3ExtendedZoomEnabled) {
        Log("RA3 extended zoom: inactive; vanilla camera settings retained");
        return;
    }

    Log("RA3 extended zoom: requested profile=%s multiplier=%.2f (cameraMaxHeight field only)",
        g_gameProfileName ? g_gameProfileName : "unknown",
        g_ra3ZoomMaxMultiplier);
    InstallRa3ExtendedZoomHook();
}

static bool InstallRa3ExtendedMinZoomHook() {
    if (InterlockedCompareExchange(&g_ra3MinZoomHookInstalled, 0, 0)) return true;
    if (g_addr.engineFamily != ENGINE_RA3 || !g_gameBase ||
        g_addr.gameLogicUpdateFunc != 0x00521E90 ||
        !g_gameProfileName || strcmp(g_gameProfileName, "RA3 1.13") != 0) {
        Log("RA3 extended min zoom: refused; profile is not RA3 1.13");
        return false;
    }

    uint8_t expected[RA3_CAMERA_MIN_HEIGHT_HOOK_LENGTH] = {
        0xD9, 0x5E, 0x04,       // FSTP dword ptr [ESI+4]
        0x80, 0x7C, 0x24, 0x07, 0x00 // CMP byte ptr [ESP+7],0
    };
    uint8_t* site = VA(VA_RA3_CAMERA_MIN_HEIGHT_FIELD_PARSE);
    if (!BytesEqual(site, expected, sizeof(expected))) {
        uint8_t actual[sizeof(expected)]{};
        ReadBytesSafe(site, actual, sizeof(actual));
        Log("RA3 extended min zoom: signature mismatch at %08X expected=%02X %02X %02X %02X %02X %02X %02X %02X actual=%02X %02X %02X %02X %02X %02X %02X %02X; disabled",
            static_cast<unsigned>(VA_RA3_CAMERA_MIN_HEIGHT_FIELD_PARSE),
            expected[0], expected[1], expected[2], expected[3], expected[4], expected[5], expected[6], expected[7],
            actual[0], actual[1], actual[2], actual[3], actual[4], actual[5], actual[6], actual[7]);
        return false;
    }

    if (!WriteJmp(site, reinterpret_cast<void*>(&Hook_Ra3CameraMinHeightFieldParse),
                  RA3_CAMERA_MIN_HEIGHT_HOOK_LENGTH, "RA3 1.13 extended cameraMinHeight parser")) {
        Log("RA3 extended min zoom: hook write failed; disabled");
        return false;
    }

    InterlockedExchange(&g_ra3MinZoomHookInstalled, 1);
    Log("RA3 extended min zoom: hook installed site=%08X field=cameraMinHeight object+0x4",
        static_cast<unsigned>(VA_RA3_CAMERA_MIN_HEIGHT_FIELD_PARSE));
    return true;
}

static void ConfigureRa3ExtendedMinZoom() {
    g_ra3ExtendedMinZoomEnabled = IniInt("ra3_extended_min_zoom", 0) != 0;
    g_ra3ZoomMinHeight = IniFloat("ra3_zoom_min_height", 175.0f);

    if (!g_ra3ExtendedMinZoomEnabled) {
        Log("RA3 extended min zoom: inactive; vanilla cameraMinHeight retained");
        return;
    }

    if (!std::isfinite(g_ra3ZoomMinHeight) || g_ra3ZoomMinHeight <= 0.0f) {
        Log("RA3 extended min zoom: invalid requested height %.3f; feature disabled",
            g_ra3ZoomMinHeight);
        g_ra3ExtendedMinZoomEnabled = 0;
        return;
    }

    Log("RA3 extended min zoom: requested profile=%s minHeight=%.3f (max-height extension unchanged)",
        g_gameProfileName ? g_gameProfileName : "unknown", g_ra3ZoomMinHeight);
    InstallRa3ExtendedMinZoomHook();
}
