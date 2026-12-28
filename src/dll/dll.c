#include <windows.h>
#include <shlwapi.h>
#include <intrin.h>

#include "loader.h"
#include "os.h"

#include "dxvk.h"
#include "game.h"
#include "tsc.h"

// VfPatcher.dll is loaded before the game has run a single instruction and is gone before the login screen.
//
// DllMain finds the game's clock, raises the timer resolution, and writes a JMP over two places in the game:
//
// - The entry point, where the main thread starts. The replacement checks that DXVK works, if it is installed, and loads the
//   DLLs in dlls_local.txt and dlls.txt.
// - OsGetCpuFrequency, which the game calls once on the main thread after it has created its time manager. The replacement
//   measures the timestamp counter's rate, points the game's clock at the counter, stops the game's own calibration thread,
//   puts the original code back, calls the Load function of the other mods and unloads this DLL.

// A 100 ms interval gives a rate error of about 1 ppm (4 ms per hour). The game normally takes longer than that to get here.
#define MIN_CALIBRATION_MS 100

// The game sleeps twice per logical processor while it probes CPUID. 10 ms each; these are what we write instead.
#define PROBE_SLEEP_BEFORE_RESUME_MS 0
#define PROBE_SLEEP_WHILE_POLLING_MS 1

// The compiler must not drop or warn about what only the assembly below uses
#ifdef _MSC_VER
#define USED_BY_ASM
#else
#define USED_BY_ASM __attribute__((used, unused))
#endif

static USED_BY_ASM HMODULE g_hSelf;
static USED_BY_ASM BOOL (WINAPI* g_pFreeLibrary)(HMODULE);
static USED_BY_ASM PBYTE g_pEntryPoint;

static VF_GAME g_game;
static VF_TIME_SAMPLE g_loadTime;
static VF_DLL_LIST* g_pMods;

// Code of the game that this DLL has changed, and what was there before
typedef struct {
	PBYTE pCode;
	BYTE original[5];
	int length;
} VF_PATCH;

static VF_PATCH g_entryHook;
static VF_PATCH g_frequencyHook;
static VF_PATCH g_probeSleeps[2];

static BOOL WriteCode(PBYTE pCode, const BYTE* pBytes, int length) {
	DWORD oldProtect;
	if(!VirtualProtect(pCode, length, PAGE_EXECUTE_READWRITE, &oldProtect)) {
		return FALSE;
	}
	CopyMemory(pCode, pBytes, length);
	VirtualProtect(pCode, length, oldProtect, &oldProtect);
	FlushInstructionCache(GetCurrentProcess(), pCode, length);
	return TRUE;
}

static BOOL Patch(VF_PATCH* pPatch, PBYTE pCode, const BYTE* pBytes, int length) {
	CopyMemory(pPatch->original, pCode, length);
	if(!WriteCode(pCode, pBytes, length)) {
		return FALSE;
	}
	pPatch->pCode = pCode;
	pPatch->length = length;
	return TRUE;
}

static void Unpatch(VF_PATCH* pPatch) {
	if(pPatch->pCode) {
		WriteCode(pPatch->pCode, pPatch->original, pPatch->length);
		pPatch->pCode = NULL;
	}
}

static BOOL PatchJump(VF_PATCH* pPatch, PBYTE pCode, PVOID pTarget) {
	BYTE jmp[5] = { 0xE9 };
	LONG distance = (LONG)((PBYTE)pTarget - (pCode + sizeof(jmp)));
	CopyMemory(&jmp[1], &distance, sizeof(distance));
	return Patch(pPatch, pCode, jmp, sizeof(jmp));
}

static BOOL PatchByte(VF_PATCH* pPatch, PBYTE pCode, BYTE value) {
	return Patch(pPatch, pCode, &value, 1);
}

static void UnpatchAll(void) {
	Unpatch(&g_entryHook);
	Unpatch(&g_frequencyHook);
	Unpatch(&g_probeSleeps[0]);
	Unpatch(&g_probeSleeps[1]);
}

