#include <windows.h>
#include <aclapi.h>
#include <mmsystem.h>
#include <stdarg.h>
#include <stdio.h>

#include "os.h"

int MessageBoxF(UINT type, LPCWSTR pFormat, ...) {
	// Room for a long list of DLLs
	static WCHAR text[4096];

	va_list args;
	va_start(args, pFormat);
	vswprintf(text, ARRAYSIZE(text), pFormat, args);
	va_end(args);

	return MessageBox(NULL, text, L"VanillaFixes", type | MB_SETFOREGROUND);
}

void DebugOutputF(LPCWSTR pFormat, ...) {
	WCHAR text[512] = L"VanillaFixes: ";
	int prefix = lstrlen(text);

	va_list args;
	va_start(args, pFormat);
	vswprintf(text + prefix, ARRAYSIZE(text) - prefix, pFormat, args);
	va_end(args);

	OutputDebugString(text);
}

LPWSTR GetLastErrorMessage(void) {
	LPWSTR pText = NULL;
	DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
	if(!FormatMessage(flags, NULL, GetLastError(), 0, (LPWSTR)&pText, 0, NULL)) {
		pText = LocalAlloc(LPTR, sizeof(L"Unknown error"));
		if(pText) {
			lstrcpy(pText, L"Unknown error");
		}
	}
	return pText;
}

typedef BOOL (WINAPI* PSET_PROCESS_DPI_AWARENESS_CONTEXT)(DPI_AWARENESS_CONTEXT);

void EnableDPIAwareness(void) {
	// Windows 10 1703 and later. The game scales its own interface, so per-monitor awareness just stops Windows from blurring it.
	PSET_PROCESS_DPI_AWARENESS_CONTEXT pSetContext =
		(PSET_PROCESS_DPI_AWARENESS_CONTEXT)GetProcAddress(GetModuleHandle(L"user32"), "SetProcessDpiAwarenessContext");

	if(!pSetContext || !pSetContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
		SetProcessDPIAware();
	}
}

// Exported by ntdll.dll, not declared in the SDK
typedef LONG (NTAPI* PNT_SET_TIMER_RESOLUTION)(ULONG desired, BOOLEAN set, PULONG pCurrent);

void IncreaseTimerResolution(void) {
	// A process has one timer resolution request. winmm tracks timeBeginPeriod callers and releases the request when the last
	// one calls timeEndPeriod, which a mod may do. Holding our own timeBeginPeriod open keeps the request alive.
	timeBeginPeriod(1);

	// timeBeginPeriod stops at 1 ms; the kernel accepts 0.5 ms (units of 100 ns)
	PNT_SET_TIMER_RESOLUTION pNtSetTimerResolution =
		(PNT_SET_TIMER_RESOLUTION)GetProcAddress(GetModuleHandle(L"ntdll"), "NtSetTimerResolution");
	if(pNtSetTimerResolution) {
		ULONG current;
		pNtSetTimerResolution(5000, TRUE, &current);
	}
}

typedef BOOL (WINAPI* PSET_PROCESS_INFORMATION)(HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);

void DisablePowerThrottling(void) {
	// Windows 8 and later
	PSET_PROCESS_INFORMATION pSetProcessInformation =
		(PSET_PROCESS_INFORMATION)GetProcAddress(GetModuleHandle(L"kernel32"), "SetProcessInformation");
	if(!pSetProcessInformation) {
		return;
	}

	// Each call replaces the whole state: a feature not in ControlMask goes back to the system default. So both go in one call.
	// StateMask 0 turns the controlled features off.
	PROCESS_POWER_THROTTLING_STATE state = {0};
	state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
	state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;

	if(!pSetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state))) {
		// Windows 10 rejects the timer resolution flag, which it never ignores anyway
		state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
		pSetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state));
	}
}

void AllowTaskbarGrouping(void) {
	PACL pList = NULL;
	PSECURITY_DESCRIPTOR pDescriptor = NULL;
	if(GetSecurityInfo(GetCurrentProcess(), SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &pList, NULL,
		&pDescriptor) != ERROR_SUCCESS) {
		return;
	}

	// Without a list, everything is allowed already
	PACL pNewList = NULL;
	EXPLICIT_ACCESS access;
	BuildExplicitAccessWithName(&access, L"CURRENT_USER", PROCESS_QUERY_LIMITED_INFORMATION, GRANT_ACCESS, NO_INHERITANCE);
	if(pList && SetEntriesInAcl(1, &access, pList, &pNewList) == ERROR_SUCCESS) {
		SetSecurityInfo(GetCurrentProcess(), SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
			NULL, NULL, pNewList, NULL);
	}
	LocalFree(pNewList);
	LocalFree(pDescriptor);
}
