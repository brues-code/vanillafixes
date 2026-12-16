#pragma once

#include <windows.h>

#define VF_SELFTEST_ARG L"-selftest"

typedef enum {
	VF_SELFTEST_SUCCESS = 0,
	VF_SELFTEST_D3D9_NOT_LOADED = 0x1001,
	VF_SELFTEST_D3DCREATE9_NOT_FOUND = 0x1002,
	VF_SELFTEST_D3DCREATE9_FAILED = 0x1003,
	VF_SELFTEST_NO_ADAPTERS = 0x1004,
	// The test process did not finish in time or crashed inside the driver
	VF_SELFTEST_CRASHED = 0x1005,
} VF_SELFTEST_RESULT;

// Run the launcher again with -selftest, which loads d3d9.dll in pDirectory (DXVK) and creates a Direct3D9 object.
// A crash in a driver takes the test process down, not the game.
VF_SELFTEST_RESULT RunSelfTest(LPCWSTR pLauncherPath, LPCWSTR pDirectory);

// What a failed test means, for the user
LPCWSTR SelfTestResultText(VF_SELFTEST_RESULT result);

// The test itself. The exit code of the launcher when run with -selftest.
int SelfTestMain(LPCWSTR pDirectory);
