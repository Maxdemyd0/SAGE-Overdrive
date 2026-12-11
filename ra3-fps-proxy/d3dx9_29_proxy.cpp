#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HMODULE g_realD3DX9_29 = nullptr;

static HMODULE LoadRealD3DX9_29() {
    if (g_realD3DX9_29) {
        return g_realD3DX9_29;
    }

    wchar_t sys[MAX_PATH]{};
    GetSystemDirectoryW(sys, MAX_PATH);

    wchar_t path[MAX_PATH]{};
    lstrcpynW(path, sys, MAX_PATH);
    lstrcatW(path, L"\\d3dx9_29.dll");

    g_realD3DX9_29 = LoadLibraryW(path);
    return g_realD3DX9_29;
}

static FARPROC ResolveD3DX9_29(const char* name) {
    HMODULE real = LoadRealD3DX9_29();
    if (!real) {
        ExitProcess(0xD3290001);
    }

    FARPROC proc = GetProcAddress(real, name);
    if (!proc) {
        ExitProcess(0xD3290002);
    }

    return proc;
}

#define D3DX_PROXY_EXPORT(name) \
    extern "C" FARPROC Resolve_##name() { \
        static FARPROC proc = nullptr; \
        if (!proc) { \
            proc = ResolveD3DX9_29(#name); \
        } \
        return proc; \
    } \
    extern "C" __declspec(naked) void name() { \
        __asm { call Resolve_##name } \
        __asm { jmp eax } \
    }

D3DX_PROXY_EXPORT(D3DXCreateCubeTextureFromFileInMemoryEx)
D3DX_PROXY_EXPORT(D3DXCreateEffect)
D3DX_PROXY_EXPORT(D3DXCreateEffectFromFileA)
D3DX_PROXY_EXPORT(D3DXCreateTexture)
D3DX_PROXY_EXPORT(D3DXCreateTextureFromFileInMemoryEx)
D3DX_PROXY_EXPORT(D3DXCreateVolumeTextureFromFileInMemoryEx)
D3DX_PROXY_EXPORT(D3DXFilterTexture)
D3DX_PROXY_EXPORT(D3DXGetFVFVertexSize)
D3DX_PROXY_EXPORT(D3DXGetImageInfoFromFileInMemory)
D3DX_PROXY_EXPORT(D3DXLoadSurfaceFromMemory)
D3DX_PROXY_EXPORT(D3DXLoadSurfaceFromSurface)
D3DX_PROXY_EXPORT(D3DXMatrixInverse)
D3DX_PROXY_EXPORT(D3DXMatrixRotationAxis)
D3DX_PROXY_EXPORT(D3DXMatrixRotationX)
D3DX_PROXY_EXPORT(D3DXMatrixRotationY)
D3DX_PROXY_EXPORT(D3DXMatrixRotationZ)
D3DX_PROXY_EXPORT(D3DXMatrixTranspose)
D3DX_PROXY_EXPORT(D3DXVec3CatmullRom)
D3DX_PROXY_EXPORT(D3DXVec4Transform)

#undef D3DX_PROXY_EXPORT
