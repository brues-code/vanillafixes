#pragma once

#include <windows.h>

// Show a message box with a formatted text. Returns the button that was pressed.
int MessageBoxF(UINT type, LPCWSTR pFormat, ...);

// Write a formatted line to the debugger output (visible in DebugView)
void DebugOutputF(LPCWSTR pFormat, ...);

// The text of GetLastError, for messages. Free with LocalFree.
LPWSTR GetLastErrorMessage(void);

// Prevent Windows from scaling the window of this process. Only the first call in a process has an effect.
void EnableDPIAwareness(void);

// Raise the timer resolution of this process to 0.5 ms (or the best the system allows) for the life of the process
void IncreaseTimerResolution(void);

// Keep Windows from slowing this process down or lowering its timer resolution while it is in the background
void DisablePowerThrottling(void);

// Let the taskbar see which program and shortcut the windows of this process belong to. Without this right, which the game
// does not know about, it gives every client a button of its own.
void AllowTaskbarGrouping(void);
