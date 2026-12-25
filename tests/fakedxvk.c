// A d3d9.dll that works or fails as the environment variable VF_TEST_DXVK says

#include <windows.h>
#include <d3d9.h>

#pragma comment(linker, "/EXPORT:Direct3DCreate9=_Direct3DCreate9@4")

static BOOL Is(LPCWSTR pBehavior) {
	WCHAR value[16] = L"";
	GetEnvironmentVariable(L"VF_TEST_DXVK", value, ARRAYSIZE(value));
	return lstrcmp(value, pBehavior) == 0;
}

static UINT WINAPI GetAdapterCount(IDirect3D9* pThis) {
	return 1;
}

IDirect3D9* WINAPI Direct3DCreate9(UINT version) {
	static IDirect3D9Vtbl vtbl;
	static IDirect3D9 d3d9 = { &vtbl };
	vtbl.GetAdapterCount = GetAdapterCount;

	if(Is(L"crash")) {
		*(volatile int*)NULL = 0;
	}
	return Is(L"null") ? NULL : &d3d9;
}

BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD reason, LPVOID pReserved) {
	// Some drivers and overlays crash when they are unloaded
	if(reason == DLL_PROCESS_DETACH && Is(L"badexit")) {
		*(volatile int*)NULL = 0;
	}
	return TRUE;
}
