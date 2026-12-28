// Tests for the DLL lists and the calibration, and of the launcher and VfPatcher.dll with a fake game.
// Message boxes open and close on their own while this runs.

#include <windows.h>
#include <shlwapi.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>

#include "loader.h"

// Compile the calibration against a timestamp counter that can misbehave
static BOOL g_unstable;
static unsigned __int64 TestTSC(void) {
	static unsigned __int64 jump;
	if(g_unstable) {
		jump += 1000000000;
	}
	return __rdtsc() + jump;
}
#define __rdtsc TestTSC
#include "../src/dll/tsc.c"
#undef __rdtsc

static int g_failures;

#define CHECK(condition) \
	do { \
		if(!(condition)) { \
			printf("tests.c:%d: failed: %s\n", __LINE__, #condition); \
			g_failures++; \
		} \
	} while(0)

enum { LAUNCHER, PATCHER, UNSTABLE_PATCHER, GAME, MOD, DXVK, FILE_COUNT };
static WCHAR g_files[FILE_COUNT][MAX_PATH];

// ---- A directory per test

static WCHAR g_directory[MAX_PATH];

static LPCWSTR InDirectory(LPCWSTR pName) {
	static WCHAR paths[4][MAX_PATH];
	static int next;
	LPWSTR pPath = paths[next++ % 4];
	PathCombine(pPath, g_directory, pName);
	return pPath;
}

static void NewDirectory(void) {
	static int count;
	WCHAR temp[MAX_PATH];
	GetTempPath(MAX_PATH, temp);
	// A space in the path, as in "Program Files"
	swprintf(g_directory, MAX_PATH, L"%lsvf test %lu %d", temp, GetCurrentProcessId(), count++);
	CreateDirectory(g_directory, NULL);
}

static void DeleteTree(LPCWSTR pDirectory) {
	WCHAR path[MAX_PATH];
	WIN32_FIND_DATA data;
	PathCombine(path, pDirectory, L"*");
	HANDLE hFind = FindFirstFile(path, &data);
	if(hFind == INVALID_HANDLE_VALUE) {
		return;
	}
	do {
		if(lstrcmp(data.cFileName, L".") == 0 || lstrcmp(data.cFileName, L"..") == 0) {
			continue;
		}
		PathCombine(path, pDirectory, data.cFileName);
		if(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			DeleteTree(path);
		}
		else {
			// The game may still be on its way out
			for(int i = 0; !DeleteFile(path) && i < 100; i++) {
				Sleep(20);
			}
		}
	} while(FindNextFile(hFind, &data));
	FindClose(hFind);
	RemoveDirectory(pDirectory);
}

static void WriteTestFile(LPCWSTR pName, const char* pContent) {
	FILE* pFile = _wfopen(InDirectory(pName), L"wb");
	fputs(pContent, pFile);
	fclose(pFile);
}

static BOOL Exists(LPCWSTR pName) {
	return PathFileExists(InDirectory(pName));
}

static void Install(int file, LPCWSTR pName) {
	CHECK(CopyFile(g_files[file], InDirectory(pName), FALSE));
}

// ---- Lists

static BOOL ListIs(LPCWSTR pExpected) {
	VF_DLL_LIST* pList = LoaderReadList(g_directory);
	LPWSTR pText = pList ? LoaderListText(pList, FALSE) : NULL;
	BOOL equal = pText && lstrcmp(pText, pExpected) == 0;
	if(!equal) {
		printf("list is: %ls\n", pText ? pText : L"(none)");
	}
	LocalFree(pText);
	LocalFree(pList);
	return equal;
}

static BOOL IsAccepted(void) {
	VF_DLL_LIST* pList = LoaderReadList(g_directory);
	BOOL accepted = LoaderIsListAccepted(pList);
	LocalFree(pList);
	return accepted;
}

static void Accept(void) {
	VF_DLL_LIST* pList = LoaderReadList(g_directory);
	LoaderAcceptList(pList);
	LocalFree(pList);
}

static void TestLists(void) {
	NewDirectory();
	CHECK(!LoaderReadList(g_directory));

	CreateDirectory(InDirectory(L"dll"), NULL);
	CreateDirectory(InDirectory(L"dll_local"), NULL);
	WriteTestFile(L"a.dll", "");
	WriteTestFile(L"b.dll", "");
	WriteTestFile(L"dll\\nampower.dll", "");
	WriteTestFile(L"dll_local\\nampower.dll", "");

	WriteTestFile(L"dlls.txt", "\xEF\xBB\xBF# comment\r\n \"b.dll\"\t\r\n\r\nmissing.dll\r\ndll\r\ndll/nampower.dll\r\na.dll\nB.DLL");
	CHECK(ListIs(L"b.dll\r\ndll\\nampower.dll\r\na.dll"));

	// The player's list comes first, and its copy of a file replaces the other launcher's
	WriteTestFile(L"dlls_local.txt", "a.dll\r\ndll_local\\nampower.dll\r\n");
	CHECK(ListIs(L"a.dll\r\ndll_local\\nampower.dll\r\nb.dll"));

	CHECK(!IsAccepted());
	Accept();
	CHECK(IsAccepted());

	// Still there when dlls.txt is gone, but the list has changed
	DeleteFile(InDirectory(L"dlls.txt"));
	CHECK(ListIs(L"a.dll\r\ndll_local\\nampower.dll"));
	CHECK(!IsAccepted());

	// Names that only a linguistic comparison takes for the same (U+00AD is a soft hyphen)
	WriteTestFile(L"a\x00AD.dll", "");
	WriteTestFile(L"dlls_local.txt", "a.dll");
	Accept();
	WriteTestFile(L"dlls_local.txt", "a\xC2\xAD.dll");
	CHECK(!IsAccepted());
	WriteTestFile(L"dlls_local.txt", "a.dll\na\xC2\xAD.dll");
	CHECK(ListIs(L"a.dll\r\na\x00AD.dll"));

	WriteTestFile(L"dlls_local.txt", "# nothing");
	Accept();
	CHECK(!Exists(L"dlls.txt.cache"));
	DeleteTree(g_directory);
}

// ---- Calibration

static void TestCalibration(void) {
	VF_TIME_SAMPLE start = TimeSample();
	LONGLONG rate = TimeCalibrate(&start, 100);
	CHECK(rate > 0);

	// A counter that jumped before the first measurement: the next attempt is good
	start = TimeSample();
	start.tsc -= 1000000000000;
	LONGLONG second = TimeCalibrate(&start, 100);
	CHECK(second > rate * 0.9999 && second < rate * 1.0001);

	start = TimeSample();
	g_unstable = TRUE;
	CHECK(TimeCalibrate(&start, 100) == 0);
	g_unstable = FALSE;
}

// ---- Launcher and DLL

// pShortcut is the .lnk file that Windows would name as the origin, or NULL
static HANDLE LaunchFrom(LPWSTR pShortcut, LPCWSTR pArgs) {
	int size = lstrlen(pArgs) + MAX_PATH + 8;
	LPWSTR pCmdLine = malloc(size * sizeof(WCHAR));
	swprintf(pCmdLine, size, L"\"%ls\" %ls", InDirectory(L"VanillaFixes.exe"), pArgs);

	// Not started from the game directory
	WCHAR windows[MAX_PATH];
	GetWindowsDirectory(windows, MAX_PATH);
	STARTUPINFO startupInfo = { sizeof(startupInfo) };
	startupInfo.dwFlags = pShortcut ? STARTF_TITLEISLINKNAME : 0;
	startupInfo.lpTitle = pShortcut;
	PROCESS_INFORMATION process = {0};
	// As if started from Explorer. Whatever runs the tests may have turned off the error messages of Windows, which is inherited.
	CHECK(CreateProcess(NULL, pCmdLine, NULL, NULL, FALSE, CREATE_DEFAULT_ERROR_MODE, NULL, windows, &startupInfo, &process));
	CloseHandle(process.hThread);
	free(pCmdLine);
	return process.hProcess;
}

static HANDLE Launch(LPCWSTR pArgs) {
	return LaunchFrom(NULL, pArgs);
}

static void ExpectExit(HANDLE hLauncher, DWORD expected) {
	DWORD code = MAXDWORD;
	CHECK(WaitForSingleObject(hLauncher, 15000) == WAIT_OBJECT_0);
	GetExitCodeProcess(hLauncher, &code);
	CHECK(code == expected);
	CloseHandle(hLauncher);
}

// Whether a window belongs to a program in this test's directory. Other tests run at the same time.
static BOOL IsOurs(HWND hWnd) {
	DWORD processId = 0;
	GetWindowThreadProcessId(hWnd, &processId);
	HANDLE hProcess = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
	WCHAR path[MAX_PATH] = L"";
	DWORD size = MAX_PATH;
	BOOL found = hProcess && QueryFullProcessImageName(hProcess, 0, path, &size);
	CloseHandle(hProcess);
	return found && StrStrI(path, PathFindFileName(g_directory)) != NULL;
}

// Wait for a message box with this text and press a button
static void Click(LPCWSTR pExpectedText, int button) {
	for(int i = 0; i < 750; i++) {
		HWND hWnd = NULL;
		while((hWnd = FindWindowEx(NULL, hWnd, L"#32770", L"VanillaFixes")) != NULL) {
			WCHAR text[4096] = L"";
			GetDlgItemText(hWnd, 0xFFFF, text, ARRAYSIZE(text));
			if(IsWindowVisible(hWnd) && IsOurs(hWnd) && StrStr(text, pExpectedText)) {
				PostMessage(hWnd, WM_COMMAND, button, 0);
				for(int j = 0; IsWindow(hWnd) && j < 250; j++) {
					Sleep(20);
				}
				CHECK(!IsWindow(hWnd));
				return;
			}
		}
		Sleep(20);
	}
	printf("no message box with: %ls\n", pExpectedText);
	g_failures++;
}

static void ExpectGame(LPCWSTR pExpectedArgs) {
	for(int i = 0; !Exists(L"result.txt") && i < 750; i++) {
		Sleep(20);
	}

	static char result[16384];
	static char expected[16384];
	ZeroMemory(result, sizeof(result));
	FILE* pFile = _wfopen(InDirectory(L"result.txt"), L"rb");
	if(pFile) {
		fread(result, 1, sizeof(result) - 1, pFile);
		fclose(pFile);
	}
	snprintf(expected, sizeof(expected), "OK\n%ls", pExpectedArgs);
	if(strcmp(result, expected) != 0) {
		printf("game reported: %.500s\n", result);
		g_failures++;
	}
	DeleteFile(InDirectory(L"result.txt"));
}

// The game was closed before it ran
static void ExpectNoGame(void) {
	// The file of a running program cannot be opened for writing
	HANDLE hFile = INVALID_HANDLE_VALUE;
	for(int i = 0; hFile == INVALID_HANDLE_VALUE && i < 750; i++) {
		Sleep(20);
		hFile = CreateFile(InDirectory(L"WoW.exe"), GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
	}
	CHECK(hFile != INVALID_HANDLE_VALUE);
	CloseHandle(hFile);
	CHECK(!Exists(L"result.txt"));
}

static void NewGame(void) {
	NewDirectory();
	Install(LAUNCHER, L"VanillaFixes.exe");
	Install(PATCHER, L"VfPatcher.dll");
	Install(GAME, L"WoW.exe");
}

static void TestLaunch(void) {
	NewGame();
	ExpectExit(Launch(L""), 0);
	ExpectGame(L"");

	SetEnvironmentVariable(L"VF_TEST_SHORTCUT", L"C:\\Some where\\Play.lnk");
	ExpectExit(LaunchFrom(L"C:\\Some where\\Play.lnk", L"-console"), 0);
	ExpectGame(L"-console");
	SetEnvironmentVariable(L"VF_TEST_SHORTCUT", NULL);

	// Another executable, with arguments longer than wsprintf can handle
	CopyFile(InDirectory(L"WoW.exe"), InDirectory(L"WoW tweaked.exe"), FALSE);
	DeleteFile(InDirectory(L"WoW.exe"));
	static WCHAR args[3000];
	static WCHAR allArgs[3100];
	lstrcpy(args, L"-console \"a  b\" ");
	for(int i = lstrlen(args); i < (int)ARRAYSIZE(args) - 1; i++) {
		args[i] = L'x';
	}
	swprintf(allArgs, ARRAYSIZE(allArgs), L"\"WoW tweaked.exe\" %ls", args);
	ExpectExit(Launch(allArgs), 0);
	ExpectGame(args);
	DeleteTree(g_directory);
}

static void TestMods(void) {
	NewGame();
	Install(MOD, L"testmod.dll");
	WriteTestFile(L"dlls_local.txt", "testmod.dll");
	SetEnvironmentVariable(L"VF_TEST_MOD", L"1");

	HANDLE hLauncher = Launch(L"");
	Click(L"testmod.dll", IDCANCEL);
	ExpectExit(hLauncher, 1);
	CHECK(!Exists(L"result.txt"));

	hLauncher = Launch(L"");
	Click(L"testmod.dll", IDOK);
	ExpectExit(hLauncher, 0);
	ExpectGame(L"");

	// Accepted: no question
	ExpectExit(Launch(L""), 0);
	ExpectGame(L"");

	// The game shows a message about a file that is not a DLL and goes on with the next one
	WriteTestFile(L"broken.dll", "");
	WriteTestFile(L"dlls_local.txt", "broken.dll\ntestmod.dll");
	Accept();
	ExpectExit(Launch(L""), 0);
	Click(L"broken.dll could not be loaded", IDCANCEL);
	ExpectGame(L"");

	SetEnvironmentVariable(L"VF_TEST_MOD", NULL);
	DeleteTree(g_directory);
}

static void TestDXVK(void) {
	NewGame();
	Install(DXVK, L"d3d9.dll");
	ExpectExit(Launch(L""), 0);
	ExpectGame(L"");

	SetEnvironmentVariable(L"VF_TEST_DXVK", L"1");
	ExpectExit(Launch(L""), 0);
	Click(L"Direct3DCreate9 failed", IDCANCEL);
	ExpectNoGame();
	CHECK(Exists(L"d3d9.dll"));

	ExpectExit(Launch(L""), 0);
	Click(L"Direct3DCreate9 failed", IDNO);
	ExpectGame(L"");
	CHECK(Exists(L"d3d9.dll"));

	ExpectExit(Launch(L""), 0);
	Click(L"Direct3DCreate9 failed", IDYES);
	ExpectNoGame();
	CHECK(!Exists(L"d3d9.dll"));
	CHECK(Exists(L"d3d9.dll.disabled"));

	// Now without DXVK
	ExpectExit(Launch(L""), 0);
	ExpectGame(L"");
	SetEnvironmentVariable(L"VF_TEST_DXVK", NULL);

	WriteTestFile(L"d3d9.dll", "");
	ExpectExit(Launch(L""), 0);
	Click(L"d3d9.dll could not be loaded", IDCANCEL);
	ExpectNoGame();
	DeleteTree(g_directory);
}

static void TestUnstableCounter(void) {
	NewGame();
	Install(UNSTABLE_PATCHER, L"VfPatcher.dll");
	SetEnvironmentVariable(L"VF_TEST_UNSTABLE", L"1");
	HANDLE hLauncher = Launch(L"");
	// Windows gives the only button of an MB_OK box this ID
	Click(L"timestamp counter", IDCANCEL);
	ExpectExit(hLauncher, 0);
	ExpectGame(L"");
	SetEnvironmentVariable(L"VF_TEST_UNSTABLE", NULL);
	DeleteTree(g_directory);
}

static const struct {
	LPCWSTR pName;
	void (*pRun)(void);
} g_tests[] = {
	{ L"lists", TestLists },
	{ L"calibration", TestCalibration },
	{ L"launch", TestLaunch },
	{ L"mods", TestMods },
	{ L"dxvk", TestDXVK },
	{ L"unstable_counter", TestUnstableCounter },
};

int wmain(int argc, WCHAR** argv) {
	if(argc != FILE_COUNT + 2) {
		printf("Run this with ctest.\n");
		return 1;
	}
	for(int i = 0; i < FILE_COUNT; i++) {
		GetFullPathName(argv[i + 2], MAX_PATH, g_files[i], NULL);
	}

	for(int i = 0; i < (int)ARRAYSIZE(g_tests); i++) {
		if(lstrcmp(argv[1], g_tests[i].pName) == 0) {
			g_tests[i].pRun();
			printf("%d failures\n", g_failures);
			return g_failures != 0;
		}
	}
	printf("There is no test named %ls.\n", argv[1]);
	return 1;
}
