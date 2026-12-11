// SAGE Overdrive in-game control panel. The overlay is opt-in, draws through
// the active D3D9 device immediately before Present, and restores all device
// state through a D3DSBT_ALL state block.
static LONG g_sageOverlayEnabled = 0;
static LONG g_sageOverlayVisible = 0;
static LONG g_sageOverlayTargetFps = 60;
static LONG g_sageOverlayPresentCount = 0;
static LONG g_sageOverlayMeasuredFpsMilli = 0;
static LONGLONG g_sageOverlayMeasureStart = 0;
static HWND g_sageOverlayWindow = nullptr;
static WNDPROC g_sageOverlayOldWndProc = nullptr;
static IDirect3DDevice9* g_sageOverlayFontDevice = nullptr;
static IDirect3DTexture9* g_sageOverlayFontTexture = nullptr;
static IDirect3DDevice9* g_sageOverlayDevice = nullptr;
static LONG g_sageOverlayFontStatus = 0;
static LONG g_sageOverlayMouseX = 0, g_sageOverlayMouseY = 0;
static LONG g_sageOverlayMouseDown = 0;
static LARGE_INTEGER g_sageOverlayQpcFrequency{};
static volatile LONG g_sageOverlayChordDown = 0;
static volatile LONG g_sageOverlayReloadChordDown = 0;
static volatile LONG g_sageOverlayRestartRequired = 0;
static ULONGLONG g_sageOverlayConfigCheckTick = 0;
static ULONGLONG g_sageOverlayConfigPendingTick = 0;
static WIN32_FILE_ATTRIBUTE_DATA g_sageOverlayConfigObserved{};
static WIN32_FILE_ATTRIBUTE_DATA g_sageOverlayConfigPending{};
static bool g_sageOverlayConfigObservedValid = false;
static bool g_sageOverlayConfigPendingValid = false;
static bool g_sageOverlayWndProcAttached = false;

static constexpr int SAGE_OVERLAY_FONT_W = 16;
static constexpr int SAGE_OVERLAY_FONT_H = 24;
static constexpr int SAGE_OVERLAY_FONT_COLS = 16;
static constexpr int SAGE_OVERLAY_FONT_ROWS = 6;
static constexpr int SAGE_OVERLAY_FONT_TEX_W = SAGE_OVERLAY_FONT_W * SAGE_OVERLAY_FONT_COLS;
static constexpr int SAGE_OVERLAY_FONT_TEX_H = SAGE_OVERLAY_FONT_H * SAGE_OVERLAY_FONT_ROWS;
static uint32_t g_sageOverlayFontDib[SAGE_OVERLAY_FONT_TEX_W * SAGE_OVERLAY_FONT_TEX_H]{};

struct SageOverlayVertex {
    float x, y, z, rhw;
    D3DCOLOR color;
    float u, v;
};

struct SageOverlayLayout {
    float x, y, w, h, scale;
    float fps30x, fps60x, fpsY, buttonW, buttonH;
    float speedY, resetY;
    LONG viewportW, viewportH;
};

static LRESULT CALLBACK SageOverlayWndProc(HWND hwnd,UINT message,WPARAM wParam,LPARAM lParam);

static SageOverlayLayout SageOverlayGetLayout(IDirect3DDevice9* device) {
    D3DVIEWPORT9 vp{};
    if (device) device->GetViewport(&vp);
    const LONG vw = vp.Width > 0 ? static_cast<LONG>(vp.Width) : 1280;
    const LONG vh = vp.Height > 0 ? static_cast<LONG>(vp.Height) : 720;
    const float scale = (std::max)(0.75f, (std::min)(2.0f,
        (std::min)(static_cast<float>(vw) / 1280.0f, static_cast<float>(vh) / 720.0f)));
    SageOverlayLayout l{};
    l.scale = scale;
    l.w = 352.0f * scale;
    l.h = 330.0f * scale;
    l.x = static_cast<float>(vw) - l.w - 24.0f * scale;
    l.y = 24.0f * scale;
    l.fpsY = l.y + 90.0f * scale;
    l.buttonW = 92.0f * scale;
    l.buttonH = 30.0f * scale;
    l.fps30x = l.x + 136.0f * scale;
    l.fps60x = l.fps30x + l.buttonW + 8.0f * scale;
    l.speedY = l.y + 158.0f * scale;
    l.resetY = l.y + 242.0f * scale;
    l.viewportW = vw;
    l.viewportH = vh;
    return l;
}

static bool SageOverlayPointInPanel(IDirect3DDevice9* device, LONG x, LONG y) {
    const auto l = SageOverlayGetLayout(device);
    return x >= l.x && x <= l.x + l.w && y >= l.y && y <= l.y + l.h;
}

