#pragma once

#include <windows.h>

#define VF_SELFTEST_ARG L"-selftest"

typedef enum {
	VF_SELFTEST_SUCCESS = 0,
	VF_SELFTEST_D3D9_NOT_LOADED = 0x1001,
	VF_SELFTEST_D3DCREATE9_NOT_FOUND = 0x1002,
	VF_SELFTEST_D3DCREATE9_FAILED = 0x1003,
	VF_SELFTEST_NO_ADAPTERS = 0x1004,
} VF_SELFTEST_RESULT;

// If there is a d3d9.dll (DXVK) in pGameDirectory, run the launcher again with -selftest to load it and create a Direct3D9 object.
// A crash in a driver takes the test process down, not the game. NULL if there is nothing to test.
HANDLE SelfTestStart(LPCWSTR pLauncherPath, LPCWSTR pGameDirectory);

// Wait for the test. Returns a VF_SELFTEST_RESULT, or the exception code if it crashed. NULL and a timeout count as success.
DWORD SelfTestFinish(HANDLE hSelfTest);

// What a failed test means, for the user
LPCWSTR SelfTestResultText(DWORD result);

// The test itself, on d3d9.dll in the current directory. Ends the process with the result as its exit code.
void SelfTestMain(void);
