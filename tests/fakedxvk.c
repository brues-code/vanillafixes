// A d3d9.dll that fails if the environment variable VF_TEST_DXVK is set

#include <windows.h>
#include <d3d9.h>

#pragma comment(linker, "/EXPORT:Direct3DCreate9=_Direct3DCreate9@4")

static UINT WINAPI GetAdapterCount(IDirect3D9* pThis) {
	return 1;
}

IDirect3D9* WINAPI Direct3DCreate9(UINT version) {
	static IDirect3D9Vtbl vtbl;
	static IDirect3D9 d3d9 = { &vtbl };
	vtbl.GetAdapterCount = GetAdapterCount;
	return GetEnvironmentVariable(L"VF_TEST_DXVK", NULL, 0) ? NULL : &d3d9;
}
