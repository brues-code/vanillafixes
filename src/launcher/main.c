#include <windows.h>
#include <shlwapi.h>

#ifdef _MSC_VER
#include <intrin.h>
#else
#include <cpuid.h>
#endif

#include "loader.h"
#include "os.h"

#include "selftest.h"

// VanillaFixes.exe [game.exe] [arguments for the game]
//
// Starts the game suspended, loads VfPatcher.dll into it, and lets it run. VfPatcher.dll loads the DLLs in dlls_local.txt and
// dlls.txt. The first argument is the game executable if it ends with ".exe"; otherwise WoW.exe next to the launcher.
// Everything else goes to the game as it is.

// How long VfPatcher.dll may take to load. Security software can stall remote threads for a long time.
#define LOAD_TIMEOUT_MS 30000

// The timestamp counter must tick at a constant rate (CPUID 0x80000007, EDX bit 8)
static BOOL HasInvariantTSC(void) {
	unsigned int info[4] = {0};
#ifdef _MSC_VER
	__cpuid((int*)info, 0x80000000);
	if(info[0] < 0x80000007) {
		return FALSE;
	}
	__cpuid((int*)info, 0x80000007);
#else
	__get_cpuid(0x80000007, &info[0], &info[1], &info[2], &info[3]);
#endif
	return (info[3] & (1 << 8)) != 0;
}

