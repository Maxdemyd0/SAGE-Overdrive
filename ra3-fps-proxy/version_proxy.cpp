#define WIN32_LEAN_AND_MEAN

#define GetFileVersionInfoA SDK_GetFileVersionInfoA
#define GetFileVersionInfoW SDK_GetFileVersionInfoW
#define GetFileVersionInfoExA SDK_GetFileVersionInfoExA
#define GetFileVersionInfoExW SDK_GetFileVersionInfoExW
#define GetFileVersionInfoSizeA SDK_GetFileVersionInfoSizeA
#define GetFileVersionInfoSizeW SDK_GetFileVersionInfoSizeW
#define GetFileVersionInfoSizeExA SDK_GetFileVersionInfoSizeExA
#define GetFileVersionInfoSizeExW SDK_GetFileVersionInfoSizeExW
#define VerFindFileA SDK_VerFindFileA
#define VerFindFileW SDK_VerFindFileW
#define VerInstallFileA SDK_VerInstallFileA
#define VerInstallFileW SDK_VerInstallFileW
#define VerLanguageNameA SDK_VerLanguageNameA
#define VerLanguageNameW SDK_VerLanguageNameW
#define VerQueryValueA SDK_VerQueryValueA
#define VerQueryValueW SDK_VerQueryValueW

#include <windows.h>

#undef GetFileVersionInfoA
#undef GetFileVersionInfoW
#undef GetFileVersionInfoExA
#undef GetFileVersionInfoExW
#undef GetFileVersionInfoSizeA
#undef GetFileVersionInfoSizeW
#undef GetFileVersionInfoSizeExA
#undef GetFileVersionInfoSizeExW
#undef VerFindFileA
#undef VerFindFileW
#undef VerInstallFileA
#undef VerInstallFileW
#undef VerLanguageNameA
#undef VerLanguageNameW
#undef VerQueryValueA
#undef VerQueryValueW

#include <cstdio>
#include <cstdarg>

static HMODULE g_realVersion = nullptr;
static FILE* g_log = nullptr;

static void EnsureLogOpen() {
    if (g_log) {
        return;
    }

    char tempPath[MAX_PATH]{};
    GetTempPathA(MAX_PATH, tempPath);

    char logPath[MAX_PATH]{};
    sprintf_s(logPath, "%sra3_version_proxy_log.txt", tempPath);

    fopen_s(&g_log, logPath, "a+");
}

static void Log(const char* fmt, ...) {
    EnsureLogOpen();

    if (!g_log) {
        return;
    }

    SYSTEMTIME st{};
    GetLocalTime(&st);

    fprintf(
        g_log,
        "[%02u:%02u:%02u.%03u] ",
        st.wHour,
        st.wMinute,
        st.wSecond,
        st.wMilliseconds
    );

    va_list args;
    va_start(args, fmt);
    vfprintf(g_log, fmt, args);
    va_end(args);

    fprintf(g_log, "\n");
    fflush(g_log);
}

static void EnsureRealVersionLoaded() {
    if (g_realVersion) {
        return;
    }

    wchar_t systemPath[MAX_PATH]{};
    GetSystemDirectoryW(systemPath, MAX_PATH);

    wchar_t versionPath[MAX_PATH]{};
    swprintf_s(versionPath, L"%s\\version.dll", systemPath);

    g_realVersion = LoadLibraryW(versionPath);

    if (g_realVersion) {
        Log("Loaded real version.dll from system directory.");
    } else {
        Log("ERROR: Failed to load real version.dll. Error=%lu", GetLastError());
    }
}

static FARPROC GetRealProc(const char* name) {
    EnsureRealVersionLoaded();

    if (!g_realVersion) {
        return nullptr;
    }

    FARPROC proc = GetProcAddress(g_realVersion, name);

    if (!proc) {
        Log("ERROR: Missing export in real version.dll: %s", name);
    }

    return proc;
}

template <typename T>
static T Real(const char* name) {
    return reinterpret_cast<T>(GetRealProc(name));
}

