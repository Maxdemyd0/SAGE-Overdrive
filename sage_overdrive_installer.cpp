#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <shellapi.h>
#include <userenv.h>
#include "ra3_stable_install.h"

#include <filesystem>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

namespace {

constexpr int kGameCount = 5;
constexpr int IDC_INSTALL = 1001;
constexpr int IDC_CANCEL = 1002;
constexpr int IDC_PYTHON_CHECK = 1003;
constexpr int IDC_COMPLETE_CLOSE = 1101;
constexpr int IDC_COMPLETE_RESTART = 1102;
constexpr int IDC_BASE_CHECK = 2000;
constexpr int IDC_BASE_EDIT = 3000;
constexpr int IDC_BASE_BROWSE = 4000;

struct GameSpec {
    const wchar_t* name;
    const wchar_t* defaultExe;
    const wchar_t* expectedExe;
    const wchar_t* targetSubdir;
    HWND check{};
    HWND edit{};
    HWND browse{};
};

GameSpec g_games[kGameCount] = {
    {
        L"Command & Conquer: Red Alert 3",
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Command and Conquer Red Alert 3\\RA3.exe",
        L"RA3.exe",
        L"Data"
    },
    {
        L"Command & Conquer: Red Alert 3 - Uprising",
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Command and Conquer Red Alert 3 Uprising\\RA3EP1.exe",
        L"RA3EP1.exe",
        L"Data"
    },
    {
        L"Command & Conquer 3: Tiberium Wars",
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Command and Conquer 3 Tiberium Wars\\CNC3.exe",
        L"CNC3.exe",
        L""
    },
    {
        L"Command & Conquer 3: Kane's Wrath",
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Command and Conquer 3 - Kane's Wrath\\CNC3EP1.exe",
        L"CNC3EP1.exe",
        L""
    },
    {
        L"Command & Conquer 4: Tiberian Twilight",
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Command and Conquer 4 Tiberian Twilight\\CNC4.exe",
        L"CNC4.exe",
        L"Data"
    },
};

HINSTANCE g_instance{};
HFONT g_font{};
HWND g_pythonCheck{};
HWND g_pythonStatus{};
bool g_pythonTkAvailable = false;

std::wstring GetWindowTextString(HWND hwnd) {
    int len = GetWindowTextLengthW(hwnd);
    std::wstring text(static_cast<size_t>(len) + 1, L'\0');
    if (len > 0) {
        GetWindowTextW(hwnd, text.data(), len + 1);
    }
    text.resize(static_cast<size_t>(len));
    return text;
}

std::wstring Widen(const std::string& text) {
    if (text.empty()) {
        return {};
    }

    int needed = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (needed <= 0) {
        needed = MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, nullptr, 0);
        if (needed <= 0) {
            return L"unknown error";
        }
        std::wstring wide(static_cast<size_t>(needed), L'\0');
        MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, wide.data(), needed);
        wide.resize(static_cast<size_t>(needed - 1));
        return wide;
    }

    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), needed);
    wide.resize(static_cast<size_t>(needed - 1));
    return wide;
}

void SetFont(HWND hwnd) {
    if (g_font) {
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(g_font), TRUE);
    }
}

bool IsElevated() {
    BOOL elevated = FALSE;
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION elevation{};
        DWORD size = 0;
        if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size)) {
            elevated = elevation.TokenIsElevated;
        }
        CloseHandle(token);
    }
    return elevated == TRUE;
}

bool RelaunchElevated() {
    wchar_t exe[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) {
        return false;
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) == TRUE;
}

bool RelaunchSelf() {
    wchar_t exe[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) {
        return false;
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpFile = exe;
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) == TRUE;
}

fs::path InstallerDir() {
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    return fs::path(exe).parent_path();
}

