# SAGE Overdrive

SAGE Overdrive is a Windows mod for the SAGE engine in *Command & Conquer*. Its main playable target is **Red Alert 3 v1.13 at 60 FPS with normal gameplay speed**. Raising the frame cap alone can speed up construction, combat, and camera movement. Overdrive separates presentation from the game's timing and applies local fixes for unit interpolation, model animation, beam lifetimes, Empire construction visuals, and camera controls.

The proxy DLLs load alongside the game and apply patches in memory. The source also contains optional camera zoom and UI experiments. The included 60 FPS profile is a baseline for **base Red Alert 3**.

## Download and play

**[Download the stable 60 FPS installer ZIP for Red Alert 3 v1.13](https://github.com/Maxdemyd0/SAGE-Overdrive/releases/download/ra3-1.13-60fps-stable-2026-10-13/SAGE-Overdrive-RA3-60FPS-Stable-2026-10-13.zip)**

1. Close RA3 and extract the entire ZIP. Back up any existing `Data\d3d9.dll`, `Data\d3dx9_29.dll`, and `%USERPROFILE%\Desktop\overdrive.ini`.
2. Run `SAGEOverdriveSetup.exe` from the extracted folder and select only **Command & Conquer: Red Alert 3**.
3. Copy the included `overdrive_60_vsync_known_good.ini` to `%USERPROFILE%\Desktop\overdrive.ini`, then start RA3 through Steam. This separate step activates the tested timing settings.

The prebuilt release is the October 13, 2026 base-game build. Later zoom and UI experiments are in the source tree. [Release notes and ZIP checksum](https://github.com/Maxdemyd0/SAGE-Overdrive/releases/tag/ra3-1.13-60fps-stable-2026-10-13)

## Which games work?

| Windows game and engine version | Status |
| --- | --- |
| **Red Alert 3 v1.13** | **Playable 60 FPS baseline.** The tested profile targets 60 Hz presentation and preserves the native shared gameplay-frame cadence of about 15 Hz. Known visual issues include Soviet construction progress jumping ahead and oversized markers or exposed map edges with experimental extended zoom. |
| **Red Alert 3: Uprising v1.1** | **Experimental.** In a controlled skirmish, an Uprising-specific profile reached 59.99 successful frame presentations per second versus 30.26 at native settings. Production and unit travel times matched the native reference within measurement precision. Empire unpack visuals and broader campaign behavior still need validation. |
| **C&C 3: Tiberium Wars v1.10 / Kane's Wrath v1.03** | **Research support.** Both engines have address profiles. Normal-speed 60 FPS gameplay is unverified. Earlier tests reported accelerated gameplay and camera movement in Kane's Wrath and delayed starting-structure behavior with the experimental scheduler settings. |
| **C&C 4: Tiberian Twilight** | Listed in the installer. A working 60 FPS timing profile has yet to be verified. |

## Build on Windows

Install Visual Studio with **Desktop development with C++**, the MSVC x86 build tools, a Windows SDK, and CMake 3.20 or newer with support for your installed Visual Studio version. Open a Visual Studio Developer PowerShell and run these commands from the repository root. The game loads **32-bit** DLLs, including on 64-bit Windows.

```powershell
cmake -S . -B build -A Win32
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure -E "^uprising_client_clock_native$"
```

The Release build produces `build\Release\d3d9.dll`, `d3dx9_29.dll`, and `SAGEOverdriveSetup.exe`. The command above runs the six portable tests for this Win32 build. To run all seven, omit `-E` and its argument. The additional [Uprising binary test](tests/test_uprising_client_clock_native.cpp) opens a locally installed `ra3ep1_1.1.game` at the Steam library path specified in its source.

## Install a local build for base Red Alert 3

1. Close the game. In Steam, browse the local files for **Command & Conquer: Red Alert 3** and confirm `Data\ra3_1.13.game` exists. Back up any existing `Data\d3d9.dll`, `Data\d3dx9_29.dll`, and `%USERPROFILE%\Desktop\overdrive.ini`. Overdrive uses that Desktop INI across games.
2. Copy the two DLLs from `build\Release\` into the game's **`Data\`** folder, beside `ra3_1.13.game`. Alternatively, keep both DLLs next to `SAGEOverdriveSetup.exe`, run setup, select **Red Alert 3** only, browse to `RA3.exe` if needed, and click **Install Selected**. The graphical installer checks for Python 3 with Tkinter and may offer to install it. Manual copying skips that installer dependency.
3. Activate the [RA3 1.13 60 FPS profile](profiles/ra3-1.13-60fps.ini). After backing up any existing Desktop INI, run this from the repository root:

   ```powershell
   Copy-Item .\profiles\ra3-1.13-60fps.ini "$env:USERPROFILE\Desktop\overdrive.ini"
   ```

4. Start base RA3 normally through Steam. Open `%USERPROFILE%\Desktop\overdrive.log` and check the latest launch for `RA3 1.13` and the dual-clock startup messages. The profile supplies the clock and presentation fixes as well as the FPS target. Selecting 60 in the launch chooser alone does not enable that full configuration.

## Restore the previous setup

Close the game. Restore the two DLLs and Desktop INI from your backups. For any of those three files that did not exist before installation, remove only the copy added by Overdrive. The graphical installer also saves the first pre-existing copy of each DLL beside it with a `.sage_overdrive_backup` suffix. Launch the game normally after restoring.
