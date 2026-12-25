// A mod with a Load function, like nampower

#include <windows.h>

__declspec(dllexport) DWORD g_loadCalls;
__declspec(dllexport) DWORD g_loadThread;

__declspec(dllexport) DWORD Load(void) {
	g_loadCalls++;
	g_loadThread = GetCurrentThreadId();
	return 0;
}