static bool SageOverlayCanSetFps() {
    return sage_overlay_policy::CanChangeFps(IsUprisingProfile()?sage_overlay_policy::EngineProfile::Ra3Uprising11:
        (g_addr.gameLogicUpdateFunc==0x00521E90?sage_overlay_policy::EngineProfile::Ra3Retail113:sage_overlay_policy::EngineProfile::Other),
        InterlockedCompareExchange(&g_uprisingCoreReady, 0, 0) == 1,
        InterlockedCompareExchange(&g_uprisingCoreActive, 0, 0) == 1);
}

static sage_overlay_policy::EngineProfile SageOverlayEngineProfile() {
    return IsUprisingProfile()?sage_overlay_policy::EngineProfile::Ra3Uprising11:
        (g_addr.gameLogicUpdateFunc==0x00521E90?sage_overlay_policy::EngineProfile::Ra3Retail113:
            sage_overlay_policy::EngineProfile::Other);
}

static bool SageOverlaySameFileStamp(const WIN32_FILE_ATTRIBUTE_DATA& a,
        const WIN32_FILE_ATTRIBUTE_DATA& b) {
    return a.ftLastWriteTime.dwHighDateTime==b.ftLastWriteTime.dwHighDateTime &&
        a.ftLastWriteTime.dwLowDateTime==b.ftLastWriteTime.dwLowDateTime &&
        a.nFileSizeHigh==b.nFileSizeHigh && a.nFileSizeLow==b.nFileSizeLow;
}

static void SageOverlayAttachWindowProc(bool attach) {
    if (!g_sageOverlayWindow) return;
    if (attach && !g_sageOverlayWndProcAttached) {
        SetLastError(0);
        g_sageOverlayOldWndProc=reinterpret_cast<WNDPROC>(SetWindowLongPtrA(g_sageOverlayWindow,
            GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(&SageOverlayWndProc)));
        if (!g_sageOverlayOldWndProc && GetLastError()) {
            Log("SAGE overlay input unavailable: window procedure subclass failed error=%lu",GetLastError());
            return;
        }
        g_sageOverlayWndProcAttached=true;
    } else if (!attach && g_sageOverlayWndProcAttached) {
        SetWindowLongPtrA(g_sageOverlayWindow,GWLP_WNDPROC,
            reinterpret_cast<LONG_PTR>(g_sageOverlayOldWndProc));
        g_sageOverlayOldWndProc=nullptr;
        g_sageOverlayWndProcAttached=false;
        InterlockedExchange(&g_sageOverlayMouseDown,0);
        if (GetCapture()==g_sageOverlayWindow) ReleaseCapture();
    }
}

static void SageOverlayApplyTargetFps(int fps, bool persist) {
    if (!sage_overlay_policy::IsSupportedFpsTarget(fps) || !SageOverlayCanSetFps()) return;
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&g_presentFrameGateFps), fps);
    InterlockedExchange(&g_sageOverlayTargetFps, fps);
    // The native-core phase clock remains at 30 Hz. Only the Present gate is
    // changed, so this control cannot speed up gameplay.
    InterlockedExchange(&g_presentFrameGate, 1);
    if (persist) {
        char value[8]{};
        sprintf_s(value, "%d", fps);
        if (g_iniPath[0]) WritePrivateProfileStringA("patch", "present_frame_gate_fps", value, g_iniPath);
    }
    Log("SAGE overlay FPS target %s to %d; Uprising native-core clock remains 30 Hz",
        persist?"changed":"hot-reloaded",fps);
}

static void SageOverlaySetTargetFps(int fps) {
    SageOverlayApplyTargetFps(fps,true);
}

