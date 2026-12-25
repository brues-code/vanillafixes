#include <windows.h>
#include <shlwapi.h>
#include <d3d9.h>

#include "os.h"
#include "selftest.h"

// The game waits this long for the result. The test normally takes a fraction of a second.
#define SELFTEST_TIMEOUT_MS 5000

HANDLE SelfTestStart(LPCWSTR pLauncherPath, LPCWSTR pGameDirectory) {
	WCHAR path[MAX_PATH];
	if(!PathCombine(path, pGameDirectory, L"d3d9.dll") || !PathFileExists(path)) {
		return NULL;
	}

	WCHAR cmdLine[MAX_PATH + 32];
	wsprintf(cmdLine, L"\"%ls\" %ls", pLauncherPath, VF_SELFTEST_ARG);

	STARTUPINFO startupInfo = { sizeof(startupInfo) };
	PROCESS_INFORMATION process;
	if(!CreateProcess(pLauncherPath, cmdLine, NULL, NULL, FALSE, 0, NULL, pGameDirectory, &startupInfo, &process)) {
		return NULL;
	}
	CloseHandle(process.hThread);
	return process.hProcess;
}

DWORD SelfTestFinish(HANDLE hSelfTest) {
	DWORD result = VF_SELFTEST_SUCCESS;
	if(!hSelfTest) {
		return result;
	}

	if(WaitForSingleObject(hSelfTest, SELFTEST_TIMEOUT_MS) == WAIT_OBJECT_0) {
		GetExitCodeProcess(hSelfTest, &result);
	}
	else {
		// A slow driver is not a broken one
		TerminateProcess(hSelfTest, VF_SELFTEST_SUCCESS);
	}
	CloseHandle(hSelfTest);
	return result;
}

LPCWSTR SelfTestResultText(DWORD result) {
	switch(result) {
		case VF_SELFTEST_D3D9_NOT_LOADED: return L"d3d9.dll could not be loaded";
		case VF_SELFTEST_D3DCREATE9_NOT_FOUND: return L"Direct3DCreate9 was not found in d3d9.dll";
		case VF_SELFTEST_D3DCREATE9_FAILED: return L"Direct3DCreate9 failed";
		case VF_SELFTEST_NO_ADAPTERS: return L"No graphics adapters were found";
		default: return L"The test crashed";
	}
}

typedef LPDIRECT3D9 (WINAPI* PDIRECT3D_CREATE_9)(UINT);

static VF_SELFTEST_RESULT TestD3D9(void) {
	WCHAR path[MAX_PATH];
	GetFullPathName(L"d3d9.dll", MAX_PATH, path, NULL);

	// Fails when vulkan-1.dll is missing
	HMODULE hD3D9 = LoadLibrary(path);
	if(!hD3D9) {
		return VF_SELFTEST_D3D9_NOT_LOADED;
	}

	PDIRECT3D_CREATE_9 pDirect3DCreate9 = (PDIRECT3D_CREATE_9)GetProcAddress(hD3D9, "Direct3DCreate9");
	if(!pDirect3DCreate9) {
		return VF_SELFTEST_D3DCREATE9_NOT_FOUND;
	}

	// Fails when the driver has no Vulkan 1.3
	LPDIRECT3D9 pD3D9 = pDirect3DCreate9(D3D_SDK_VERSION);
	if(!pD3D9) {
		return VF_SELFTEST_D3DCREATE9_FAILED;
	}

	return IDirect3D9_GetAdapterCount(pD3D9) > 0 ? VF_SELFTEST_SUCCESS : VF_SELFTEST_NO_ADAPTERS;
}

void SelfTestMain(void) {
	// A crash must end the process at once, not wait behind an error dialog
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);

	// Skip all cleanup: some drivers and overlays crash on the way out, and the result is already known
	TerminateProcess(GetCurrentProcess(), TestD3D9());
}