// Load VfPatcher.dll into the suspended game. If that fails, the game is terminated and a message shown.
static BOOL InjectPatcher(HANDLE hProcess, LPCWSTR pPath) {
	// kernel32.dll is at the same address in every 32-bit process
	LPTHREAD_START_ROUTINE pLoadLibrary = (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandle(L"kernel32"), "LoadLibraryW");
	SIZE_T size = (lstrlen(pPath) + 1) * sizeof(WCHAR);

	HANDLE hThread = NULL;
	LPVOID pRemotePath = VirtualAllocEx(hProcess, NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
	if(pRemotePath && WriteProcessMemory(hProcess, pRemotePath, pPath, size, NULL)) {
		hThread = CreateRemoteThread(hProcess, NULL, 0, pLoadLibrary, pRemotePath, 0, NULL);
	}
	if(!hThread) {
		LPWSTR pError = GetLastErrorMessage();
		TerminateProcess(hProcess, 1);
		MessageBoxF(MB_ICONERROR,
			L"VfPatcher.dll could not be loaded because the game process could not be accessed: %ls\r\n"
			L"Antivirus software can cause this.", pError);
		LocalFree(pError);
		return FALSE;
	}

	// LoadLibraryW's return value is the thread's exit code: the module handle, or 0
	DWORD hModule = 0;
	BOOL finished = WaitForSingleObject(hThread, LOAD_TIMEOUT_MS) == WAIT_OBJECT_0;
	if(finished) {
		GetExitCodeThread(hThread, &hModule);
		// Only now is the path no longer in use
		VirtualFreeEx(hProcess, pRemotePath, 0, MEM_RELEASE);
	}
	CloseHandle(hThread);

	if(!hModule) {
		TerminateProcess(hProcess, 1);
		MessageBoxF(MB_ICONERROR, finished ?
			L"VfPatcher.dll could not be loaded. Make sure you have a 1.12.1 game client (build 5875)." :
			L"VfPatcher.dll took too long to load. Antivirus software can cause this.");
		return FALSE;
	}
	return TRUE;
}

// Ask once per change of the list whether its DLLs may be loaded
static BOOL ConfirmList(const VF_DLL_LIST* pList) {
	if(!pList || pList->count == 0 || LoaderIsListAccepted(pList)) {
		return TRUE;
	}

	LPWSTR pText = LoaderListText(pList, FALSE);
	int button = MessageBoxF(MB_OKCANCEL | MB_ICONEXCLAMATION,
		L"VanillaFixes will load additional DLLs listed in dlls_local.txt and dlls.txt:\r\n"
		L"%ls\r\n\r\n"
		L"If you don't agree, press Cancel. This reminder will be shown when the list of files has changed.", pText);
	LocalFree(pText);

	if(button != IDOK) {
		return FALSE;
	}
	LoaderAcceptList(pList);
	return TRUE;
}

static BOOL DisableDXVK(LPCWSTR pGameDirectory) {
	WCHAR path[MAX_PATH];
	WCHAR disabledPath[MAX_PATH];
	if(PathCombine(path, pGameDirectory, L"d3d9.dll") && PathCombine(disabledPath, pGameDirectory, L"d3d9.dll.disabled") &&
		MoveFileEx(path, disabledPath, MOVEFILE_REPLACE_EXISTING)) {
		return TRUE;
	}

	LPWSTR pError = GetLastErrorMessage();
	MessageBoxF(MB_ICONERROR, L"d3d9.dll could not be renamed: %ls", pError);
	LocalFree(pError);
	return FALSE;
}

// Test DXVK and let the user decide what to do if it does not work. Returns FALSE if the game should not start.
static BOOL CheckDXVK(LPCWSTR pLauncherPath, LPCWSTR pGameDirectory) {
	DWORD result = SelfTestRun(pLauncherPath, pGameDirectory);
	if(result == VF_SELFTEST_SUCCESS) {
		return TRUE;
	}

	int button = MessageBoxF(MB_YESNOCANCEL | MB_ICONERROR,
		L"DXVK self-test failed: %ls (0x%lX). The game will probably crash with DXVK.\r\n\r\n"
		L"This is usually caused by missing Vulkan 1.3 support. Updating your graphics drivers may help. The DXVK log "
		L"\"VanillaFixes_d3d9.log\" may have more information.\r\n\r\n"
		L"Start the game without DXVK? Yes renames d3d9.dll to d3d9.dll.disabled. No starts the game with DXVK anyway.",
		SelfTestResultText(result), result);
	return button == IDNO || (button == IDYES && DisableDXVK(pGameDirectory));
}

// Start the game in its own directory with VfPatcher.dll loaded before its first instruction
static BOOL StartGame(LPCWSTR pGamePath, LPWSTR pCmdLine, LPCWSTR pGameDirectory, int showWindow, LPCWSTR pPatcherPath) {
	// Shortcut settings such as "Run: Maximized" are meant for the game
	STARTUPINFO startupInfo = { sizeof(startupInfo) };
	startupInfo.dwFlags = STARTF_USESHOWWINDOW;
	startupInfo.wShowWindow = (WORD)showWindow;

	PROCESS_INFORMATION game;
	if(!CreateProcess(pGamePath, pCmdLine, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, pGameDirectory, &startupInfo, &game)) {
		LPWSTR pError = GetLastErrorMessage();
		MessageBoxF(MB_ICONERROR,
			L"%ls could not be started: %ls\r\n"
			L"This can happen if compatibility mode or \"Run as administrator\" is enabled for the file.",
			PathFindFileName(pGamePath), pError);
		LocalFree(pError);
		return FALSE;
	}

	BOOL injected = InjectPatcher(game.hProcess, pPatcherPath);
	if(injected) {
		ResumeThread(game.hThread);
	}
	CloseHandle(game.hProcess);
	CloseHandle(game.hThread);
	return injected;
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR pArgs, int nCmdShow) {
	WCHAR launcherPath[MAX_PATH];
	WCHAR directory[MAX_PATH];
	GetModuleFileName(NULL, launcherPath, MAX_PATH);
	lstrcpy(directory, launcherPath);
	PathRemoveFileSpec(directory);

	// The game's arguments, exactly as typed. The first word of the command line is this program.
	LPWSTR pGameArgs = PathGetArgs(GetCommandLine());
	if(StrCmpI(pGameArgs, VF_SELFTEST_ARG) == 0) {
		SelfTestMain();
	}

	EnableDPIAwareness();

	if(!HasInvariantTSC()) {
		MessageBoxF(MB_ICONERROR,
			L"Your processor does not support the \"Invariant TSC\" feature.\r\n\r\n"
			L"VanillaFixes can only work reliably on modern (2007+) Intel and AMD processors.");
		return 1;
	}

	// An executable as the first argument replaces WoW.exe
	WCHAR gamePath[MAX_PATH];
	WCHAR firstArg[MAX_PATH];
	lstrcpyn(firstArg, pGameArgs, MAX_PATH);
	PathRemoveArgs(firstArg);
	PathUnquoteSpaces(firstArg);
	if(StrCmpI(PathFindExtension(firstArg), L".exe") == 0) {
		if(PathIsRelative(firstArg)) {
			PathCombine(gamePath, directory, firstArg);
		}
		else {
			lstrcpy(gamePath, firstArg);
		}
		pGameArgs = PathGetArgs(pGameArgs);
	}
	else {
		PathCombine(gamePath, directory, L"WoW.exe");
	}

	WCHAR patcherPath[MAX_PATH];
	PathCombine(patcherPath, directory, L"VfPatcher.dll");

	if(!PathFileExists(gamePath)) {
		MessageBoxF(MB_ICONERROR, L"%ls was not found. Extract VanillaFixes into the game directory.", PathFindFileName(gamePath));
		return 1;
	}
	if(!PathFileExists(patcherPath)) {
		MessageBoxF(MB_ICONERROR, L"VfPatcher.dll was not found. Extract all files of VanillaFixes into the game directory.");
		return 1;
	}

	VF_DLL_LIST* pList = LoaderReadList(directory);
	if(!ConfirmList(pList)) {
		return 1;
	}

	WCHAR gameDirectory[MAX_PATH];
	lstrcpy(gameDirectory, gamePath);
	PathRemoveFileSpec(gameDirectory);

	// "<game> <arguments>", the game quoted
	LPWSTR pCmdLine = LocalAlloc(LMEM_FIXED, (lstrlen(gamePath) + lstrlen(pGameArgs) + 4) * sizeof(WCHAR));
	if(!pCmdLine) {
		return 1;
	}
	lstrcpy(pCmdLine, L"\"");
	lstrcat(pCmdLine, gamePath);
	lstrcat(pCmdLine, *pGameArgs ? L"\" " : L"\"");
	lstrcat(pCmdLine, pGameArgs);

	BOOL started = CheckDXVK(launcherPath, gameDirectory) &&
		StartGame(gamePath, pCmdLine, gameDirectory, nCmdShow, patcherPath);
	LocalFree(pCmdLine);
	LocalFree(pList);
	return started ? 0 : 1;
}