static void SageOverlayReloadConfig(bool force, IDirect3DDevice9* device=nullptr) {
    if (!g_iniPath[0]) return;
    if (device && device!=g_sageOverlayDevice) {
        if (g_sageOverlayDevice) g_sageOverlayDevice->Release();
        g_sageOverlayDevice=device;
        g_sageOverlayDevice->AddRef();
    }
    WIN32_FILE_ATTRIBUTE_DATA stamp{};
    if (!GetFileAttributesExA(g_iniPath,GetFileExInfoStandard,&stamp)) return;
    if (!force && g_sageOverlayConfigObservedValid &&
        SageOverlaySameFileStamp(stamp,g_sageOverlayConfigObserved)) return;

    const int rawPreset=IniInt("fps_preset",g_selectedFpsPreset);
    const int requestedPreset=NormalizeFpsPreset(rawPreset);
    const int fallback=requestedPreset==30||requestedPreset==60?requestedPreset:30;
    const int requestedTarget=IniInt("present_frame_gate_fps",fallback);
    const bool overlayEnabled=IniInt("sage_overlay",0)!=0;
    const auto decision=sage_overlay_policy::DecideHotReload(overlayEnabled,requestedTarget,
        requestedPreset,g_selectedFpsPreset,SageOverlayEngineProfile(),
        InterlockedCompareExchange(&g_uprisingCoreReady,0,0)==1,
        InterlockedCompareExchange(&g_uprisingCoreActive,0,0)==1);

    const bool wasEnabled=InterlockedCompareExchange(&g_sageOverlayEnabled,0,0)!=0;
    InterlockedExchange(&g_sageOverlayEnabled,decision.overlayEnabled?1:0);
    if (decision.overlayEnabled) SageOverlayAttachWindowProc(true);
    else {
        SageOverlayAttachWindowProc(false);
        InterlockedExchange(&g_sageOverlayVisible,0);
        InterlockedExchange(&g_sageOverlayChordDown,0);
        InterlockedExchange(&g_sageOverlayReloadChordDown,0);
    }

    InterlockedExchange(&g_sageOverlayTargetFps,decision.fpsTarget);
    InterlockedExchange(&g_sageOverlayRestartRequired,decision.restartRequired?1:0);
    if (decision.applyFpsTarget && decision.fpsTarget!=g_presentFrameGateFps)
        SageOverlayApplyTargetFps(decision.fpsTarget,false);
    if (!wasEnabled && decision.overlayEnabled)
        Log("SAGE overlay hot-reload enabled; Ctrl+O toggles panel");
    else if (wasEnabled && !decision.overlayEnabled)
        Log("SAGE overlay hot-reload disabled");
    if (decision.restartRequired)
        Log("SAGE config changed fps_preset=%d; profile/hook selection still requires game restart (live-safe settings reloaded)",rawPreset);

    g_sageOverlayConfigObserved=stamp;
    g_sageOverlayConfigObservedValid=true;
    g_sageOverlayConfigPendingValid=false;
    Log("SAGE live config reloaded: overlay=%d requestedPresentFps=%d presentControl=%s",
        decision.overlayEnabled?1:0,decision.fpsTarget,decision.applyFpsTarget?"applied":"locked");
}

static void SageOverlayPollConfigReload(IDirect3DDevice9* device) {
    const ULONGLONG now=GetTickCount64();
    if (now-g_sageOverlayConfigCheckTick<250) return;
    g_sageOverlayConfigCheckTick=now;
    if (!g_iniPath[0]) return;
    WIN32_FILE_ATTRIBUTE_DATA stamp{};
    if (!GetFileAttributesExA(g_iniPath,GetFileExInfoStandard,&stamp)) return;
    if (g_sageOverlayConfigObservedValid &&
        SageOverlaySameFileStamp(stamp,g_sageOverlayConfigObserved)) {
        g_sageOverlayConfigPendingValid=false;
        return;
    }
    if (!g_sageOverlayConfigPendingValid ||
        !SageOverlaySameFileStamp(stamp,g_sageOverlayConfigPending)) {
        g_sageOverlayConfigPending=stamp;
        g_sageOverlayConfigPendingValid=true;
        g_sageOverlayConfigPendingTick=now;
        return;
    }
    // Require an unchanged file stamp for two polls to avoid applying a partial write.
    if (now-g_sageOverlayConfigPendingTick>=250) SageOverlayReloadConfig(true,device);
}

static void SageOverlayMeasurePresent(bool success) {
    if (!success || !InterlockedCompareExchange(&g_sageOverlayEnabled, 0, 0)) return;
    InterlockedIncrement(&g_sageOverlayPresentCount);
    LARGE_INTEGER now{};
    if (!QueryPerformanceFrequency(&g_sageOverlayQpcFrequency) ||
        !QueryPerformanceCounter(&now) || g_sageOverlayQpcFrequency.QuadPart <= 0) return;
    if (!g_sageOverlayMeasureStart) {
        InterlockedExchange64(&g_sageOverlayMeasureStart, now.QuadPart);
        return;
    }
    const LONGLONG start = InterlockedCompareExchange64(&g_sageOverlayMeasureStart, 0, 0);
    const LONGLONG elapsed = now.QuadPart - start;
    if (elapsed < g_sageOverlayQpcFrequency.QuadPart) return;
    const LONG count = InterlockedExchange(&g_sageOverlayPresentCount, 0);
    const LONG milli = static_cast<LONG>((static_cast<double>(count) *
        g_sageOverlayQpcFrequency.QuadPart * 1000.0) / elapsed);
    InterlockedExchange(&g_sageOverlayMeasuredFpsMilli, milli);
    InterlockedExchange64(&g_sageOverlayMeasureStart, now.QuadPart);
}

