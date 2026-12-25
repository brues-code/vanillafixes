#include <windows.h>
#include <intrin.h>

#include "tsc.h"

#define CALIBRATION_ATTEMPTS 3
#define CHECK_MS 5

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

static double ElapsedMs(const VF_TIME_SAMPLE* pStart, const VF_TIME_SAMPLE* pEnd) {
	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	return (double)(pEnd->qpc - pStart->qpc) * 1000.0 / (double)frequency.QuadPart;
}

static double TicksPerSecond(const VF_TIME_SAMPLE* pStart, const VF_TIME_SAMPLE* pEnd) {
	return (double)(pEnd->tsc - pStart->tsc) * 1000.0 / ElapsedMs(pStart, pEnd);
}

// Take a sample at least minMilliseconds after another one
static VF_TIME_SAMPLE SampleAfter(const VF_TIME_SAMPLE* pStart, DWORD minMilliseconds) {
	for(;;) {
		VF_TIME_SAMPLE now = TimeSample();
		double elapsed = ElapsedMs(pStart, &now);
		if(elapsed >= minMilliseconds) {
			return now;
		}
		Sleep((DWORD)(minMilliseconds - elapsed) + 1);
	}
}

LONGLONG TimeCalibrate(const VF_TIME_SAMPLE* pStart, DWORD minMilliseconds) {
	VF_TIME_SAMPLE start = *pStart;

	for(int attempt = 0; attempt < CALIBRATION_ATTEMPTS; attempt++) {
		VF_TIME_SAMPLE end = SampleAfter(&start, minMilliseconds);
		double rate = TicksPerSecond(&start, &end);

		// A second, short interval must show the same rate. It does not if the counter has jumped or changes speed.
		VF_TIME_SAMPLE check = SampleAfter(&end, CHECK_MS);
		double checkRate = TicksPerSecond(&end, &check);
		if(rate > 0 && checkRate > rate * 0.99 && checkRate < rate * 1.01) {
			return (LONGLONG)(rate + 0.5);
		}
		start = check;
	}

	return 0;
}