bool RunCommandAndWait(const std::wstring& command, DWORD timeoutMs, bool showWindow = false) {
    std::wstring fullCommand = L"cmd.exe /d /c ";
    fullCommand += command;

    STARTUPINFOW si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = showWindow ? SW_SHOWNORMAL : SW_HIDE;

    DWORD flags = showWindow ? CREATE_NEW_CONSOLE : CREATE_NO_WINDOW;
    if (!CreateProcessW(nullptr, fullCommand.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &si, &pi)) {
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

bool HasPythonTkinter() {
    constexpr DWORD kDetectTimeoutMs = 10000;
    return RunCommandAndWait(L"py -3 -c \"import tkinter\" >nul 2>nul", kDetectTimeoutMs) ||
        RunCommandAndWait(L"python -c \"import tkinter\" >nul 2>nul", kDetectTimeoutMs) ||
        RunCommandAndWait(L"python3 -c \"import tkinter\" >nul 2>nul", kDetectTimeoutMs);
}

void UpdatePythonUi() {
    if (g_pythonTkAvailable) {
        if (g_pythonCheck) {
            SetWindowTextW(g_pythonCheck, L"Python 3 + Tkinter detected");
            Button_SetCheck(g_pythonCheck, BST_UNCHECKED);
            EnableWindow(g_pythonCheck, FALSE);
        }
        if (g_pythonStatus) {
            SetWindowTextW(g_pythonStatus, L"The Tk FPS chooser can run on this PC.");
        }
    } else {
        if (g_pythonCheck) {
            SetWindowTextW(g_pythonCheck, L"Python 3 + Tkinter (for the optional FPS chooser)");
            Button_SetCheck(g_pythonCheck, BST_CHECKED);
            EnableWindow(g_pythonCheck, FALSE);
        }
        if (g_pythonStatus) {
            SetWindowTextW(g_pythonStatus, L"Base RA3 stable 60 FPS works without Python. Other game selections install the chooser dependency.");
        }
    }
}

bool TryInstallPythonPackage(const wchar_t* packageId) {
    std::wstring command = L"winget install --id ";
    command += packageId;
    command += L" --exact --source winget --scope machine --accept-package-agreements --accept-source-agreements";
    return RunCommandAndWait(command, 15 * 60 * 1000, true);
}

bool InstallPythonTkinter(HWND owner, std::wstringstream& report) {
    if (HasPythonTkinter()) {
        g_pythonTkAvailable = true;
        UpdatePythonUi();
        report << L"- Python 3 + Tkinter: already installed\r\n";
        return true;
    }

    MessageBoxW(
        owner,
        L"Python 3 with Tkinter is required for the SAGE Overdrive Tk FPS chooser.\n\n"
        L"Setup will try to install Python with Windows Package Manager. This can take a few minutes.",
        L"SAGE Overdrive",
        MB_ICONINFORMATION
    );

    bool installed = TryInstallPythonPackage(L"Python.Python.3.13");
    if (!installed) {
        installed = TryInstallPythonPackage(L"Python.Python.3.12");
    }

    g_pythonTkAvailable = HasPythonTkinter();
    UpdatePythonUi();

    if (g_pythonTkAvailable) {
        report << L"- Python 3 + Tkinter: installed\r\n";
        return true;
    }

    report << L"- Python 3 + Tkinter: failed or still not detected\r\n";
    ShellExecuteW(nullptr, L"open", L"https://www.python.org/downloads/windows/", nullptr, nullptr, SW_SHOWNORMAL);
    MessageBoxW(
        owner,
        L"SAGE Overdrive could not install or verify Python with Tkinter automatically.\n\n"
        L"The Python download page was opened. Install Python 3 with Tcl/Tk support, then run setup again.",
        L"SAGE Overdrive",
        MB_ICONERROR
    );
    return false;
}

bool BrowseForExecutable(HWND owner, GameSpec& game, std::wstring& outPath) {
    wchar_t file[MAX_PATH]{};
    std::wstring current = GetWindowTextString(game.edit);
    if (!current.empty() && current.size() < MAX_PATH) {
        wcscpy_s(file, current.c_str());
    }

    wchar_t title[256]{};
    swprintf_s(title, L"Locate %s launcher", game.name);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Game launchers (*.exe)\0*.exe\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetOpenFileNameW(&ofn)) {
        return false;
    }

    outPath = file;
    SetWindowTextW(game.edit, outPath.c_str());
    Button_SetCheck(game.check, BST_CHECKED);
    return true;
}

fs::path InstallDirForGame(const GameSpec& game, const fs::path& exePath) {
    fs::path dir = exePath.parent_path();
    if (game.targetSubdir && game.targetSubdir[0] != L'\0') {
        dir /= game.targetSubdir;
    }
    return dir;
}

bool BackupExistingFile(const fs::path& target, std::wstring& error) {
    if (!fs::exists(target)) {
        return true;
    }

    fs::path backup = target;
    backup += L".sage_overdrive_backup";
    if (fs::exists(backup)) {
        return true;
    }

    std::error_code ec;
    fs::copy_file(target, backup, fs::copy_options::none, ec);
    if (ec) {
        error = L"Could not create backup: " + backup.wstring() + L"\n" + Widen(ec.message());
        return false;
    }
    return true;
}

bool InstallProxyFile(const fs::path& source, const fs::path& target, std::wstring& error) {
    if (!fs::exists(source)) {
        error = L"Missing bundled proxy:\n" + source.wstring();
        return false;
    }

    if (!BackupExistingFile(target, error)) {
        return false;
    }

    std::error_code ec;
    fs::copy_file(source, target, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        error = L"Could not copy:\n" + source.wstring() + L"\n\nto:\n" + target.wstring() +
            L"\n\n" + Widen(ec.message());
        return false;
    }
    return true;
}

// UAC can run setup under a different account. The game reads the desktop
// player's literal USERPROFILE/Desktop, including on systems with redirected folders.
fs::path ApplyInteractivePlayerProfile() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetShellWindow(), &pid);
    HANDLE shell = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!shell) stable_ra3::failWin32("Open interactive desktop shell");
    HANDLE token = nullptr;
    BOOL opened = OpenProcessToken(shell, TOKEN_QUERY | TOKEN_DUPLICATE, &token);
    DWORD error = GetLastError();
    CloseHandle(shell);
    if (!opened) throw std::system_error(error, std::system_category(), "Open desktop user token");
    wchar_t profile[MAX_PATH]{};
    DWORD length = MAX_PATH;
    BOOL ready = GetUserProfileDirectoryW(token, profile, &length) && ImpersonateLoggedOnUser(token);
    error = GetLastError();
    CloseHandle(token);
    if (!ready) throw std::system_error(error, std::system_category(), "Access player profile");
    struct RevertIdentity { ~RevertIdentity() { if (!RevertToSelf()) std::terminate(); } } scope;
    return stable_ra3::applyProfile(fs::path(profile) / L"Desktop");
}