static bool SageOverlayCreateFont(IDirect3DDevice9* device) {
    if (!device) return false;
    if (g_sageOverlayFontDevice == device && g_sageOverlayFontTexture)
        return true;
    if (g_sageOverlayFontTexture) { g_sageOverlayFontTexture->Release(); g_sageOverlayFontTexture = nullptr; }
    if (g_sageOverlayFontDevice) { g_sageOverlayFontDevice->Release(); g_sageOverlayFontDevice = nullptr; }

    HDC screen = GetDC(nullptr);
    if (!screen) return false;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = SAGE_OVERLAY_FONT_TEX_W;
    bmi.bmiHeader.biHeight = -SAGE_OVERLAY_FONT_TEX_H;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* dibBits = nullptr;
    HBITMAP dib = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
    HDC dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    if (!dib || !dc || !dibBits) {
        if (dib) DeleteObject(dib);
        if (dc) DeleteDC(dc);
        return false;
    }
    HGDIOBJ oldBitmap = SelectObject(dc, dib);
    memset(dibBits, 0, SAGE_OVERLAY_FONT_TEX_W * SAGE_OVERLAY_FONT_TEX_H * 4);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    HFONT font = CreateFontA(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, "Segoe UI");
    if(!font) {
        SelectObject(dc,oldBitmap);DeleteDC(dc);DeleteObject(dib);return false;
    }
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    if (font) {
        for (int c = 32; c < 128; ++c) {
            const int i = c - 32;
            const int col = i % SAGE_OVERLAY_FONT_COLS;
            const int row = i / SAGE_OVERLAY_FONT_COLS;
            TextOutA(dc, col * SAGE_OVERLAY_FONT_W + 1, row * SAGE_OVERLAY_FONT_H + 2,
                reinterpret_cast<const char*>(&c), 1);
        }
    }
    memcpy(g_sageOverlayFontDib, dibBits,
        sizeof(g_sageOverlayFontDib));
    if (oldFont) SelectObject(dc, oldFont);
    if (font) DeleteObject(font);
    SelectObject(dc, oldBitmap);
    DeleteDC(dc);
    DeleteObject(dib);

    if (FAILED(device->CreateTexture(SAGE_OVERLAY_FONT_TEX_W, SAGE_OVERLAY_FONT_TEX_H, 1,
            0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_sageOverlayFontTexture, nullptr)))
        return false;
    D3DLOCKED_RECT lock{};
    if (FAILED(g_sageOverlayFontTexture->LockRect(0, &lock, nullptr, 0))) {
        g_sageOverlayFontTexture->Release(); g_sageOverlayFontTexture = nullptr;
        return false;
    }
    for (int y = 0; y < SAGE_OVERLAY_FONT_TEX_H; ++y) {
        auto* dst = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(lock.pBits) + y * lock.Pitch);
        const auto* src = g_sageOverlayFontDib + y * SAGE_OVERLAY_FONT_TEX_W;
        for (int x = 0; x < SAGE_OVERLAY_FONT_TEX_W; ++x) {
            const uint32_t bgr = src[x];
            const uint8_t b = static_cast<uint8_t>(bgr & 0xFF);
            const uint8_t g = static_cast<uint8_t>((bgr >> 8) & 0xFF);
            const uint8_t r = static_cast<uint8_t>((bgr >> 16) & 0xFF);
            const uint8_t alpha = (std::max)(r, (std::max)(g, b));
            dst[x] = (static_cast<uint32_t>(alpha) << 24) | 0x00FFFFFF;
        }
    }
    g_sageOverlayFontTexture->UnlockRect(0);
    g_sageOverlayFontDevice = device;
    g_sageOverlayFontDevice->AddRef();
    InterlockedExchange(&g_sageOverlayFontStatus, 1);
    return true;
}

static SageOverlayVertex g_sageOverlayVertices[32768];
static size_t g_sageOverlayVertexCount = 0;
static SageOverlayVertex g_sageOverlayTextVertices[24576];
static size_t g_sageOverlayTextVertexCount = 0;

