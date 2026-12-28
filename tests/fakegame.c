// Imitates the startup of WoW.exe 1.12.1 with the code that the signatures in src/dll/game.c match.
// Writes result.txt to the current directory: "OK" or the failed checks, then the arguments.

#include <windows.h>
#include <shlwapi.h>
#include <aclapi.h>
#include <intrin.h>
#include <stdio.h>

#define PROCESSORS 4

static struct {
	BYTE unused[0x14];
	HANDLE hStopEvent; // +0x14
	DWORD timeout;     // +0x18
} g_manager;

static PVOID g_timeManager;
static DWORD g_clockMode;
static double g_clockScale;
static double g_clockOffset;
static ULONGLONG g_ticksPerSecond;
static ULONGLONG g_lastTicksPerSecond;
static ULONGLONG g_cpuMaxHz;
static BYTE g_clockObject[16];

static BYTE g_apicIds[PROCESSORS];
static DWORD g_longestSleep;
static BOOL g_originalFrequencyCalled;
static ULONGLONG g_savedToConfig;

static void __fastcall CreateStopEvent(HANDLE* pEvent, int unused, BOOL manualReset, BOOL initialState) {
	*pEvent = CreateEvent(NULL, manualReset, initialState, NULL);
}

// 0x42b7c0
__declspec(naked) static void CreateTimeManager(void) {
	__asm {
		push ebx
		push esi
		mov esi, offset g_manager
		push 0
		lea ebx, [esi+0x14]
		push 1
		mov ecx, ebx
		call CreateStopEvent
		mov dword ptr [g_timeManager], esi
		mov dword ptr [esi+0x18], 250

		mov esi, offset g_clockObject
		xor eax, eax
		mov dword ptr [g_ticksPerSecond], 1000000000
		mov dword ptr [g_ticksPerSecond+4], eax
		_emit 0xEB
		_emit 0x02
		xor eax, eax
		mov dword ptr [g_clockMode], eax
		mov dword ptr [esi], 0xE826D695
		mov dword ptr [esi+4], 0x3E112E0B
		mov dword ptr [esi+8], eax
		mov dword ptr [esi+12], eax
		mov ecx, dword ptr [g_clockMode]
		push ecx
		mov ecx, esi
		mov dword ptr [g_clockScale], 0
		mov dword ptr [g_clockScale+4], 0x3FF00000
		mov dword ptr [g_clockOffset], 0
		mov dword ptr [g_clockOffset+4], 0
		pop ecx
		pop esi
		pop ebx
		ret
	}
}

static void WaitForStop(void) {
	WaitForSingleObject(g_manager.hStopEvent, INFINITE);
	g_timeManager = NULL;
}

static void WINAPI SaveConfig(LPCSTR pSection, LPCSTR pKey, DWORD flags, const ULONGLONG* pValue, DWORD size) {
	g_savedToConfig = *pValue;
}

static const char g_section[] = "Internal";
static const char g_key[] = "CpuTicksPerSecond";

// 0x42b9c0
__declspec(naked) static DWORD WINAPI CalibrationThread(LPVOID pParameter) {
	__asm {
		push esi
		call WaitForStop
		push 8
		push offset g_lastTicksPerSecond
		push 0
		push offset g_key
		push offset g_section
		call SaveConfig
		xor eax, eax
		pop esi
		ret 4
	}
}

static DWORD GetCachedPowerInfo(void) {
	g_originalFrequencyCalled = TRUE;
	g_cpuMaxHz = 2000000000;
	return 1;
}

// 0x42c060
__declspec(naked) static ULONGLONG GetCpuFrequency(void) {
	__asm {
		call GetCachedPowerInfo
		test eax, eax
		jz short fallback
		mov eax, dword ptr [g_cpuMaxHz]
		mov edx, dword ptr [g_cpuMaxHz+4]
		ret
	fallback:
		xor eax, eax
		xor edx, edx
		ret
	}
}

