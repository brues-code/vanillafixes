#include "tsc.h"

VF_TIME_SAMPLE TimeSample(void) {
	VF_TIME_SAMPLE sample = {0};
	return sample;
}

LONGLONG TimeCalibrate(const VF_TIME_SAMPLE* pStart, DWORD minMilliseconds) {
	return 0;
}