// Point the game's millisecond clock at the timestamp counter. Returns FALSE if the counter is not usable.
static BOOL SwitchClock(void) {
	LONGLONG ticksPerSecond = TimeCalibrate(&g_loadTime, MIN_CALIBRATION_MS);
	if(!ticksPerSecond) {
		return FALSE;
	}

	double scale = 1000.0 / (double)ticksPerSecond;
	// The clock has been GetTickCount until now. Choose the offset so that it continues from the current value.
	double offset = (double)GetTickCount() - (double)(LONGLONG)__rdtsc() * scale;

	*g_game.pTicksPerSecond = ticksPerSecond;
	*g_game.pClockScale = scale;
	*g_game.pClockOffset = offset;
	*g_game.pClockMode = 1;

	// What the calibration thread saves to the config when it exits, and what OsGetCpuFrequency returns. The game only
	// compares the frequency with 1500 MHz.
	*g_game.pSavedTicksPerSecond = ticksPerSecond;
	*g_game.pCpuMaxHz = ticksPerSecond;

	DebugOutputF(L"Timestamp counter runs at %I64d Hz", ticksPerSecond);
	return TRUE;
}

// Tell the game's calibration thread to exit. It would otherwise re-estimate the rate every 250 ms from GetTickCount and,
// on a single-core processor, overwrite the clock. On its way out it frees the time manager and saves the rate.
static void StopCalibrationThread(void) {
	PBYTE pTimeManager = *g_game.ppTimeManager;
	if(pTimeManager) {
		SetEvent(*(HANDLE*)(pTimeManager + g_game.stopEventOffset));
	}
}

// Load every DLL in dlls_local.txt and dlls.txt, in order
static void LoadMods(void) {
	// The lists are next to this DLL
	WCHAR directory[MAX_PATH];
	GetModuleFileName(g_hSelf, directory, MAX_PATH);
	PathRemoveFileSpec(directory);

	g_pMods = LoaderReadList(directory);
	for(int i = 0; g_pMods && i < g_pMods->count; i++) {
		if(!LoadLibrary(g_pMods->paths[i])) {
			LPWSTR pError = GetLastErrorMessage();
			MessageBoxF(MB_ICONERROR,
				L"%ls could not be loaded: %ls\r\n"
				L"The file may be damaged, made for another version of the game, or need something that is not installed, such as "
				L"the x86 Visual C++ Redistributable. The game will start without it.", PathFindFileName(g_pMods->paths[i]), pError);
			LocalFree(pError);
		}
	}
}

// Runs on the main thread before the game's first instruction
static USED_BY_ASM void VfStart(void) {
	// First, so that a mod finds the original code there
	Unpatch(&g_entryHook);

	// Without this, Windows shows its own message about a damaged file or a missing dependency before ours
	DWORD errorMode;
	SetThreadErrorMode(SEM_FAILCRITICALERRORS, &errorMode);
	// Before the mods, which may hook what the check calls
	if(!DxvkCheck()) {
		// No cleanup: some drivers crash on the way out
		TerminateProcess(GetCurrentProcess(), 1);
	}
	LoadMods();
	SetThreadErrorMode(errorMode, NULL);
}

// Replaces the first instruction of the game. The game must find the registers and the stack as Windows set them up.
#ifdef _MSC_VER
__declspec(naked) static void VfEntryPoint(void) {
	__asm {
		pushad
		call VfStart
		popad
		jmp dword ptr [g_pEntryPoint]
	}
}
#else
__attribute__((naked)) static void VfEntryPoint(void) {
	__asm__(
		"pushal\n"
		"call _VfStart\n"
		"popal\n"
		"jmp *_g_pEntryPoint\n"
	);
}
#endif

typedef DWORD (*PLOAD)(void);

// Call the Load function of every mod. All of them are loaded, and the game's clock has been switched.
static void CallLoadFunctions(void) {
	for(int i = 0; g_pMods && i < g_pMods->count; i++) {
		LPCWSTR pName = PathFindFileName(g_pMods->paths[i]);
		// NULL if it could not be loaded, which the user knows already
		HMODULE hModule = GetModuleHandle(g_pMods->paths[i]);
		PLOAD pLoad = hModule ? (PLOAD)GetProcAddress(hModule, "Load") : NULL;
		DWORD error = pLoad ? pLoad() : 0;
		DebugOutputF(L"%ls: %ls (%lu)", pName, pLoad ? L"Load returned" : L"no Load function", error);
		if(error) {
			MessageBoxF(MB_ICONERROR, L"%ls was not loaded properly (Load returned %lu).", pName, error);
		}
	}
	LocalFree(g_pMods);
}