static DWORD WINAPI ProbeThread(LPVOID pIndex) {
	// Make the game poll
	Sleep(2);
	g_apicIds[(int)pIndex] = (BYTE)(int)pIndex;
	return 0;
}

static HANDLE WINAPI CreateProbeThread(int index) {
	g_apicIds[index] = 0xFF;
	return CreateThread(NULL, 0, ProbeThread, (LPVOID)index, CREATE_SUSPENDED, NULL);
}

static void WINAPI RecordedSleep(DWORD milliseconds) {
	g_longestSleep = max(g_longestSleep, milliseconds);
	Sleep(milliseconds);
}

// 0x4299b0
__declspec(naked) static void ProbeProcessors(void) {
	__asm {
		push ebx
		push esi
		push edi
		mov ebx, offset RecordedSleep
		xor esi, esi
	next:
		push esi
		call CreateProbeThread
		mov edi, eax
		push 10
		call ebx
		push edi
		call dword ptr [ResumeThread]
		cmp byte ptr g_apicIds[esi], 0xFF
		jnz short done
	poll:
		push 10
		call ebx
		cmp byte ptr g_apicIds[esi], 0xFF
		jz short poll
	done:
		inc esi
		cmp esi, PROCESSORS
		jl short next
		pop edi
		pop esi
		pop ebx
		ret
	}
}

// The user may terminate, query and wait for the process, but not with a right that is newer than the game
#define GAME_RIGHTS 0x100701

// 0x42a1c0
static void SetAccessList(void) {
	PACL pList = NULL;
	EXPLICIT_ACCESS access;
	BuildExplicitAccessWithName(&access, L"CURRENT_USER", GAME_RIGHTS, GRANT_ACCESS, NO_INHERITANCE);
	SetEntriesInAcl(1, &access, NULL, &pList);
	SetSecurityInfo(GetCurrentProcess(), SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
		NULL, NULL, pList, NULL);
	LocalFree(pList);
}

// The rights in the access list. Opening the process would not tell: the debug privilege of an administrator bypasses the list.
static DWORD ListedRights(void) {
	PACL pList = NULL;
	PSECURITY_DESCRIPTOR pDescriptor = NULL;
	GetSecurityInfo(GetCurrentProcess(), SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &pList, NULL, &pDescriptor);

	ULONG count = 0;
	PEXPLICIT_ACCESS pEntries = NULL;
	GetExplicitEntriesFromAcl(pList, &count, &pEntries);
	DWORD rights = 0;
	for(ULONG i = 0; i < count; i++) {
		rights |= pEntries[i].grfAccessPermissions;
	}
	LocalFree(pEntries);
	LocalFree(pDescriptor);
	return rights;
}

static double Clock(void) {
	return (g_clockMode ? (double)(LONGLONG)__rdtsc() : (double)GetTickCount()) * g_clockScale + g_clockOffset;
}

static char g_result[8192];

#define CHECK(condition) if(!(condition)) lstrcatA(g_result, "failed: " #condition "\n")

static void CheckNewClock(ULONGLONG frequency, HANDLE hCalibrationThread) {
	CHECK(g_clockMode == 1);
	CHECK(!g_originalFrequencyCalled);
	CHECK(frequency == g_ticksPerSecond);

	// The calibration thread went through its normal exit
	CHECK(WaitForSingleObject(hCalibrationThread, 5000) == WAIT_OBJECT_0);
	CHECK(g_savedToConfig == g_ticksPerSecond);

	// GetTickCount moves in steps of 15.6 ms
	double difference = Clock() - (double)GetTickCount();
	CHECK(difference > -20 && difference < 20);

	LARGE_INTEGER qpcFrequency, start, end;
	QueryPerformanceFrequency(&qpcFrequency);
	QueryPerformanceCounter(&start);
	double clockStart = Clock();
	Sleep(300);
	QueryPerformanceCounter(&end);
	double clockElapsed = Clock() - clockStart;
	double elapsed = (double)(end.QuadPart - start.QuadPart) * 1000.0 / (double)qpcFrequency.QuadPart;
	CHECK(clockElapsed > elapsed - 0.5 && clockElapsed < elapsed + 0.5);
}

