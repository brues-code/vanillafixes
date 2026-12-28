# How VanillaFixes works

For programmers. Addresses are for the unmodified 1.12.1 client, build 5875. The signatures in `src/dll/game.c` find the same code in patched executables.

## The clock

`OsGetAsyncTimeMs` (0x42c010, body 0x42b790) returns `trunc(counter * scale + offset)`, where `counter` is `GetTickCount` in mode 0 and `rdtsc` in mode 1. The state is four globals:

| Global | Address | At startup |
|---|---|---|
| mode | 0x884c80 | 0 |
| scale (ms per tick) | 0x8332c8 | 1.0 |
| offset (ms) | 0x884c88 | 0 |
| ticks per second | 0x8332c0 | from the config, else 10^9 |

The time manager (0x884c78, constructor 0x42b7c0) owns a calibration thread (0x42b9c0) that samples `rdtsc` against `GetTickCount` every 250 ms and may switch the mode, but only when the processor flag at +0x20 of the manager is clear. The flag is bit 6 of the CPUID capability word, set on every multi-core processor. So the clock stays on `GetTickCount`.

## What the DLL does

`DllMain` runs in the suspended process, before any game code:

1. Resolves five signatures (every one must match exactly once) into the addresses above plus `OsGetCpuFrequency`, the time manager's stop event, the save slot for the rate, and the CPUID probe. Takes the entry point from the header of the executable.
2. Takes a sample of the performance counter and the timestamp counter. The time until step 4 is the calibration interval; at least 100 ms are enforced, which gives about 1 ppm. A second interval of at least 5 ms must show the same rate within 1%.
3. Sets per-monitor DPI awareness, raises the timer resolution to 0.5 ms and holds a `timeBeginPeriod` request open so a mod's `timeEndPeriod` cannot release it, and turns off power throttling and timer-resolution throttling in one `SetProcessInformation` call. Sets the environment variable `VANILLAFIXES_VERSION` for mods.
4. Writes a 5-byte `JMP` over the entry point (0x401000) and over `OsGetCpuFrequency` (0x42c060), and shortens two `Sleep(10)` immediates in the CPUID probe (0x429a03, 0x429a17).

When the launcher resumes the game, the main thread arrives at the entry point. The replacement restores the original bytes there, checks DXVK (see below), loads each DLL from `dlls_local.txt` and `dlls.txt` in order, and jumps back to the entry point with all registers as they were. So the `DllMain` of a mod runs on the main thread, before any game code. A DLL that fails to load is reported with the error from Windows and skipped.

The DXVK check runs if `d3d9.dll` is in the game directory. It loads the file and creates a Direct3D9 object, which fails if the PC has no Vulkan 1.3. The user can then turn DXVK off (`d3d9.dll` becomes `d3d9.dll.disabled` and the game closes, because the DLL is already loaded), start with it, or cancel. If it works, the DLL and the object stay loaded: the game needs the same DLL and driver, and some drivers crash when they are unloaded. A driver that crashes during the check takes the game down, as it would without the check.

The game creates the time manager in `ClientMain` (0x402160). Later, `DetectHardware` (0x6414ac) calls `OsGetCpuFrequency` on the main thread. The replacement:

1. Calibrates and writes rate, scale, offset and mode 1. The offset is chosen so the clock continues from the current `GetTickCount`.
2. Writes the rate to 0x884058, which the calibration thread saves to `Internal\CpuTicksPerSecond` on exit, and to 0x884c70, which `OsGetCpuFrequency` returns. The game only compares that with 1500 MHz to pick a sound buffer size.
3. Signals the manager's stop event (a manual-reset `HANDLE` at +0x14). The calibration thread exits its wait, frees the time manager, closes its handles and saves the rate: the game's own shutdown path, run early. Nothing of VanillaFixes runs on that thread.
4. Restores the original bytes of the hook and the probe. Adds `PROCESS_QUERY_LIMITED_INFORMATION` for the user to the access list of the process. `WinMain` has replaced that list (0x42a1c0) with one that lacks this right, which came with Windows Vista. The taskbar needs it to group windows by program or shortcut.
5. Calls `Load` in each mod, in the order of the lists.
6. Jumps to `FreeLibrary` with a return address inside the original `OsGetCpuFrequency`, at the instruction that loads 0x884c70 and returns. The DLL cannot be unloaded from code that lives in it, so this is the last instruction it executes.

If three attempts at calibration fail, the counter is not usable. Steps 1 to 3 are skipped, a warning is shown, and step 6 returns to the start of the original `OsGetCpuFrequency` instead, so the game runs as it would without VanillaFixes.

### Why the probe is patched

`GetCpuCapabilities` (0x429b90) runs once, from the time manager's constructor. On a multi-core processor it calls 0x4299b0, which for every logical processor creates a thread, pins it, calls `Sleep(10)`, resumes it and polls with `Sleep(10)` until the thread has stored its APIC ID. That is at least 20 ms per logical processor even at 0.5 ms resolution, and 31 ms at the default. The immediates become 0 and 1 while the DLL is loaded, which makes it about 1.5 ms per processor. The APIC IDs only end up in a hardware log.

### Why `OsGetCpuFrequency` must be hooked

Its first choice is `CallNtPowerInformation` with a buffer for four processor records. On more than four logical processors that call fails, and the function spins in `Sleep(500)` until the calibration thread has stored a rate. With the thread stopped it would spin forever. The hook returns our rate instead.

## Measurements

Ryzen, 4.4 GHz, Windows 11, time from `ResumeThread` to the game's window, three launches each:

| | Window after | Rate error vs QPC |
|---|---|---|
| Stock client | ~2050 ms | stays on `GetTickCount` |
| VanillaFixes | ~1260 ms | 0.01 to 0.05 ppm |
| VanillaFixes, probe not patched | ~1685 ms | same |

Not tested: Windows 10 and older, Wine, MinGW builds, clients other than 5875.

## Launcher

`VanillaFixes.exe [game.exe] [arguments]`. Creates the game suspended, in its own directory, loads `VfPatcher.dll` with `CreateRemoteThread` and `LoadLibraryW`, waiting up to 30 seconds, then resumes the game. It injects nothing else: `VfPatcher.dll` loads the mods from inside the game. If a shortcut started the launcher, its path is passed on to the game (`STARTF_TITLEISLINKNAME`), so that the taskbar shows the game on the button of a pinned shortcut.

The lists are read by the launcher, which asks whether the files may be loaded, and by the DLL, which loads them; both use `src/loader.c`. The accepted list is saved as `dlls.txt.cache`.

Both executables write lines starting with `VanillaFixes:` to the debugger output.