static void SageOverlayAddRect(float x, float y, float w, float h, D3DCOLOR color) {
    if (g_sageOverlayVertexCount + 6 > _countof(g_sageOverlayVertices)) return;
    const SageOverlayVertex a{x,y,0,1,color,0,0};
    const SageOverlayVertex b{x+w,y,0,1,color,0,0};
    const SageOverlayVertex c{x+w,y+h,0,1,color,0,0};
    const SageOverlayVertex d{x,y+h,0,1,color,0,0};
    auto* v = g_sageOverlayVertices + g_sageOverlayVertexCount;
    v[0]=a;v[1]=b;v[2]=c;v[3]=a;v[4]=c;v[5]=d;
    g_sageOverlayVertexCount += 6;
}

static void SageOverlayAddText(float x, float y, float height, const char* text, D3DCOLOR color) {
    if (!text || !height) return;
    const float glyphW = height * 0.62f;
    const float glyphH = height;
    const float cellU = 1.0f / SAGE_OVERLAY_FONT_COLS;
    const float cellV = 1.0f / SAGE_OVERLAY_FONT_ROWS;
    const float padU = 0.5f / SAGE_OVERLAY_FONT_TEX_W;
    const float padV = 0.5f / SAGE_OVERLAY_FONT_TEX_H;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p; ++p) {
        const unsigned char ch = (*p >= 32 && *p < 128) ? *p : static_cast<unsigned char>('?');
        const int index = ch - 32;
        const int col = index % SAGE_OVERLAY_FONT_COLS;
        const int row = index / SAGE_OVERLAY_FONT_COLS;
        const float u0 = col * cellU + padU, v0 = row * cellV + padV;
        const float u1 = (col+1) * cellU - padU, v1 = (row+1) * cellV - padV;
        if (ch != ' ' && g_sageOverlayTextVertexCount + 6 <= _countof(g_sageOverlayTextVertices)) {
            const float gx=x, gy=y;
            const SageOverlayVertex a{gx,gy,0,1,color,u0,v0};
            const SageOverlayVertex b{gx+glyphW,gy,0,1,color,u1,v0};
            const SageOverlayVertex c{gx+glyphW,gy+glyphH,0,1,color,u1,v1};
            const SageOverlayVertex d{gx,gy+glyphH,0,1,color,u0,v1};
            auto* v = g_sageOverlayTextVertices + g_sageOverlayTextVertexCount;
            v[0]=a;v[1]=b;v[2]=c;v[3]=a;v[4]=c;v[5]=d;
            g_sageOverlayTextVertexCount += 6;
        }
        x += glyphW;
    }
}