static DWORD WINAPI StartupThread(LPVOID) {
    Log("RA3 version.dll proxy loaded. PID=%lu", GetCurrentProcessId());

    MessageBoxA(
        nullptr,
        "RA3 version.dll proxy loaded!",
        "RA3 FPS Proxy",
        MB_OK | MB_ICONINFORMATION
    );

    return 0;
}

extern "C" __declspec(dllexport)
BOOL WINAPI GetFileVersionInfoA(LPCSTR fileName, DWORD handle, DWORD len, LPVOID data) {
    using Fn = BOOL(WINAPI*)(LPCSTR, DWORD, DWORD, LPVOID);
    auto fn = Real<Fn>("GetFileVersionInfoA");
    return fn ? fn(fileName, handle, len, data) : FALSE;
}

extern "C" __declspec(dllexport)
BOOL WINAPI GetFileVersionInfoW(LPCWSTR fileName, DWORD handle, DWORD len, LPVOID data) {
    using Fn = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
    auto fn = Real<Fn>("GetFileVersionInfoW");
    return fn ? fn(fileName, handle, len, data) : FALSE;
}

extern "C" __declspec(dllexport)
BOOL WINAPI GetFileVersionInfoExA(DWORD flags, LPCSTR fileName, DWORD handle, DWORD len, LPVOID data) {
    using Fn = BOOL(WINAPI*)(DWORD, LPCSTR, DWORD, DWORD, LPVOID);
    auto fn = Real<Fn>("GetFileVersionInfoExA");
    return fn ? fn(flags, fileName, handle, len, data) : FALSE;
}

extern "C" __declspec(dllexport)
BOOL WINAPI GetFileVersionInfoExW(DWORD flags, LPCWSTR fileName, DWORD handle, DWORD len, LPVOID data) {
    using Fn = BOOL(WINAPI*)(DWORD, LPCWSTR, DWORD, DWORD, LPVOID);
    auto fn = Real<Fn>("GetFileVersionInfoExW");
    return fn ? fn(flags, fileName, handle, len, data) : FALSE;
}

extern "C" __declspec(dllexport)
DWORD WINAPI GetFileVersionInfoSizeA(LPCSTR fileName, LPDWORD handle) {
    using Fn = DWORD(WINAPI*)(LPCSTR, LPDWORD);
    auto fn = Real<Fn>("GetFileVersionInfoSizeA");
    return fn ? fn(fileName, handle) : 0;
}

extern "C" __declspec(dllexport)
DWORD WINAPI GetFileVersionInfoSizeW(LPCWSTR fileName, LPDWORD handle) {
    using Fn = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
    auto fn = Real<Fn>("GetFileVersionInfoSizeW");
    return fn ? fn(fileName, handle) : 0;
}

extern "C" __declspec(dllexport)
DWORD WINAPI GetFileVersionInfoSizeExA(DWORD flags, LPCSTR fileName, LPDWORD handle) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCSTR, LPDWORD);
    auto fn = Real<Fn>("GetFileVersionInfoSizeExA");
    return fn ? fn(flags, fileName, handle) : 0;
}

extern "C" __declspec(dllexport)
DWORD WINAPI GetFileVersionInfoSizeExW(DWORD flags, LPCWSTR fileName, LPDWORD handle) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCWSTR, LPDWORD);
    auto fn = Real<Fn>("GetFileVersionInfoSizeExW");
    return fn ? fn(flags, fileName, handle) : 0;
}

extern "C" __declspec(dllexport)
BOOL WINAPI GetFileVersionInfoByHandle(DWORD flags, HANDLE file, DWORD handle, DWORD len, LPVOID data) {
    using Fn = BOOL(WINAPI*)(DWORD, HANDLE, DWORD, DWORD, LPVOID);
    auto fn = Real<Fn>("GetFileVersionInfoByHandle");
    return fn ? fn(flags, file, handle, len, data) : FALSE;
}

