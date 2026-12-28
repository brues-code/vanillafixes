#include <windows.h>
#include <shlwapi.h>
#include <d3d9.h>

#include "os.h"

#include "dxvk.h"

typedef LPDIRECT3D9 (WINAPI* PDIRECT3D_CREATE_9)(UINT);

// Returns NULL if DXVK works, or what is wrong. Nothing is released: the game is about to use the same DLL and driver, and some
// drivers crash when they are unloaded.
static LPCWSTR FindProblem(LPCWSTR pPath) {
	// Fails when vulkan-1.dll is missing
	HMODULE hD3D9 = LoadLibrary(pPath);
	if(!hD3D9) {
		return L"d3d9.dll could not be loaded";
	}

	PDIRECT3D_CREATE_9 pDirect3DCreate9 = (PDIRECT3D_CREATE_9)GetProcAddress(hD3D9, "Direct3DCreate9");
	if(!pDirect3DCreate9) {
		return L"Direct3DCreate9 was not found in d3d9.dll";
	}

	// Fails when the driver has no Vulkan 1.3
	LPDIRECT3D9 pD3D9 = pDirect3DCreate9(D3D_SDK_VERSION);
	if(!pD3D9) {
		return L"Direct3DCreate9 failed";
	}

	return IDirect3D9_GetAdapterCount(pD3D9) > 0 ? NULL : L"No graphics adapters were found";
}

BOOL DxvkCheck(void) {
	WCHAR directory[MAX_PATH];
	WCHAR path[MAX_PATH];
	WCHAR disabledPath[MAX_PATH];
	GetModuleFileName(NULL, directory, MAX_PATH);
	PathRemoveFileSpec(directory);
	if(!PathCombine(path, directory, L"d3d9.dll") || !PathCombine(disabledPath, directory, L"d3d9.dll.disabled") ||
		!PathFileExists(path)) {
		return TRUE;
	}

	LPCWSTR pProblem = FindProblem(path);
	if(!pProblem) {
		return TRUE;
	}

	// This process has the DLL loaded, so only the next one can run without it
	int button = MessageBoxF(MB_YESNOCANCEL | MB_ICONERROR,
		L"DXVK does not work: %ls. The game will probably crash with DXVK.\r\n\r\n"
		L"This is usually caused by missing Vulkan 1.3 support. Updating your graphics drivers may help. The DXVK log, a file "
		L"ending in \"_d3d9.log\", may have more information.\r\n\r\n"
		L"Turn DXVK off? Yes renames d3d9.dll to d3d9.dll.disabled and closes the game. Start it again to play without DXVK. "
		L"No starts the game with DXVK anyway.", pProblem);
	if(button == IDYES && !MoveFileEx(path, disabledPath, MOVEFILE_REPLACE_EXISTING)) {
		LPWSTR pError = GetLastErrorMessage();
		MessageBoxF(MB_ICONERROR, L"d3d9.dll could not be renamed: %ls", pError);
		LocalFree(pError);
	}
	return button == IDNO;
}