// Runs on the main thread in place of OsGetCpuFrequency. Returns where the game should continue.
static USED_BY_ASM PBYTE VfMain(void) {
	BOOL switched = SwitchClock();
	if(switched) {
		StopCalibrationThread();
	}
	UnpatchAll();
	// The game has set its access list by now, and has not opened a window yet
	AllowTaskbarGrouping();
	if(!switched) {
		MessageBoxF(MB_ICONWARNING,
			L"Your processor's timestamp counter does not run at a constant rate, so the game will use its normal clock and may "
			L"stutter.\r\n\r\nRestarting the PC may help. This can also happen in a virtual machine.");
	}
	CallLoadFunctions();

	DebugOutputF(L"Done, unloading");
	// Without the new clock, run the game's own function from its start, as if this DLL had never been there
	return switched ? g_game.pGetCpuFrequencyTail : g_game.pGetCpuFrequency;
}

// The replacement for OsGetCpuFrequency. This DLL cannot be unloaded from a function that lives in it, so the last thing
// it does is jump to FreeLibrary with a return address in the game: normally the tail of OsGetCpuFrequency, which loads the
// frequency that SwitchClock stored and returns to the caller.
#ifdef _MSC_VER
__declspec(naked) static void VfGetCpuFrequency(void) {
	__asm {
		call VfMain
		push dword ptr [g_hSelf]        // argument for FreeLibrary
		push eax                        // return address: the tail
		jmp dword ptr [g_pFreeLibrary]
	}
}
#else
__attribute__((naked)) static void VfGetCpuFrequency(void) {
	__asm__(
		"call _VfMain\n"
		"pushl _g_hSelf\n"
		"pushl %eax\n"
		"jmp *_g_pFreeLibrary\n"
	);
}
#endif

static BOOL Attach(void) {
	if(!GameResolve(&g_game)) {
		DebugOutputF(L"This is not a supported game client (1.12.1 build 5875)");
		return FALSE;
	}
	if(*g_game.ppTimeManager) {
		DebugOutputF(L"The game has already started: VfPatcher.dll must be loaded into a suspended process");
		return FALSE;
	}

	// The time until the game calls OsGetCpuFrequency is the calibration interval
	g_loadTime = TimeSample();

	// Before any other mod gets the chance to pick a worse DPI mode
	EnableDPIAwareness();
	// Before the game's CPUID probe sleeps 2 x 10 ms per logical processor, which takes 15.6 ms each at the default resolution
	IncreaseTimerResolution();
	DisablePowerThrottling();
	// How mods can tell that VanillaFixes is active, also after this DLL is gone
	SetEnvironmentVariable(L"VANILLAFIXES_VERSION", TEXT(VF_VERSION));

	g_pEntryPoint = g_game.pEntryPoint;
	return PatchJump(&g_entryHook, g_game.pEntryPoint, (PVOID)VfEntryPoint) &&
		PatchByte(&g_probeSleeps[0], g_game.pProbeSleepBeforeResume, PROBE_SLEEP_BEFORE_RESUME_MS) &&
		PatchByte(&g_probeSleeps[1], g_game.pProbeSleepWhilePolling, PROBE_SLEEP_WHILE_POLLING_MS) &&
		PatchJump(&g_frequencyHook, g_game.pGetCpuFrequency, (PVOID)VfGetCpuFrequency);
}

BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD reason, LPVOID pReserved) {
	if(reason == DLL_PROCESS_ATTACH) {
		g_hSelf = hInstance;
		g_pFreeLibrary = FreeLibrary;
		if(!Attach()) {
			UnpatchAll();
			return FALSE;
		}
	}
	// Leave the game untouched if something unloads this DLL early. At process exit nothing needs to be undone.
	else if(reason == DLL_PROCESS_DETACH && !pReserved) {
		UnpatchAll();
	}
	return TRUE;
}