bool InstallForGame(HWND owner, GameSpec& game, std::wstringstream& report) {
    std::wstring exeText = GetWindowTextString(game.edit);
    if (exeText.empty() || !fs::exists(exeText)) {
        std::wstring picked;
        std::wstring prompt = std::wstring(L"SAGE Overdrive could not find ") + game.name +
            L" in the hardcoded Steam path.\n\nPlease locate the game launcher executable.";
        MessageBoxW(owner, prompt.c_str(), L"SAGE Overdrive", MB_ICONINFORMATION);
        if (!BrowseForExecutable(owner, game, picked)) {
            report << L"- " << game.name << L": skipped, no launcher selected\r\n";
            return true;
        }
        exeText = picked;
    }

    fs::path exePath(exeText);
    if (!fs::exists(exePath)) {
        report << L"- " << game.name << L": skipped, launcher does not exist\r\n";
        return true;
    }

    fs::path targetDir = InstallDirForGame(game, exePath);
    if (!fs::exists(targetDir) || !fs::is_directory(targetDir)) {
        std::wstring msg = L"Install folder does not exist for ";
        msg += game.name;
        msg += L":\n";
        msg += targetDir.wstring();
        MessageBoxW(owner, msg.c_str(), L"SAGE Overdrive", MB_ICONERROR);
        report << L"- " << game.name << L": failed, target folder missing\r\n";
        return false;
    }

    fs::path bundleDir = InstallerDir();
    if (&game == &g_games[0]) {
        try {
            if (_wcsicmp(exePath.filename().c_str(), game.expectedExe) != 0 ||
                !fs::is_regular_file(targetDir / L"ra3_1.13.game"))
                throw std::runtime_error("Select RA3.exe from the base Red Alert 3 v1.13 installation.");
            auto backup = stable_ra3::install(bundleDir, targetDir, ApplyInteractivePlayerProfile);
            report << L"- Red Alert 3 v1.13: proxy DLLs installed. Stable 60 FPS profile active in Desktop\\overdrive.ini.\r\n";
            if (!backup.empty()) report << L"  Previous profile: " << backup.wstring() << L"\r\n";
            return true;
        } catch (const std::exception& e) {
            auto message = L"Red Alert 3 installation failed: " + Widen(e.what());
            report << message << L"\r\n";
            MessageBoxW(owner, message.c_str(), L"SAGE Overdrive", MB_ICONERROR);
            return false;
        }
    }
    fs::path d3d9Source = bundleDir / L"d3d9.dll";
    fs::path d3dxSource = bundleDir / L"d3dx9_29.dll";
    fs::path d3d9Target = targetDir / L"d3d9.dll";
    fs::path d3dxTarget = targetDir / L"d3dx9_29.dll";

    std::wstring error;
    if (!InstallProxyFile(d3d9Source, d3d9Target, error)) {
        MessageBoxW(owner, error.c_str(), L"SAGE Overdrive", MB_ICONERROR);
        report << L"- " << game.name << L": failed installing d3d9.dll\r\n";
        return false;
    }
    if (!InstallProxyFile(d3dxSource, d3dxTarget, error)) {
        MessageBoxW(owner, error.c_str(), L"SAGE Overdrive", MB_ICONERROR);
        report << L"- " << game.name << L": failed installing d3dx9_29.dll\r\n";
        return false;
    }

    report << L"- " << game.name << L": installed to " << targetDir.wstring() << L"\r\n";
    return true;
}

