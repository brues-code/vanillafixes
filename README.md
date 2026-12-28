# VanillaFixes

A client modification for World of Warcraft 1.12.1 (build 5875) that removes stutter and animation lag.

![Comparison](docs/comparison.png)

## The problem

The game reads its clock from `GetTickCount`, which Windows updates 64 times per second. Everything that moves advances in steps of 15.6 ms. The client can switch to the processor's timestamp counter, which is accurate to a fraction of a microsecond, but it refuses to on any processor with more than one core. That decision was right in 2004 and wrong on every PC made since 2007.

VanillaFixes makes the switch for it. It measures the counter's rate at startup, points the game's clock at it, and is gone from memory before the login screen appears. Details are in [docs/TECHNICAL.md](docs/TECHNICAL.md).

## Installation

Extract `VanillaFixes.exe` and `VfPatcher.dll` into the game directory and start the game with `VanillaFixes.exe`.

Your processor must have an invariant timestamp counter. Every Intel and AMD processor since about 2007 does; the launcher checks and tells you if not.

## Other mods

**DLLs** (nampower, ClassicAPI, SuperWoW, UnitXP and others): list them in `dlls_local.txt` or `dlls.txt` next to `VanillaFixes.exe`, one path per line, in the order they should load. Relative paths start in that directory. Lines starting with `#` are ignored, and so are files that do not exist. The launcher shows the list once and again whenever it changes. If a DLL cannot be loaded, a message says why and the game starts without it.

Some launchers, such as OctoLauncher, rewrite `dlls.txt` when they update the game. They do not touch `dlls_local.txt`, so put your own DLLs there. Its files load first, in its order. If two entries have the same file name, only the first one loads: `dll_local\nampower.dll` in `dlls_local.txt` replaces `dll\nampower.dll` in `dlls.txt`.

The DLLs are loaded on the game's main thread before its first instruction. A DLL can export `DWORD Load(void)`. VanillaFixes calls it on the game's main thread after every DLL in the list has loaded, outside the loader lock. A nonzero return is shown as an error. The environment variable `VANILLAFIXES_VERSION` tells a DLL that VanillaFixes is active, and which version.

**Patched executables** (`WoW_tweaked.exe`, FoV patchers): give the file as the first argument, either in a shortcut's target or by dropping it onto `VanillaFixes.exe`. Every other argument is passed to the game unchanged.

```
VanillaFixes.exe WoW_tweaked.exe -console
```

**Other launchers** can load `VfPatcher.dll` themselves, as [wowreeb](https://github.com/namreeb/wowreeb) does. It must be loaded into a suspended process, before the game runs; it refuses to load otherwise. It then loads the DLLs in the lists as well.

## Will I get banned for using VanillaFixes?

Use tools like this **at your own risk**. That said, VanillaFixes does not modify the game files, does not hook any Windows functions, and leaves no code of its own in the process: every byte it changes in the game is restored before the login screen, and the DLL is unloaded. What remains is the game's own clock running on a different counter, which is a mode the client itself supports. Warden's timing check passes ([test on VMaNGOS](docs/vmangos-timing-check.png)).

## Building

MSVC or MinGW, CMake 3.16+, Ninja or Visual Studio. No other dependencies.

With Ninja, in a 32-bit developer command prompt (`vcvars32.bat`):

```
cmake -G Ninja -B build
cmake --build build
```

The files are written to `bin`.

With Visual Studio, in any terminal:

```
cmake -B build/vs -A Win32
cmake --build build/vs --config Release
```

The files are written to `bin\Release`.

The files have version 0.0.0 unless you add `-DVF_VERSION=1.2.3` to the first command; releases get theirs from the git tag.

To run the tests (MSVC only, no game client needed), add `-DBUILD_TESTS=ON` to the first command and run `ctest --test-dir build -j 4` after building, or `ctest --test-dir build/vs -C Release -j 4` with Visual Studio. Message boxes open and close on their own meanwhile.
