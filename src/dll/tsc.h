#pragma once

#include <windows.h>

// The performance counter and the processor's timestamp counter, read at the same moment
typedef struct {
	LONGLONG qpc;
	LONGLONG tsc;
} VF_TIME_SAMPLE;

VF_TIME_SAMPLE TimeSample(void);

// The timestamp counter's ticks per second, measured from pStart until now.
// Waits first if fewer than minMilliseconds have passed, because the error shrinks with the interval.
// Returns 0 if the counter does not run at a constant rate.
LONGLONG TimeCalibrate(const VF_TIME_SAMPLE* pStart, DWORD minMilliseconds);