struct CompleteState {
    HWND hwnd{};
    bool done = false;
    bool restart = false;
    std::wstring report;
};

HWND CreateChild(
    HWND parent,
    const wchar_t* cls,
    const wchar_t* text,
    DWORD style,
    int x,
    int y,
    int w,
    int h,
    int id
);

LRESULT CALLBACK CompleteWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    CompleteState* state = reinterpret_cast<CompleteState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = reinterpret_cast<CompleteState*>(create->lpCreateParams);
        state->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));

        CreateChild(hwnd, L"STATIC", L"Setup complete", SS_LEFT, 18, 18, 420, 28, 0);
        CreateChild(
            hwnd,
            L"STATIC",
            L"SAGE Overdrive finished the selected installation steps.",
            SS_LEFT,
            18,
            48,
            480,
            22,
            0
        );

        HWND reportBox = CreateChild(
            hwnd,
            L"EDIT",
            state->report.c_str(),
            WS_BORDER | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL,
            18,
            82,
            524,
            176,
            0
        );
        SendMessageW(reportBox, EM_SETSEL, 0, 0);

        CreateChild(hwnd, L"BUTTON", L"Restart Setup", BS_PUSHBUTTON, 306, 276, 120, 32, IDC_COMPLETE_RESTART);
        CreateChild(hwnd, L"BUTTON", L"Close", BS_DEFPUSHBUTTON, 442, 276, 100, 32, IDC_COMPLETE_CLOSE);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == IDC_COMPLETE_RESTART || id == IDC_COMPLETE_CLOSE) {
            if (state) {
                state->restart = (id == IDC_COMPLETE_RESTART);
                state->done = true;
            }
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        if (state) {
            state->restart = false;
            state->done = true;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (state) {
            state->done = true;
        }
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ShowSetupCompleteScreen(HWND owner, const std::wstring& report) {
    static bool registered = false;
    const wchar_t* className = L"SAGEOverdriveCompleteWindow";

    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = CompleteWindowProc;
        wc.hInstance = g_instance;
        wc.lpszClassName = className;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        RegisterClassW(&wc);
        registered = true;
    }

    RECT ownerRect{};
    GetWindowRect(owner, &ownerRect);
    int width = 580;
    int height = 360;
    int x = ownerRect.left + ((ownerRect.right - ownerRect.left) - width) / 2;
    int y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - height) / 2;

    CompleteState state{};
    state.report = report;

    HWND window = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        className,
        L"SAGE Overdrive Setup Complete",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x,
        y,
        width,
        height,
        owner,
        nullptr,
        g_instance,
        &state
    );

    if (!window) {
        MessageBoxW(owner, report.c_str(), L"SAGE Overdrive", MB_ICONINFORMATION);
        return false;
    }

    EnableWindow(owner, FALSE);
    ShowWindow(window, SW_SHOWNORMAL);
    UpdateWindow(window);

    MSG msg{};
    while (!state.done && GetMessageW(&msg, nullptr, 0, 0)) {
        if (!IsDialogMessageW(window, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    return state.restart;
}

void RunInstall(HWND hwnd) {
    int selected = 0;
    for (auto& game : g_games) {
        if (Button_GetCheck(game.check) == BST_CHECKED) {
            selected++;
        }
    }

    if (selected == 0 && g_pythonTkAvailable) {
        MessageBoxW(hwnd, L"Choose at least one game to install SAGE Overdrive.", L"SAGE Overdrive", MB_ICONINFORMATION);
        return;
    }

    std::wstringstream report;
    report << L"SAGE Overdrive install results:\r\n\r\n";

    const bool baseRa3Only = selected == 1 && Button_GetCheck(g_games[0].check) == BST_CHECKED;
    if (!baseRa3Only && !g_pythonTkAvailable && !InstallPythonTkinter(hwnd, report)) {
        bool restart = ShowSetupCompleteScreen(hwnd, report.str());
        if (restart && RelaunchSelf()) {
            DestroyWindow(hwnd);
        }
        return;
    }

    if (selected == 0) {
        bool restart = ShowSetupCompleteScreen(hwnd, report.str());
        if (restart && RelaunchSelf()) {
            DestroyWindow(hwnd);
        }
        return;
    }

    for (auto& game : g_games) {
        if (Button_GetCheck(game.check) == BST_CHECKED) {
            InstallForGame(hwnd, game, report);
        }
    }

    bool restart = ShowSetupCompleteScreen(hwnd, report.str());
    if (restart && RelaunchSelf()) {
        DestroyWindow(hwnd);
    }
}

HWND CreateChild(
    HWND parent,
    const wchar_t* cls,
    const wchar_t* text,
    DWORD style,
    int x,
    int y,
    int w,
    int h,
    int id
) {
    HWND child = CreateWindowExW(
        0,
        cls,
        text,
        WS_CHILD | WS_VISIBLE | style,
        x,
        y,
        w,
        h,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        g_instance,
        nullptr
    );
    SetFont(child);
    return child;
}

void CreateMainControls(HWND hwnd) {
    CreateChild(hwnd, L"STATIC", L"SAGE Overdrive", SS_LEFT, 18, 16, 460, 24, 0);
    CreateChild(
        hwnd,
        L"STATIC",
        L"Base RA3 applies stable 60 FPS to the shared Desktop INI and backs up existing settings.",
        SS_LEFT,
        18,
        42,
        620,
        22,
        0
    );

    g_pythonTkAvailable = HasPythonTkinter();
    g_pythonCheck = CreateChild(
        hwnd,
        L"BUTTON",
        L"",
        BS_AUTOCHECKBOX,
        18,
        76,
        360,
        22,
        IDC_PYTHON_CHECK
    );
    g_pythonStatus = CreateChild(
        hwnd,
        L"STATIC",
        L"",
        SS_LEFT,
        34,
        102,
        620,
        22,
        0
    );
    UpdatePythonUi();

    int y = 136;
    for (int i = 0; i < kGameCount; ++i) {
        GameSpec& game = g_games[i];
        bool found = fs::exists(game.defaultExe);

        game.check = CreateChild(
            hwnd,
            L"BUTTON",
            game.name,
            BS_AUTOCHECKBOX,
            18,
            y,
            300,
            22,
            IDC_BASE_CHECK + i
        );
        Button_SetCheck(game.check, found && i == 0 ? BST_CHECKED : BST_UNCHECKED);

        game.edit = CreateChild(
            hwnd,
            L"EDIT",
            game.defaultExe,
            WS_BORDER | ES_AUTOHSCROLL,
            34,
            y + 26,
            540,
            24,
            IDC_BASE_EDIT + i
        );

        game.browse = CreateChild(
            hwnd,
            L"BUTTON",
            L"Browse...",
            BS_PUSHBUTTON,
            584,
            y + 25,
            86,
            26,
            IDC_BASE_BROWSE + i
        );

        y += 62;
    }

    CreateChild(hwnd, L"BUTTON", L"Install Selected", BS_DEFPUSHBUTTON, 418, y + 12, 130, 32, IDC_INSTALL);
    CreateChild(hwnd, L"BUTTON", L"Close", BS_PUSHBUTTON, 560, y + 12, 110, 32, IDC_CANCEL);
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        CreateMainControls(hwnd);
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == IDC_INSTALL) {
            RunInstall(hwnd);
            return 0;
        }
        if (id == IDC_CANCEL) {
            DestroyWindow(hwnd);
            return 0;
        }
        if (id >= IDC_BASE_BROWSE && id < IDC_BASE_BROWSE + kGameCount) {
            std::wstring picked;
            BrowseForExecutable(hwnd, g_games[id - IDC_BASE_BROWSE], picked);
            return 0;
        }
        break;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCmd) {
    g_instance = instance;

    if (!IsElevated()) {
        int answer = MessageBoxW(
            nullptr,
            L"SAGE Overdrive installs into Steam game folders under Program Files and should run as administrator.\n\nRelaunch elevated now?",
            L"SAGE Overdrive",
            MB_ICONQUESTION | MB_YESNO
        );
        if (answer == IDYES && RelaunchElevated()) {
            return 0;
        }
    }

    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0)) {
        g_font = CreateFontIndirectW(&metrics.lfMessageFont);
    }

    const wchar_t* className = L"SAGEOverdriveInstallerWindow";
    WNDCLASSW wc{};
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.lpszClassName = className;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(
        0,
        className,
        L"SAGE Overdrive Setup",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        710,
        540,
        nullptr,
        nullptr,
        instance,
        nullptr
    );

    if (!hwnd) {
        return 1;
    }

    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_font) {
        DeleteObject(g_font);
    }
    return static_cast<int>(msg.wParam);
}
