// A mod with a Load function, like nampower

#include <windows.h>

__declspec(dllexport) DWORD g_loadCalls;
__declspec(dllexport) DWORD g_loadThread;

__declspec(dllexport) DWORD g_attachThread;
__declspec(dllexport) BYTE g_entryPointCode;

BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD reason, LPVOID pReserved) {
	if(reason == DLL_PROCESS_ATTACH) {
		g_attachThread = GetCurrentThreadId();
		PBYTE pGame = (PBYTE)GetModuleHandle(NULL);
		PIMAGE_NT_HEADERS pHeaders = (PIMAGE_NT_HEADERS)(pGame + ((PIMAGE_DOS_HEADER)pGame)->e_lfanew);
		g_entryPointCode = pGame[pHeaders->OptionalHeader.AddressOfEntryPoint];
	}
	return TRUE;
}

__declspec(dllexport) DWORD Load(void) {
	g_loadCalls++;
	g_loadThread = GetCurrentThreadId();
	return 0;
}
