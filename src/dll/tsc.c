#include <windows.h>
#include <intrin.h>

#include "tsc.h"

static LONGLONG ReadTSC(void) {
	// Keep the processor from moving RDTSC past the instructions around it
	_mm_lfence();
	LONGLONG tsc = (LONGLONG)__rdtsc();
	_mm_lfence();
	return tsc;
}

VF_TIME_SAMPLE TimeSample(void) {
	VF_TIME_SAMPLE best = {0};
	LONGLONG bestLatency = MAXLONGLONG;

	// The thread can be interrupted between the two reads. The attempt with the shortest gap is the one where it was not.
	for(int i = 0; i < 16; i++) {
		LARGE_INTEGER qpc;
		LONGLONG before = ReadTSC();
		QueryPerformanceCounter(&qpc);
		LONGLONG latency = ReadTSC() - before;

		if(latency < bestLatency) {
			bestLatency = latency;
			best.qpc = qpc.QuadPart;
			best.tsc = before + latency / 2;
		}
	}

	return best;
}

LONGLONG TimeCalibrate(const VF_TIME_SAMPLE* pStart, DWORD minMilliseconds) {
	LARGE_INTEGER qpcFrequency;
	QueryPerformanceFrequency(&qpcFrequency);

	for(;;) {
		VF_TIME_SAMPLE now = TimeSample();
		double elapsedMs = (double)(now.qpc - pStart->qpc) * 1000.0 / (double)qpcFrequency.QuadPart;

		if(elapsedMs >= minMilliseconds) {
			return (LONGLONG)((double)(now.tsc - pStart->tsc) * 1000.0 / elapsedMs + 0.5);
		}

		Sleep((DWORD)(minMilliseconds - elapsedMs) + 1);
	}
}