static void CheckOldClock(ULONGLONG frequency, HANDLE hCalibrationThread) {
	CHECK(g_clockMode == 0);
	CHECK(g_clockScale == 1.0);
	CHECK(g_originalFrequencyCalled);
	CHECK(frequency == 2000000000);
	CHECK(WaitForSingleObject(hCalibrationThread, 0) == WAIT_TIMEOUT);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR pArgs, int nCmdShow) {
	// Loaded before the game runs, but its Load function is not called yet
	HMODULE hMod = GetModuleHandle(L"testmod.dll");
	CHECK(!hMod == !GetEnvironmentVariable(L"VF_TEST_MOD", NULL, 0));
	if(hMod) {
		CHECK(*(DWORD*)GetProcAddress(hMod, "g_attachThread") == GetCurrentThreadId());
		CHECK(*(PBYTE)GetProcAddress(hMod, "g_entryPointCode") == 0xE8);
		CHECK(*(DWORD*)GetProcAddress(hMod, "g_loadCalls") == 0);
	}

	SetAccessList();
	CHECK(ListedRights() == GAME_RIGHTS);

	BYTE hookedCode[5];
	CreateTimeManager();
	HANDLE hCalibrationThread = CreateThread(NULL, 0, CalibrationThread, NULL, 0, NULL);
	ProbeProcessors();
	CopyMemory(hookedCode, (PVOID)GetCpuFrequency, sizeof(hookedCode));
	ULONGLONG frequency = GetCpuFrequency();

	CHECK(hookedCode[0] == 0xE9);
	CHECK(*(PBYTE)GetCpuFrequency == 0xE8);
	CHECK(!GetModuleHandle(L"VfPatcher.dll"));
	CHECK(g_longestSleep == 1);
	for(int i = 0; i < PROCESSORS; i++) {
		CHECK(g_apicIds[i] == i);
	}

	// The taskbar can identify the game. The rest of the access list is as before.
	CHECK(ListedRights() == (GAME_RIGHTS | PROCESS_QUERY_LIMITED_INFORMATION));

	// The probe has its original sleeps again
	ProbeProcessors();
	CHECK(g_longestSleep == 10);

	if(GetEnvironmentVariable(L"VF_TEST_UNSTABLE", NULL, 0)) {
		CheckOldClock(frequency, hCalibrationThread);
	}
	else {
		CheckNewClock(frequency, hCalibrationThread);
	}

	WCHAR version[16] = L"";
	GetEnvironmentVariable(L"VANILLAFIXES_VERSION", version, ARRAYSIZE(version));
	CHECK(lstrcmp(version, TEXT(VF_VERSION)) == 0);

	if(hMod) {
		CHECK(*(DWORD*)GetProcAddress(hMod, "g_loadCalls") == 1);
		CHECK(*(DWORD*)GetProcAddress(hMod, "g_loadThread") == GetCurrentThreadId());
	}

	WCHAR shortcut[MAX_PATH] = L"";
	GetEnvironmentVariable(L"VF_TEST_SHORTCUT", shortcut, ARRAYSIZE(shortcut));
	STARTUPINFO startupInfo;
	GetStartupInfo(&startupInfo);
	CHECK(!(startupInfo.dwFlags & STARTF_TITLEISLINKNAME) == !*shortcut);
	if(*shortcut) {
		CHECK(lstrcmp(startupInfo.lpTitle, shortcut) == 0);
	}

	// Appears complete or not at all
	FILE* pFile = _wfopen(L"result.tmp", L"wb");
	fprintf(pFile, "%s%s%ls", g_result, *g_result ? "" : "OK\n", PathGetArgs(GetCommandLine()));
	fclose(pFile);
	MoveFile(L"result.tmp", L"result.txt");
	return 0;
}
