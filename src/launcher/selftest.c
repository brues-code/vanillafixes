#include <windows.h>
#include <shlwapi.h>
#include <d3d9.h>

#include "os.h"
#include "selftest.h"

VF_SELFTEST_RESULT RunSelfTest(LPCWSTR pLauncherPath, LPCWSTR pDirectory) {
	WCHAR cmdLine[MAX_PATH + 32];
	wsprintf(cmdLine, L"\"%ls\" %ls", pLauncherPath, VF_SELFTEST_ARG);

	STARTUPINFO startupInfo = { sizeof(startupInfo) };
	PROCESS_INFORMATION process;
	if(!CreateProcess(pLauncherPath, cmdLine, NULL, NULL, FALSE, 0, NULL, pDirectory, &startupInfo, &process)) {
		return VF_SELFTEST_CRASHED;
	}

	DWORD result = VF_SELFTEST_CRASHED;
	if(WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0) {
		GetExitCodeProcess(process.hProcess, &result);
	}
	else {
		TerminateProcess(process.hProcess, VF_SELFTEST_CRASHED);
	}

	CloseHandle(process.hProcess);
	CloseHandle(process.hThread);
	return (VF_SELFTEST_RESULT)result;
}

LPCWSTR SelfTestResultText(VF_SELFTEST_RESULT result) {
	switch(result) {
		case VF_SELFTEST_SUCCESS: return L"Success";
		case VF_SELFTEST_D3D9_NOT_LOADED: return L"d3d9.dll could not be loaded";
		case VF_SELFTEST_D3DCREATE9_NOT_FOUND: return L"Direct3DCreate9 was not found in d3d9.dll";
		case VF_SELFTEST_D3DCREATE9_FAILED: return L"Direct3DCreate9 failed";
		case VF_SELFTEST_NO_ADAPTERS: return L"No graphics adapters were found";
		default: return L"The test crashed";
	}
}

typedef LPDIRECT3D9 (WINAPI* PDIRECT3D_CREATE_9)(UINT);

int SelfTestMain(LPCWSTR pDirectory) {
	WCHAR path[MAX_PATH];
	PathCombine(path, pDirectory, L"d3d9.dll");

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

	UINT adapters = IDirect3D9_GetAdapterCount(pD3D9);
	IDirect3D9_Release(pD3D9);

	// Do not unload d3d9.dll: some drivers and overlays crash on the way out, and the result is already known
	return adapters > 0 ? VF_SELFTEST_SUCCESS : VF_SELFTEST_NO_ADAPTERS;
}
