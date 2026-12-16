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
// Starts the game suspended, loads VfPatcher.dll and the DLLs in dlls.txt into it, and lets it run. The first argument is the
// game executable if it ends with ".exe"; otherwise WoW.exe next to the launcher. Everything else goes to the game as it is.

// How long a DLL may take to load. Security software can stall remote threads for a long time.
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

// Load a DLL into the suspended game. On failure the game is terminated and the message names the file.
static BOOL InjectDLL(HANDLE hProcess, LPCWSTR pPath, LPCWSTR pAdvice) {
	LPCWSTR pName = PathFindFileName(pPath);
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
			L"%ls could not be loaded because the game process could not be accessed: %ls\r\n"
			L"Antivirus software can cause this.", pName, pError);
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
		MessageBoxF(MB_ICONERROR, finished ? L"%ls could not be loaded.\r\n\r\n%ls" : L"%ls took too long to load.\r\n\r\n%ls",
			pName, pAdvice);
		return FALSE;
	}
	return TRUE;
}

// Ask once per change of dlls.txt whether its DLLs may be loaded
static BOOL ConfirmList(const VF_DLL_LIST* pList) {
	if(!pList || pList->count == 0 || LoaderIsListAccepted(pList)) {
		return TRUE;
	}

	LPWSTR pText = LoaderListText(pList, FALSE);
	int button = MessageBoxF(MB_OKCANCEL | MB_ICONEXCLAMATION,
		L"VanillaFixes will load additional DLLs listed in dlls.txt:\r\n"
		L"%ls\r\n\r\n"
		L"If you don't agree, press Cancel. This reminder will be shown when the list of files has changed.", pText);
	LocalFree(pText);

	if(button != IDOK) {
		return FALSE;
	}
	LoaderAcceptList(pList);
	return TRUE;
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
		return SelfTestMain(directory);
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

	// "<game> <arguments>", the game quoted
	WCHAR cmdLine[32768];
	wsprintf(cmdLine, L"\"%ls\"%ls%ls", gamePath, *pGameArgs ? L" " : L"", pGameArgs);

	// Shortcut settings such as "Run: Maximized" are meant for the game
	STARTUPINFO startupInfo = { sizeof(startupInfo) };
	startupInfo.dwFlags = STARTF_USESHOWWINDOW;
	startupInfo.wShowWindow = (WORD)nCmdShow;

	// Suspended, so that VfPatcher.dll sees the game before it has run a single instruction
	PROCESS_INFORMATION game;
	if(!CreateProcess(gamePath, cmdLine, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &startupInfo, &game)) {
		LPWSTR pError = GetLastErrorMessage();
		MessageBoxF(MB_ICONERROR,
			L"%ls could not be started: %ls\r\n"
			L"This can happen if compatibility mode or \"Run as administrator\" is enabled for the file.",
			PathFindFileName(gamePath), pError);
		LocalFree(pError);
		return 1;
	}

	// VfPatcher.dll first: it must be present while the other DLLs initialize. Then dlls.txt in order, one at a time.
	BOOL loaded = InjectDLL(game.hProcess, patcherPath, L"Make sure you have a 1.12.1 game client (build 5875).");
	for(int i = 0; loaded && pList && i < pList->count; i++) {
		loaded = InjectDLL(game.hProcess, pList->paths[i],
			L"The file may be damaged, made for another version of the game, or need something that is not installed, such as "
			L"the x86 Visual C++ Redistributable. Remove it from dlls.txt to start the game without it.");
	}
	LocalFree(pList);
	if(!loaded) {
		return 1;
	}

	ResumeThread(game.hThread);

	// With DXVK (d3d9.dll next to the launcher), check that it works while the game is still loading
	WCHAR d3d9Path[MAX_PATH];
	PathCombine(d3d9Path, directory, L"d3d9.dll");
	if(PathFileExists(d3d9Path)) {
		VF_SELFTEST_RESULT result = RunSelfTest(launcherPath, directory);
		if(result != VF_SELFTEST_SUCCESS) {
			// Hold the game so it cannot crash while the user reads this
			SuspendThread(game.hThread);
			int button = MessageBoxF(MB_YESNO | MB_DEFBUTTON2 | MB_ICONERROR,
				L"DXVK self-test failed: %ls (0x%lX). The game will probably crash.\r\n\r\n"
				L"This is usually caused by missing Vulkan 1.3 support. Update your graphics drivers, or remove d3d9.dll to run "
				L"the game without DXVK. The DXVK log \"VanillaFixes_d3d9.log\" may have more information.\r\n\r\n"
				L"Continue anyway?", SelfTestResultText(result), (DWORD)result);
			if(button == IDYES) {
				ResumeThread(game.hThread);
			}
			else {
				TerminateProcess(game.hProcess, 1);
			}
		}
	}

	CloseHandle(game.hProcess);
	CloseHandle(game.hThread);
	return 0;
}
