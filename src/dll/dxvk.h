#pragma once

#include <windows.h>

// If there is a d3d9.dll (DXVK) next to the game, load it and create a Direct3D9 object. If that fails, the user decides what to
// do. Returns FALSE if the game should not start.
BOOL DxvkCheck(void);