static void SageOverlayDraw(IDirect3DDevice9* device) {
    SageOverlayPollConfigReload(device);
    // The game reads keyboard input through APIs that may bypass WM_KEYDOWN.
    // Poll the foreground chord from the known engine Present route instead.
    if (InterlockedCompareExchange(&g_sageOverlayEnabled,0,0) && g_sageOverlayWindow) {
        if (GetForegroundWindow()==g_sageOverlayWindow) {
            const bool ctrl=(GetAsyncKeyState(VK_CONTROL)&0x8000)!=0;
            const bool shift=(GetAsyncKeyState(VK_SHIFT)&0x8000)!=0;
            const bool key=(GetAsyncKeyState('O')&0x8000)!=0;
            const bool reloadKey=(GetAsyncKeyState('R')&0x8000)!=0;
            const LONG reloadDown=(ctrl&&shift&&reloadKey)?1:0;
            const LONG wasReloadDown=InterlockedExchange(&g_sageOverlayReloadChordDown,reloadDown);
            if (reloadDown && !wasReloadDown) {
                SageOverlayReloadConfig(true,device);
                Log("SAGE live config reload requested by foreground Ctrl+Shift+R");
            }
            const LONG down=(ctrl&&key)?1:0;
            const LONG wasDown=InterlockedExchange(&g_sageOverlayChordDown,down);
            if (down && !wasDown) {
                const LONG visible=InterlockedCompareExchange(&g_sageOverlayVisible,0,0);
                InterlockedExchange(&g_sageOverlayVisible,visible?0:1);
                Log("SAGE overlay toggled by foreground Ctrl+O poll; visible=%d",visible?0:1);
            }
        } else {
            InterlockedExchange(&g_sageOverlayChordDown,0);
            InterlockedExchange(&g_sageOverlayReloadChordDown,0);
        }
    }
    if (!device || !InterlockedCompareExchange(&g_sageOverlayEnabled,0,0) ||
        !InterlockedCompareExchange(&g_sageOverlayVisible,0,0)) return;
    if (!SageOverlayCreateFont(device)) {
        if (!InterlockedExchange(&g_sageOverlayFontStatus,-1))
            Log("SAGE overlay renderer unavailable: GDI atlas or D3D9 texture creation failed");
        return;
    }
    D3DVIEWPORT9 vp{};
    if (FAILED(device->GetViewport(&vp)) || !vp.Width || !vp.Height) return;
    const auto l = SageOverlayGetLayout(device);
    const float ox = static_cast<float>(vp.X), oy = static_cast<float>(vp.Y);
    const float s = l.scale;
    const D3DCOLOR bg = D3DCOLOR_ARGB(232, 9, 20, 29);
    const D3DCOLOR section = D3DCOLOR_ARGB(245, 14, 31, 43);
    const D3DCOLOR cyan = D3DCOLOR_ARGB(255, 56, 218, 235);
    const D3DCOLOR muted = D3DCOLOR_ARGB(255, 133, 165, 180);
    const D3DCOLOR white = D3DCOLOR_ARGB(255, 232, 243, 248);
    const D3DCOLOR disabled = D3DCOLOR_ARGB(255, 91, 111, 123);
    const bool fpsEnabled=SageOverlayCanSetFps();

    g_sageOverlayVertexCount = 0;
    SageOverlayAddRect(ox+l.x, oy+l.y, l.w, l.h, bg);
    SageOverlayAddRect(ox+l.x, oy+l.y, l.w, 3*s, cyan);
    SageOverlayAddRect(ox+l.x+14*s, oy+l.y+70*s, l.w-28*s, 1*s, D3DCOLOR_ARGB(110,70,112,132));
    SageOverlayAddRect(ox+l.fps30x, oy+l.fpsY, l.buttonW, l.buttonH,
        fpsEnabled && g_sageOverlayTargetFps==30 ? D3DCOLOR_ARGB(255,21,91,108) : section);
    SageOverlayAddRect(ox+l.fps60x, oy+l.fpsY, l.buttonW, l.buttonH,
        fpsEnabled && g_sageOverlayTargetFps==60 ? D3DCOLOR_ARGB(255,21,91,108) : section);
    SageOverlayAddRect(ox+l.fps30x, oy+l.fpsY, l.buttonW, 1*s, fpsEnabled?cyan:disabled);
    SageOverlayAddRect(ox+l.fps60x, oy+l.fpsY, l.buttonW, 1*s, fpsEnabled?cyan:disabled);
    SageOverlayAddRect(ox+l.x+16*s, oy+l.speedY+18*s, l.w-32*s, 5*s, D3DCOLOR_ARGB(255,49,66,77));
    SageOverlayAddRect(ox+l.x+16*s, oy+l.speedY+18*s, l.w-32*s, 1*s, D3DCOLOR_ARGB(255,87,112,126));
    const float tickW=(l.w-32*s)/6.0f;
    for(int i=0;i<7;++i)
        SageOverlayAddRect(ox+l.x+16*s+tickW*i-1*s, oy+l.speedY+14*s, 2*s, 13*s, disabled);
    SageOverlayAddRect(ox+l.x+14*s, oy+l.resetY, l.w-28*s, 29*s, section);
    SageOverlayAddRect(ox+l.x, oy+l.h+l.y-29*s, l.w, 1*s, D3DCOLOR_ARGB(90,70,112,132));

    static LONG drawFailureLogged = 0;
    if (SUCCEEDED(device->BeginScene())) {
        IDirect3DStateBlock9* state=nullptr;
        if (SUCCEEDED(device->CreateStateBlock(D3DSBT_ALL,&state)) && state && SUCCEEDED(state->Capture())) {
            device->SetVertexShader(nullptr);
            device->SetPixelShader(nullptr);
            device->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1);
            device->SetRenderState(D3DRS_ZENABLE,FALSE);
            device->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);
            device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
            device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
            device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);
            device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
            device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
            device->SetRenderState(D3DRS_LIGHTING,FALSE);
            device->SetRenderState(D3DRS_FOGENABLE,FALSE);
            device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);
            device->SetTexture(0,nullptr);
            device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);
            device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
            device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);
            device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE);
            device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT);
            device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
            device->SetSamplerState(0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
            device->SetSamplerState(0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
            if(g_sageOverlayVertexCount)
                device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,static_cast<UINT>(g_sageOverlayVertexCount/3),
                    g_sageOverlayVertices,sizeof(SageOverlayVertex));

            char measured[64]{};
            const LONG fpsMilli=InterlockedCompareExchange(&g_sageOverlayMeasuredFpsMilli,0,0);
            if(fpsMilli>0) sprintf_s(measured,"SUCCESSFUL PRESENTS  %.1f FPS",fpsMilli/1000.0);
            else strcpy_s(measured,"SUCCESSFUL PRESENTS  measuring...");
            char engine[64]{};
            if(IsUprisingProfile()) strcpy_s(engine,"RED ALERT 3: UPRISING 1.1");
            else if(g_addr.gameLogicUpdateFunc==0x00521E90) strcpy_s(engine,"RED ALERT 3 1.13");
            else strcpy_s(engine,"SAGE ENGINE PROFILE");
            char target[64]{};
            const LONG targetFps=InterlockedCompareExchange(&g_sageOverlayTargetFps,0,0);
            if(InterlockedCompareExchange(&g_sageOverlayRestartRequired,0,0))
                sprintf_s(target,"TARGET FPS  %ld  (profile restart needed)",targetFps);
            else if(SageOverlayCanSetFps()) sprintf_s(target,"TARGET FPS  %ld",targetFps);
            else if(IsUprisingProfile()) sprintf_s(target,"TARGET FPS  %d  (restart for change)",g_selectedFpsPreset);
            else sprintf_s(target,"TARGET FPS  %d  (profile locked)",g_selectedFpsPreset);

            g_sageOverlayTextVertexCount=0;
            const float tx=ox+l.x+16*s, ty=oy+l.y+14*s, fh=13*s, line=22*s;
            SageOverlayAddText(tx,ty,16*s,"SAGE OVERDRIVE",cyan);
            SageOverlayAddText(tx,ty+line,10*s,engine,muted);
            SageOverlayAddText(tx,ty+82*s,12*s,"PRESENTATION RATE",white);
            SageOverlayAddText(ox+l.fps30x+25*s,oy+l.fpsY+8*s,12*s,"30 FPS",fpsEnabled?white:disabled);
            SageOverlayAddText(ox+l.fps60x+25*s,oy+l.fpsY+8*s,12*s,"60 FPS",fpsEnabled?white:disabled);
            SageOverlayAddText(tx,oy+l.fpsY+36*s,10*s,target,muted);
            SageOverlayAddText(tx,oy+l.speedY,12*s,"GAME SPEED",white);
            SageOverlayAddText(tx,oy+l.speedY+64*s,10*s,"Current: unavailable; controls locked",disabled);
            const char* stops[]={"0.50","0.75","1.00","1.25","1.50","1.75","2.00"};
            for(int i=0;i<7;++i) {
                const float px=ox+l.x+12*s+tickW*i-10*s;
                SageOverlayAddText(px,oy+l.speedY+38*s,8*s,stops[i],disabled);
            }
            SageOverlayAddText(tx,oy+l.resetY+8*s,10*s,"RELOAD LIVE SETTINGS  (CTRL+SHIFT+R)",white);
            SageOverlayAddText(tx,oy+l.y+l.h-19*s,9*s,"CTRL+O TO CLOSE",muted);
            SageOverlayAddText(tx,oy+l.y+l.h-48*s,10*s,measured,cyan);
            device->SetTexture(0,g_sageOverlayFontTexture);
            device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
            device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
            device->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
            device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);
            device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);
            device->SetTextureStageState(0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE);
            if(g_sageOverlayTextVertexCount)
                device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,static_cast<UINT>(g_sageOverlayTextVertexCount/3),
                    g_sageOverlayTextVertices,sizeof(SageOverlayVertex));
            state->Apply();
            state->Release();
        } else {
            if(state) state->Release();
            if(!InterlockedExchange(&drawFailureLogged,1))
                Log("SAGE overlay draw unavailable: D3D9 state-block capture failed");
        }
        device->EndScene();
    } else if(!InterlockedExchange(&drawFailureLogged,1)) {
        Log("SAGE overlay draw unavailable: BeginScene failed at engine Present boundary");
    }
}

