#include <windows.h>

#include "game.h"

// Matches any byte in a signature
#define ANY 0x100

// TimeManager::TimeManager (0x42b7d3): creates the stop event and publishes the manager
static const WORD g_sigTimeManager[] = {
	0x6A, 0x00,                      // push 0                      (initial state)
	0x8D, 0x5E, ANY,                 // lea ebx, [esi+stopEvent]
	0x6A, 0x01,                      // push 1                      (manual reset)
	0x8B, 0xCB,                      // mov ecx, ebx
	0xE8, ANY, ANY, ANY, ANY,        // call SEvent::SEvent
	0x89, 0x35, ANY, ANY, ANY, ANY,  // mov [s_timeManager], esi
	0xC7, 0x46, ANY, 0xFA, 0, 0, 0,  // mov [esi+timeout], 250
};
#define TIME_MANAGER_STOP_EVENT 4
#define TIME_MANAGER_POINTER 16

// TimeManager::TimeManager (0x42b824): the defaults of the clock state
static const WORD g_sigClockState[] = {
	0xC7, 0x05, ANY, ANY, ANY, ANY, 0x00, 0xCA, 0x9A, 0x3B,  // mov [s_cpuTicksPerSecond], 1000000000
	0xA3, ANY, ANY, ANY, ANY,                                // mov [s_cpuTicksPerSecond+4], eax
	0xEB, 0x02,                                              // jmp +2
	0x33, 0xC0,                                              // xor eax, eax
	0xA3, ANY, ANY, ANY, ANY,                                // mov [s_clockMode], eax
	0xC7, 0x06, ANY, ANY, ANY, ANY,                          // mov [esi], 1e-9 (low)
	0xC7, 0x46, 0x04, ANY, ANY, ANY, ANY,                    // mov [esi+4], 1e-9 (high)
	0x89, 0x46, 0x08,                                        // mov [esi+8], eax
	0x89, 0x46, 0x0C,                                        // mov [esi+12], eax
	0x8B, 0x0D, ANY, ANY, ANY, ANY,                          // mov ecx, [s_clockMode]
	0x51,                                                    // push ecx
	0x8B, 0xCE,                                              // mov ecx, esi
	0xC7, 0x05, ANY, ANY, ANY, ANY, 0x00, 0x00, 0x00, 0x00,  // mov [s_clockScale], 0 (low)
	0xC7, 0x05, ANY, ANY, ANY, ANY, 0x00, 0x00, 0xF0, 0x3F,  // mov [s_clockScale+4], 1.0 (high)
	0xC7, 0x05, ANY, ANY, ANY, ANY, 0x00, 0x00, 0x00, 0x00,  // mov [s_clockOffset], 0 (low)
	0xC7, 0x05, ANY, ANY, ANY, ANY, 0x00, 0x00, 0x00, 0x00,  // mov [s_clockOffset+4], 0 (high)
};
#define CLOCK_STATE_TICKS_PER_SECOND 2
#define CLOCK_STATE_MODE 20
#define CLOCK_STATE_SCALE 54
#define CLOCK_STATE_OFFSET 74

// CalibrationThreadProc (0x42b9f8): saves the rate before the thread exits
static const WORD g_sigSavedTicksPerSecond[] = {
	0x6A, 0x08,                     // push 8                        (size)
	0x68, ANY, ANY, ANY, ANY,       // push s_lastCpuTicksPerSecond  (value)
	0x6A, 0x00,                     // push 0
	0x68, ANY, ANY, ANY, ANY,       // push "CpuTicksPerSecond"
	0x68, ANY, ANY, ANY, ANY,       // push "Internal"
	0xE8, ANY, ANY, ANY, ANY,       // call SRegSaveData
	0x33, 0xC0,                     // xor eax, eax
	0x5E,                           // pop esi
	0xC2, 0x04, 0x00,               // ret 4
};
#define SAVED_TICKS_PER_SECOND_POINTER 3

// OsGetCpuFrequency (0x42c060)
static const WORD g_sigGetCpuFrequency[] = {
	0xE8, ANY, ANY, ANY, ANY,       // call GetCachedPowerInfo
	0x85, 0xC0,                     // test eax, eax
	0x74, ANY,                      // jz fallback
	0xA1, ANY, ANY, ANY, ANY,       // mov eax, [s_cpuMaxHz]
	0x8B, 0x15, ANY, ANY, ANY, ANY, // mov edx, [s_cpuMaxHz+4]
	0xC3,                           // ret
};
#define GET_CPU_FREQUENCY_TAIL 9
#define GET_CPU_FREQUENCY_MAX_HZ 10