extern "C" __declspec(dllexport)
DWORD WINAPI VerFindFileA(
    DWORD flags,
    LPCSTR fileName,
    LPCSTR winDir,
    LPCSTR appDir,
    LPSTR curDir,
    PUINT curDirLen,
    LPSTR destDir,
    PUINT destDirLen
) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT, LPSTR, PUINT);
    auto fn = Real<Fn>("VerFindFileA");
    return fn ? fn(flags, fileName, winDir, appDir, curDir, curDirLen, destDir, destDirLen) : 0;
}

extern "C" __declspec(dllexport)
DWORD WINAPI VerFindFileW(
    DWORD flags,
    LPCWSTR fileName,
    LPCWSTR winDir,
    LPCWSTR appDir,
    LPWSTR curDir,
    PUINT curDirLen,
    LPWSTR destDir,
    PUINT destDirLen
) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT, LPWSTR, PUINT);
    auto fn = Real<Fn>("VerFindFileW");
    return fn ? fn(flags, fileName, winDir, appDir, curDir, curDirLen, destDir, destDirLen) : 0;
}

extern "C" __declspec(dllexport)
DWORD WINAPI VerInstallFileA(
    DWORD flags,
    LPCSTR srcFile,
    LPCSTR destFile,
    LPCSTR srcDir,
    LPCSTR destDir,
    LPCSTR curDir,
    LPSTR tmpFile,
    PUINT tmpFileLen
) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT);
    auto fn = Real<Fn>("VerInstallFileA");
    return fn ? fn(flags, srcFile, destFile, srcDir, destDir, curDir, tmpFile, tmpFileLen) : 0;
}

extern "C" __declspec(dllexport)
DWORD WINAPI VerInstallFileW(
    DWORD flags,
    LPCWSTR srcFile,
    LPCWSTR destFile,
    LPCWSTR srcDir,
    LPCWSTR destDir,
    LPCWSTR curDir,
    LPWSTR tmpFile,
    PUINT tmpFileLen
) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT);
    auto fn = Real<Fn>("VerInstallFileW");
    return fn ? fn(flags, srcFile, destFile, srcDir, destDir, curDir, tmpFile, tmpFileLen) : 0;
}

extern "C" __declspec(dllexport)
DWORD WINAPI VerLanguageNameA(DWORD lang, LPSTR buffer, DWORD size) {
    using Fn = DWORD(WINAPI*)(DWORD, LPSTR, DWORD);
    auto fn = Real<Fn>("VerLanguageNameA");
    return fn ? fn(lang, buffer, size) : 0;
}

extern "C" __declspec(dllexport)
DWORD WINAPI VerLanguageNameW(DWORD lang, LPWSTR buffer, DWORD size) {
    using Fn = DWORD(WINAPI*)(DWORD, LPWSTR, DWORD);
    auto fn = Real<Fn>("VerLanguageNameW");
    return fn ? fn(lang, buffer, size) : 0;
}

extern "C" __declspec(dllexport)
BOOL WINAPI VerQueryValueA(LPCVOID block, LPCSTR subBlock, LPVOID* buffer, PUINT len) {
    using Fn = BOOL(WINAPI*)(LPCVOID, LPCSTR, LPVOID*, PUINT);
    auto fn = Real<Fn>("VerQueryValueA");
    return fn ? fn(block, subBlock, buffer, len) : FALSE;
}

extern "C" __declspec(dllexport)
BOOL WINAPI VerQueryValueW(LPCVOID block, LPCWSTR subBlock, LPVOID* buffer, PUINT len) {
    using Fn = BOOL(WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);
    auto fn = Real<Fn>("VerQueryValueW");
    return fn ? fn(block, subBlock, buffer, len) : FALSE;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);

        HANDLE thread = CreateThread(nullptr, 0, StartupThread, nullptr, 0, nullptr);
        if (thread) {
            CloseHandle(thread);
        }
    }

    if (reason == DLL_PROCESS_DETACH) {
        if (g_log) {
            Log("version.dll proxy unloading.");
            fclose(g_log);
            g_log = nullptr;
        }

        if (g_realVersion) {
            FreeLibrary(g_realVersion);
            g_realVersion = nullptr;
        }
    }

    return TRUE;
}