static void SageOverlayOnClick(LONG x,LONG y) {
    if(!g_sageOverlayDevice)return;
    const auto l=SageOverlayGetLayout(g_sageOverlayDevice);
    if(y>=l.fpsY && y<=l.fpsY+l.buttonH) {
        if(x>=l.fps30x && x<=l.fps30x+l.buttonW) SageOverlaySetTargetFps(30);
        else if(x>=l.fps60x && x<=l.fps60x+l.buttonW) SageOverlaySetTargetFps(60);
    }
    if(y>=l.resetY && y<=l.resetY+29.0f*l.scale &&
       x>=l.x+14.0f*l.scale && x<=l.x+l.w-14.0f*l.scale) {
        SageOverlayReloadConfig(true,g_sageOverlayDevice);
    }
}

static bool SageOverlayMapMouse(LPARAM lp,LONG* x,LONG* y) {
    if(!g_sageOverlayWindow || !g_sageOverlayDevice)return false;
    RECT client{};
    if(!GetClientRect(g_sageOverlayWindow,&client))return false;
    const LONG cw=client.right-client.left,ch=client.bottom-client.top;
    if(cw<=0 || ch<=0)return false;
    const auto l=SageOverlayGetLayout(g_sageOverlayDevice);
    *x=static_cast<LONG>(static_cast<double>(static_cast<short>(LOWORD(lp)))*l.viewportW/cw);
    *y=static_cast<LONG>(static_cast<double>(static_cast<short>(HIWORD(lp)))*l.viewportH/ch);
    InterlockedExchange(&g_sageOverlayMouseX,*x);
    InterlockedExchange(&g_sageOverlayMouseY,*y);
    return true;
}