// The per-processor CPUID probe (0x429a02): two Sleep(10) per logical processor
static const WORD g_sigProbe[] = {
	0x6A, 0x0A,                           // push 10
	0xFF, 0xD3,                           // call ebx (Sleep)
	0x57,                                 // push edi
	0xFF, 0x15, ANY, ANY, ANY, ANY,       // call [ResumeThread]
	0x80, 0xBE, ANY, ANY, ANY, ANY, 0xFF, // cmp byte [esi+s_apicIds], 0xff
	0x75, ANY,                            // jnz done
	0x6A, 0x0A,                           // push 10
	0xFF, 0xD3,                           // call ebx (Sleep)
};
#define PROBE_SLEEP_BEFORE_RESUME 1
#define PROBE_SLEEP_WHILE_POLLING 21

static BOOL Matches(const BYTE* pCode, const WORD* pSignature, int length) {
	for(int i = 0; i < length; i++) {
		if(pSignature[i] != ANY && pSignature[i] != pCode[i]) {
			return FALSE;
		}
	}
	return TRUE;
}

static PIMAGE_NT_HEADERS Headers(PBYTE pBase) {
	return (PIMAGE_NT_HEADERS)(pBase + ((PIMAGE_DOS_HEADER)pBase)->e_lfanew);
}

// Search the executable sections of the game for a signature. Returns NULL unless it matches exactly once.
static PBYTE FindUnique(const WORD* pSignature, int length) {
	PBYTE pBase = (PBYTE)GetModuleHandle(NULL);
	PIMAGE_NT_HEADERS pHeaders = Headers(pBase);
	PIMAGE_SECTION_HEADER pSection = IMAGE_FIRST_SECTION(pHeaders);
	PBYTE pMatch = NULL;

	for(int i = 0; i < pHeaders->FileHeader.NumberOfSections; i++, pSection++) {
		if(!(pSection->Characteristics & IMAGE_SCN_MEM_EXECUTE)) {
			continue;
		}

		PBYTE pStart = pBase + pSection->VirtualAddress;
		PBYTE pEnd = pStart + pSection->Misc.VirtualSize - length;
		for(PBYTE pCode = pStart; pCode <= pEnd; pCode++) {
			if(Matches(pCode, pSignature, length)) {
				if(pMatch) {
					return NULL;
				}
				pMatch = pCode;
			}
		}
	}

	return pMatch;
}

#define FIND(signature) FindUnique(signature, ARRAYSIZE(signature))

// The 32-bit address embedded in an instruction
static PVOID Operand(PBYTE pCode, int offset) {
	return *(PVOID*)(pCode + offset);
}

BOOL GameResolve(VF_GAME* pGame) {
	PBYTE pTimeManager = FIND(g_sigTimeManager);
	PBYTE pClockState = FIND(g_sigClockState);
	PBYTE pSavedTicksPerSecond = FIND(g_sigSavedTicksPerSecond);
	PBYTE pGetCpuFrequency = FIND(g_sigGetCpuFrequency);
	PBYTE pProbe = FIND(g_sigProbe);

	if(!pTimeManager || !pClockState || !pSavedTicksPerSecond || !pGetCpuFrequency || !pProbe) {
		return FALSE;
	}

	PBYTE pBase = (PBYTE)GetModuleHandle(NULL);
	pGame->pEntryPoint = pBase + Headers(pBase)->OptionalHeader.AddressOfEntryPoint;

	pGame->pGetCpuFrequency = pGetCpuFrequency;
	pGame->pGetCpuFrequencyTail = pGetCpuFrequency + GET_CPU_FREQUENCY_TAIL;
	pGame->pCpuMaxHz = Operand(pGetCpuFrequency, GET_CPU_FREQUENCY_MAX_HZ);

	pGame->ppTimeManager = Operand(pTimeManager, TIME_MANAGER_POINTER);
	pGame->stopEventOffset = pTimeManager[TIME_MANAGER_STOP_EVENT];

	pGame->pClockMode = Operand(pClockState, CLOCK_STATE_MODE);
	pGame->pClockScale = Operand(pClockState, CLOCK_STATE_SCALE);
	pGame->pClockOffset = Operand(pClockState, CLOCK_STATE_OFFSET);
	pGame->pTicksPerSecond = Operand(pClockState, CLOCK_STATE_TICKS_PER_SECOND);
	pGame->pSavedTicksPerSecond = Operand(pSavedTicksPerSecond, SAVED_TICKS_PER_SECOND_POINTER);

	pGame->pProbeSleepBeforeResume = pProbe + PROBE_SLEEP_BEFORE_RESUME;
	pGame->pProbeSleepWhilePolling = pProbe + PROBE_SLEEP_WHILE_POLLING;
	return TRUE;
}
