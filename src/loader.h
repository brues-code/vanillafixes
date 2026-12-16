#pragma once

#include <windows.h>

// The DLLs listed in dlls.txt that exist, as absolute paths, in file order, without duplicates
typedef struct {
	// Where dlls.txt is, with a trailing backslash. Relative paths in the file start here.
	WCHAR directory[MAX_PATH];
	int count;
	WCHAR paths[1][MAX_PATH];
} VF_DLL_LIST;

// Read <pDirectory>\dlls.txt. NULL if there is no such file. Free with LocalFree.
VF_DLL_LIST* LoaderReadList(LPCWSTR pDirectory);

// The list as text, one path per line. Paths inside the list's directory are shortened unless absolute is set. Free with LocalFree.
LPWSTR LoaderListText(const VF_DLL_LIST* pList, BOOL absolute);

// Whether the user has accepted exactly this list before
BOOL LoaderIsListAccepted(const VF_DLL_LIST* pList);

// Remember that the user accepted this list
void LoaderAcceptList(const VF_DLL_LIST* pList);