static LRESULT CALLBACK SageOverlayWndProc(HWND hwnd,UINT message,WPARAM wParam,LPARAM lParam) {
    const bool visible=InterlockedCompareExchange(&g_sageOverlayVisible,0,0)!=0;
    if(visible && (message==WM_MOUSEMOVE || message==WM_LBUTTONDOWN || message==WM_LBUTTONUP ||
       message==WM_RBUTTONDOWN || message==WM_RBUTTONUP || message==WM_MBUTTONDOWN || message==WM_MBUTTONUP)) {
        LONG x=0,y=0;
        if(SageOverlayMapMouse(lParam,&x,&y)) {
            const bool over=SageOverlayPointInPanel(g_sageOverlayDevice,x,y);
            if(message==WM_LBUTTONDOWN && over) {
                InterlockedExchange(&g_sageOverlayMouseDown,1);
                SetCapture(hwnd);
                return 0;
            }
            if(message==WM_LBUTTONUP && InterlockedCompareExchange(&g_sageOverlayMouseDown,0,0)==1) {
                InterlockedExchange(&g_sageOverlayMouseDown,0);
                if(over) SageOverlayOnClick(x,y);
                if(GetCapture()==hwnd) ReleaseCapture();
                return 0;
            }
            if(over && (message==WM_RBUTTONDOWN || message==WM_MBUTTONDOWN)) {
                InterlockedExchange(&g_sageOverlayMouseDown,2);
                SetCapture(hwnd);
                return 0;
            }
            if((message==WM_RBUTTONUP || message==WM_MBUTTONUP) &&
               InterlockedCompareExchange(&g_sageOverlayMouseDown,0,0)==2) {
                InterlockedExchange(&g_sageOverlayMouseDown,0);
                if(GetCapture()==hwnd) ReleaseCapture();
                return 0;
            }
            if(over && (message==WM_RBUTTONUP || message==WM_MBUTTONUP)) return 0;
            if(message==WM_MOUSEMOVE && over)return 0;
        }
    }
    if(visible && message==WM_MOUSEWHEEL) {
        POINT point{static_cast<short>(LOWORD(lParam)),static_cast<short>(HIWORD(lParam))};
        if(ScreenToClient(hwnd,&point)) {
            const LPARAM client=MAKELPARAM(static_cast<WORD>(point.x),static_cast<WORD>(point.y));
            LONG x=0,y=0;
            if(SageOverlayMapMouse(client,&x,&y) && SageOverlayPointInPanel(g_sageOverlayDevice,x,y)) return 0;
        }
    }
    if(message==WM_CAPTURECHANGED) InterlockedExchange(&g_sageOverlayMouseDown,0);
    if(g_sageOverlayOldWndProc) return CallWindowProcA(g_sageOverlayOldWndProc,hwnd,message,wParam,lParam);
    return DefWindowProcA(hwnd,message,wParam,lParam);
}

static void SageOverlayOnDeviceCreated(HWND window,IDirect3DDevice9* device) {
    if(window && window!=g_sageOverlayWindow) {
        if(g_sageOverlayWindow && g_sageOverlayWndProcAttached) {
            SetWindowLongPtrA(g_sageOverlayWindow,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(g_sageOverlayOldWndProc));
            g_sageOverlayWndProcAttached=false;
            g_sageOverlayOldWndProc=nullptr;
        }
        g_sageOverlayWindow=window;
    }
    if(device && g_sageOverlayDevice!=device) {
        if(g_sageOverlayDevice)g_sageOverlayDevice->Release();
        g_sageOverlayDevice=device;g_sageOverlayDevice->AddRef();
    }
    SageOverlayReloadConfig(true,device);
    Log("SAGE overlay %s; hotkey=foreground Ctrl+O state poll on Present; fpsControl=%s speedControl=UNAVAILABLE",
        window&&g_sageOverlayWndProcAttached?"READY":"PARTIAL",
        SageOverlayCanSetFps()?"Uprising verified native-core / Present gate":"profile locked");
}

