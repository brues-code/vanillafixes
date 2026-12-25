#include <windows.h>
#include <shlwapi.h>

#include "loader.h"

#define CACHE_FILE L"dlls.txt.cache"

// Read a UTF-8 file as a UTF-16 string. NULL if it cannot be read. Free with LocalFree.
static LPWSTR ReadTextFile(LPCWSTR pPath) {
	HANDLE hFile = CreateFile(pPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if(hFile == INVALID_HANDLE_VALUE) {
		return NULL;
	}

	LPWSTR pText = NULL;
	DWORD size = GetFileSize(hFile, NULL);
	LPSTR pBytes = size != INVALID_FILE_SIZE ? LocalAlloc(LMEM_FIXED, size + 1) : NULL;
	DWORD read = 0;
	if(pBytes && ReadFile(hFile, pBytes, size, &read, NULL)) {
		int chars = MultiByteToWideChar(CP_UTF8, 0, pBytes, read, NULL, 0);
		pText = LocalAlloc(LPTR, (chars + 1) * sizeof(WCHAR));
		if(pText) {
			MultiByteToWideChar(CP_UTF8, 0, pBytes, read, pText, chars);
		}
	}

	LocalFree(pBytes);
	CloseHandle(hFile);
	return pText;
}

static BOOL WriteTextFile(LPCWSTR pPath, LPCWSTR pText) {
	HANDLE hFile = CreateFile(pPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	if(hFile == INVALID_HANDLE_VALUE) {
		return FALSE;
	}

	// Room for the terminating null that -1 asks for, which is not written to the file
	int size = WideCharToMultiByte(CP_UTF8, 0, pText, -1, NULL, 0, NULL, NULL);
	LPSTR pBytes = size > 0 ? LocalAlloc(LMEM_FIXED, size) : NULL;
	DWORD written = 0;
	BOOL success = pBytes && WideCharToMultiByte(CP_UTF8, 0, pText, -1, pBytes, size, NULL, NULL) &&
		WriteFile(hFile, pBytes, size - 1, &written, NULL);

	LocalFree(pBytes);
	CloseHandle(hFile);
	return success;
}

// Add a line of dlls.txt to the list if it names a file that exists and is not already listed
static void AddLine(VF_DLL_LIST* pList, LPWSTR pLine) {
	// Explorer puts quotes around copied paths, and some editors start the file with a byte order mark
	StrTrim(pLine, L" \t\r\"\xFEFF");
	if(!*pLine || *pLine == L'#') {
		return;
	}
	for(LPWSTR p = pLine; *p; p++) {
		if(*p == L'/') {
			*p = L'\\';
		}
	}

	LPWSTR pPath = pList->paths[pList->count];
	DWORD attributes;
	if(!PathCombine(pPath, pList->directory, pLine) ||
		(attributes = GetFileAttributes(pPath)) == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
		return;
	}
	for(int i = 0; i < pList->count; i++) {
		if(CompareStringOrdinal(pList->paths[i], -1, pPath, -1, TRUE) == CSTR_EQUAL) {
			return;
		}
	}

	pList->count++;
}

VF_DLL_LIST* LoaderReadList(LPCWSTR pDirectory) {
	WCHAR path[MAX_PATH];
	LPWSTR pText = PathCombine(path, pDirectory, L"dlls.txt") ? ReadTextFile(path) : NULL;
	if(!pText) {
		return NULL;
	}

	// At most one path per line
	int lines = 1;
	for(LPWSTR p = pText; *p; p++) {
		lines += *p == L'\n';
	}

	VF_DLL_LIST* pList = LocalAlloc(LPTR, sizeof(VF_DLL_LIST) + lines * sizeof(pList->paths[0]));
	if(pList) {
		lstrcpyn(pList->directory, pDirectory, MAX_PATH);
		PathAddBackslash(pList->directory);

		LPWSTR pLine = pText;
		while(pLine) {
			LPWSTR pNext = StrChr(pLine, L'\n');
			if(pNext) {
				*pNext++ = L'\0';
			}
			AddLine(pList, pLine);
			pLine = pNext;
		}
	}

	LocalFree(pText);
	return pList;
}

LPWSTR LoaderListText(const VF_DLL_LIST* pList, BOOL absolute) {
	LPWSTR pText = LocalAlloc(LPTR, (pList->count * (MAX_PATH + 2) + 1) * sizeof(WCHAR));
	if(!pText) {
		return NULL;
	}

	int directoryLength = lstrlen(pList->directory);
	for(int i = 0; i < pList->count; i++) {
		LPCWSTR pPath = pList->paths[i];
		if(!absolute && StrCmpNI(pPath, pList->directory, directoryLength) == 0) {
			pPath += directoryLength;
		}
		if(i > 0) {
			lstrcat(pText, L"\r\n");
		}
		lstrcat(pText, pPath);
	}

	return pText;
}

BOOL LoaderIsListAccepted(const VF_DLL_LIST* pList) {
	WCHAR path[MAX_PATH];
	LPWSTR pAccepted = PathCombine(path, pList->directory, CACHE_FILE) ? ReadTextFile(path) : NULL;
	LPWSTR pText = LoaderListText(pList, TRUE);

	BOOL accepted = pAccepted && pText && CompareStringOrdinal(pAccepted, -1, pText, -1, TRUE) == CSTR_EQUAL;

	LocalFree(pAccepted);
	LocalFree(pText);
	return accepted;
}

void LoaderAcceptList(const VF_DLL_LIST* pList) {
	WCHAR path[MAX_PATH];
	if(!PathCombine(path, pList->directory, CACHE_FILE)) {
		return;
	}
	if(pList->count == 0) {
		DeleteFile(path);
		return;
	}

	LPWSTR pText = LoaderListText(pList, TRUE);
	if(pText) {
		WriteTextFile(path, pText);
		LocalFree(pText);
	}
}
