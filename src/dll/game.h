#pragma once

#include <windows.h>

// Everything VanillaFixes needs from WoW.exe 1.12.1 (build 5875). All but the entry point is found by signature, so that
// patched executables work too. Addresses in the comments are from the unmodified 5875 client.
typedef struct {
	// The first instruction the game runs (0x401000), from the header of the executable
	PBYTE pEntryPoint;

	// OsGetCpuFrequency (0x42c060): called once on the main thread, after the time manager exists. This is the hook.
	PBYTE pGetCpuFrequency;
	// Its tail (0x42c069): loads cpuMaxHz into edx:eax and returns
	PBYTE pGetCpuFrequencyTail;
	// The value that tail returns (0x884c70)
	volatile ULONGLONG* pCpuMaxHz;

	// The time manager (0x884c78): NULL until the game has created it
	PVOID* ppTimeManager;
	// Offset of the calibration thread's stop event (a manual-reset HANDLE) inside the time manager (0x14)
	ULONG stopEventOffset;

	// Clock state read by OsGetAsyncTimeMs: trunc(counter * scale + offset)
	// 0 = GetTickCount, 1 = rdtsc (0x884c80)
	volatile ULONG* pClockMode;
	// Milliseconds per counter tick (0x8332c8)
	volatile double* pClockScale;
	// Milliseconds (0x884c88)
	volatile double* pClockOffset;
	// Counter ticks per second (0x8332c0)
	volatile ULONGLONG* pTicksPerSecond;
	// Written to the config value Internal\CpuTicksPerSecond when the calibration thread exits (0x884058)
	volatile ULONGLONG* pSavedTicksPerSecond;

	// The immediates of the two Sleep(10) calls in the per-processor CPUID probe (0x429a03, 0x429a17)
	PBYTE pProbeSleepBeforeResume;
	PBYTE pProbeSleepWhilePolling;
} VF_GAME;

// Fill pGame from the executable of the current process. Every signature must match exactly once.
BOOL GameResolve(VF_GAME* pGame);
