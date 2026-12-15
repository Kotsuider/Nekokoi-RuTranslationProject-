#include <windows.h>
#include <stdio.h>

static void DbgLog(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    OutputDebugStringA(buf);
}

// ---------------------------------------------------------------------------
// Embedded Starter (AlphaROMdiE) payload.
//
// Starter.exe normally creates nekokoi.exe in a suspended state, injects a
// copy of its own image into that process and redirects the entry point to the
// small stub at RVA 0x6144.  The stub rebuilds the game's IAT, installs the
// locale / anti-debug hooks and returns to the original entry point.  We now
// carry the same image as an RCDATA resource and run that stub inside the game
// process from DllMain, so no wrapper process is needed.
// ---------------------------------------------------------------------------
static HMODULE g_hHookDll = NULL;

static void ApplyStarterRelocations(BYTE* p) {
    DWORD peOff = *(DWORD*)(p + 0x3C);
    DWORD imageBase = *(DWORD*)(p + peOff + 24 + 0x28);
    BYTE* dir = p + peOff + 24 + 96;                 // PE32 data directories
    DWORD relRVA = *(DWORD*)(dir + 5 * 8);
    DWORD relSize = *(DWORD*)(dir + 5 * 8 + 4);
    if (!relRVA || !relSize) return;

    INT_PTR delta = (INT_PTR)p - (INT_PTR)imageBase;
    BYTE* block = p + relRVA;
    BYTE* end = block + relSize;
    while (block + 8 <= end) {
        DWORD pageRVA = *(DWORD*)block;
        DWORD blockSize = *(DWORD*)(block + 4);
        if (blockSize < 8 || block + blockSize > end) break;
        WORD* entries = (WORD*)(block + 8);
        DWORD count = (blockSize - 8) / 2;
        for (DWORD i = 0; i < count; i++) {
            WORD t = entries[i];
            if ((t >> 12) == 3) {                    // IMAGE_REL_BASED_HIGHLOW
                DWORD* slot = (DWORD*)(p + pageRVA + (t & 0x0FFF));
                *slot = (DWORD)((INT_PTR)*slot + delta);
            }
        }
        block += blockSize;
    }
}

static void ResolveStarterIAT(BYTE* p) {
    DWORD peOff = *(DWORD*)(p + 0x3C);
    BYTE* dir = p + peOff + 24 + 96;
    DWORD impRVA = *(DWORD*)(dir + 8);
    if (!impRVA) return;

    IMAGE_IMPORT_DESCRIPTOR* desc = (IMAGE_IMPORT_DESCRIPTOR*)(p + impRVA);
    for (; desc->Name; desc++) {
        char* dllName = (char*)(p + desc->Name);
        HMODULE h = GetModuleHandleA(dllName);
        if (!h) h = LoadLibraryA(dllName);
        if (!h) continue;

        DWORD* first = (DWORD*)(p + desc->FirstThunk);
        DWORD* orig = desc->OriginalFirstThunk
                    ? (DWORD*)(p + desc->OriginalFirstThunk) : first;
        for (; *orig; orig++, first++) {
            if (*orig & 0x80000000) continue;        // ordinal import
            IMAGE_IMPORT_BY_NAME* ib = (IMAGE_IMPORT_BY_NAME*)(p + *orig);
            FARPROC fn = GetProcAddress(h, (LPCSTR)ib->Name);
            if (fn) *first = (DWORD)fn;
        }
    }
}

static void ApplyStarterPayload(void) {
    // Already patched (e.g. launched through the old Starter wrapper)?
    MEMORY_BASIC_INFORMATION mbi;
    ZeroMemory(&mbi, sizeof(mbi));
    if (VirtualQuery((LPCVOID)0x30000000, &mbi, sizeof(mbi)) == sizeof(mbi) &&
        mbi.State == MEM_COMMIT && *(WORD*)0x30000000 == 0x5A4D) {
        DbgLog("[NekokoiHook] Starter payload already present, skipping\n");
        return;
    }

    HRSRC res = FindResourceA(g_hHookDll, MAKEINTRESOURCEA(1), RT_RCDATA);
    if (!res) {
        DbgLog("[NekokoiHook] Starter payload resource not found\n");
        return;
    }
    DWORD srcSize = SizeofResource(g_hHookDll, res);
    HGLOBAL hg = LoadResource(g_hHookDll, res);
    BYTE* src = hg ? (BYTE*)LockResource(hg) : NULL;
    if (!src || srcSize < 0x1000) return;

    DWORD peOff = *(DWORD*)(src + 0x3C);
    DWORD imageSize = *(DWORD*)(src + peOff + 24 + 0x38);
    BYTE* p = (BYTE*)VirtualAlloc((LPVOID)0x30000000, imageSize,
                                  MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!p) {
        p = (BYTE*)VirtualAlloc(NULL, imageSize,
                                MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    }
    if (!p) {
        DbgLog("[NekokoiHook] Cannot allocate memory for Starter payload\n");
        return;
    }

    DWORD copySize = srcSize < imageSize ? srcSize : imageSize;
    memcpy(p, src, copySize);
    if ((DWORD)p != 0x30000000) {
        ApplyStarterRelocations(p);                  // stub would skip its own pass
    }
    ResolveStarterIAT(p);

    typedef void (WINAPI *PFN_STARTER_STUB)(void);
    ((PFN_STARTER_STUB)(p + 0x6144))();
    DbgLog("[NekokoiHook] Starter payload applied at %p (no wrapper process)\n", p);
}

// Real version.dll handle & functions
static HMODULE hRealVersion = NULL;
typedef BOOL (WINAPI *PFN_GetFileVersionInfoA)(LPCSTR, DWORD, DWORD, LPVOID);
typedef BOOL (WINAPI *PFN_GetFileVersionInfoW)(LPCWSTR, DWORD, DWORD, LPVOID);
typedef DWORD (WINAPI *PFN_GetFileVersionInfoSizeA)(LPCSTR, LPDWORD);
typedef DWORD (WINAPI *PFN_GetFileVersionInfoSizeW)(LPCWSTR, LPDWORD);
typedef BOOL (WINAPI *PFN_VerQueryValueA)(LPCVOID, LPCSTR, LPVOID*, PUINT);
typedef BOOL (WINAPI *PFN_VerQueryValueW)(LPCVOID, LPCWSTR, LPVOID*, PUINT);

static PFN_GetFileVersionInfoA pfnGetFileVersionInfoA = NULL;
static PFN_GetFileVersionInfoW pfnGetFileVersionInfoW = NULL;
static PFN_GetFileVersionInfoSizeA pfnGetFileVersionInfoSizeA = NULL;
static PFN_GetFileVersionInfoSizeW pfnGetFileVersionInfoSizeW = NULL;
static PFN_VerQueryValueA pfnVerQueryValueA = NULL;
static PFN_VerQueryValueW pfnVerQueryValueW = NULL;

BOOL WINAPI RealGetFileVersionInfoA(LPCSTR lptstrFilename, DWORD dwHandle, DWORD dwLen, LPVOID lpData) {
    if (pfnGetFileVersionInfoA) return pfnGetFileVersionInfoA(lptstrFilename, dwHandle, dwLen, lpData);
    return FALSE;
}

BOOL WINAPI RealGetFileVersionInfoW(LPCWSTR lptstrFilename, DWORD dwHandle, DWORD dwLen, LPVOID lpData) {
    if (pfnGetFileVersionInfoW) return pfnGetFileVersionInfoW(lptstrFilename, dwHandle, dwLen, lpData);
    return FALSE;
}

DWORD WINAPI RealGetFileVersionInfoSizeA(LPCSTR lptstrFilename, LPDWORD lpdwHandle) {
    if (pfnGetFileVersionInfoSizeA) return pfnGetFileVersionInfoSizeA(lptstrFilename, lpdwHandle);
    return 0;
}

DWORD WINAPI RealGetFileVersionInfoSizeW(LPCWSTR lptstrFilename, LPDWORD lpdwHandle) {
    if (pfnGetFileVersionInfoSizeW) return pfnGetFileVersionInfoSizeW(lptstrFilename, lpdwHandle);
    return 0;
}

BOOL WINAPI RealVerQueryValueA(LPCVOID pBlock, LPCSTR lpSubBlock, LPVOID *lplpBuffer, PUINT puLen) {
    if (pfnVerQueryValueA) return pfnVerQueryValueA(pBlock, lpSubBlock, lplpBuffer, puLen);
    return FALSE;
}

BOOL WINAPI RealVerQueryValueW(LPCVOID pBlock, LPCWSTR lpSubBlock, LPVOID *lplpBuffer, PUINT puLen) {
    if (pfnVerQueryValueW) return pfnVerQueryValueW(pBlock, lpSubBlock, lplpBuffer, puLen);
    return FALSE;
}

// Configurable font name and window title
static char g_FontNameA[LF_FACESIZE] = "YasuSakuutaModern";
static WCHAR g_FontNameW[LF_FACESIZE] = L"YasuSakuutaModern";
static char g_WindowTitleA[256] = "";
static WCHAR g_WindowTitleW[256] = L"";
static int g_ForceRussianCharset = 0; // 0 = keep engine charset (SHIFTJIS 128 / DEFAULT), 1 = override to RUSSIAN_CHARSET (204)

static void LoadConfig() {
    WCHAR exePath[MAX_PATH];
    WCHAR iniPath[MAX_PATH];
    if (GetModuleFileNameW(NULL, exePath, MAX_PATH)) {
        WCHAR* lastSlash = wcsrchr(exePath, L'\\');
        if (lastSlash) {
            *lastSlash = L'\0';
            _snwprintf(iniPath, MAX_PATH, L"%s\\fontfix.ini", exePath);
        } else {
            _snwprintf(iniPath, MAX_PATH, L".\\fontfix.ini");
        }
    } else {
        _snwprintf(iniPath, MAX_PATH, L".\\fontfix.ini");
    }

    FILE* fp = _wfopen(iniPath, L"rb");
    if (!fp) fp = fopen("fontfix.ini", "rb");
    if (fp) {
        fseek(fp, 0, SEEK_END);
        long sz = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        if (sz > 0 && sz < 65536) {
            char* buf = (char*)malloc(sz + 1);
            if (buf) {
                fread(buf, 1, sz, fp);
                buf[sz] = '\0';
                char* p = buf;
                if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
                    p += 3;
                }
                char* line = strtok(p, "\r\n");
                while (line) {
                    while (*line == ' ' || *line == '\t') line++;
                    if (strncmp(line, "FontName", 8) == 0) {
                        char* eq = strchr(line, '=');
                        if (eq) {
                            eq++;
                            while (*eq == ' ' || *eq == '\t') eq++;
                            char* end = eq + strlen(eq) - 1;
                            while (end > eq && (*end == ' ' || *end == '\t')) *end-- = '\0';
                            lstrcpynA(g_FontNameA, eq, LF_FACESIZE);
                            MultiByteToWideChar(CP_UTF8, 0, g_FontNameA, -1, g_FontNameW, LF_FACESIZE);
                            DbgLog("[NekokoiHook] Custom parser FontName='%s'\n", g_FontNameA);
                        }
                    } else if (strncmp(line, "WindowTitle", 11) == 0) {
                        char* eq = strchr(line, '=');
                        if (eq) {
                            eq++;
                            while (*eq == ' ' || *eq == '\t') eq++;
                            char* end = eq + strlen(eq) - 1;
                            while (end > eq && (*end == ' ' || *end == '\t')) *end-- = '\0';
                            MultiByteToWideChar(CP_UTF8, 0, eq, -1, g_WindowTitleW, 256);
                            WideCharToMultiByte(CP_ACP, 0, g_WindowTitleW, -1, g_WindowTitleA, 256, NULL, NULL);
                            DbgLog("[NekokoiHook] Custom parser WindowTitle loaded\n");
                        }
                    } else if (strncmp(line, "ForceRussianCharset", 19) == 0) {
                        char* eq = strchr(line, '=');
                        if (eq) {
                            eq++;
                            while (*eq == ' ' || *eq == '\t') eq++;
                            g_ForceRussianCharset = atoi(eq);
                            DbgLog("[NekokoiHook] Custom parser ForceRussianCharset=%d\n", g_ForceRussianCharset);
                        }
                    }
                    line = strtok(NULL, "\r\n");
                }
                free(buf);
            }
        }
        fclose(fp);
    }
}


// Hooking CreateFontA, CreateFontW, CreateFontIndirectA, CreateFontIndirectW
typedef HFONT (WINAPI *PFN_CreateFontA)(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, LPCSTR);
typedef HFONT (WINAPI *PFN_CreateFontW)(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, LPCWSTR);
typedef HFONT (WINAPI *PFN_CreateFontIndirectA)(const LOGFONTA*);
typedef HFONT (WINAPI *PFN_CreateFontIndirectW)(const LOGFONTW*);

static PFN_CreateFontA Real_CreateFontA = NULL;
static PFN_CreateFontW Real_CreateFontW = NULL;
static PFN_CreateFontIndirectA Real_CreateFontIndirectA = NULL;
static PFN_CreateFontIndirectW Real_CreateFontIndirectW = NULL;

static HFONT WINAPI Hook_CreateFontA(
    int cHeight, int cWidth, int cEscapement, int cOrientation, int cWeight,
    DWORD bItalic, DWORD bUnderline, DWORD bStrikeOut,
    DWORD iCharSet, DWORD iOutPrecision, DWORD iClipPrecision,
    DWORD iQuality, DWORD iPitchAndFamily, LPCSTR pszFaceName)
{
    DWORD targetCharset = g_ForceRussianCharset ? RUSSIAN_CHARSET : iCharSet;
    DbgLog("[NekokoiHook] CreateFontA: Face='%s', OrigCharset=%u, Height=%d -> %s (Charset=%u)\n",
           pszFaceName ? pszFaceName : "<null>", iCharSet, cHeight, g_FontNameA, targetCharset);

    return Real_CreateFontA(
        cHeight, cWidth, cEscapement, cOrientation, cWeight,
        bItalic, bUnderline, bStrikeOut,
        targetCharset, iOutPrecision, iClipPrecision,
        iQuality, iPitchAndFamily, g_FontNameA
    );
}

static HFONT WINAPI Hook_CreateFontW(
    int cHeight, int cWidth, int cEscapement, int cOrientation, int cWeight,
    DWORD bItalic, DWORD bUnderline, DWORD bStrikeOut,
    DWORD iCharSet, DWORD iOutPrecision, DWORD iClipPrecision,
    DWORD iQuality, DWORD iPitchAndFamily, LPCWSTR pszFaceName)
{
    DWORD targetCharset = g_ForceRussianCharset ? RUSSIAN_CHARSET : iCharSet;
    return Real_CreateFontW(
        cHeight, cWidth, cEscapement, cOrientation, cWeight,
        bItalic, bUnderline, bStrikeOut,
        targetCharset, iOutPrecision, iClipPrecision,
        iQuality, iPitchAndFamily, g_FontNameW
    );
}

static HFONT WINAPI Hook_CreateFontIndirectA(const LOGFONTA* lplf) {
    if (!lplf) return Real_CreateFontIndirectA(lplf);

    LOGFONTA lf = *lplf;
    if (g_ForceRussianCharset) {
        lf.lfCharSet = RUSSIAN_CHARSET;
    }
    DbgLog("[NekokoiHook] CreateFontIndirectA: OrigFace='%s', OrigCharset=%u, Height=%d -> Overriding to %s (Charset=%u)\n",
           lplf->lfFaceName, (unsigned char)lplf->lfCharSet, lplf->lfHeight, g_FontNameA, (unsigned char)lf.lfCharSet);

    lstrcpynA(lf.lfFaceName, g_FontNameA, LF_FACESIZE);
    return Real_CreateFontIndirectA(&lf);
}

static HFONT WINAPI Hook_CreateFontIndirectW(const LOGFONTW* lplf) {
    if (!lplf) return Real_CreateFontIndirectW(lplf);

    LOGFONTW lf = *lplf;
    if (g_ForceRussianCharset) {
        lf.lfCharSet = RUSSIAN_CHARSET;
    }
    lstrcpynW(lf.lfFaceName, g_FontNameW, LF_FACESIZE);
    return Real_CreateFontIndirectW(&lf);
}

// Window title hooks
typedef BOOL (WINAPI *PFN_SetWindowTextA)(HWND, LPCSTR);
typedef BOOL (WINAPI *PFN_SetWindowTextW)(HWND, LPCWSTR);
typedef HWND (WINAPI *PFN_CreateWindowExA)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef HWND (WINAPI *PFN_CreateWindowExW)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);

static PFN_SetWindowTextA Real_SetWindowTextA = NULL;
static PFN_SetWindowTextW Real_SetWindowTextW = NULL;
static PFN_CreateWindowExA Real_CreateWindowExA = NULL;
static PFN_CreateWindowExW Real_CreateWindowExW = NULL;

static BOOL WINAPI Hook_SetWindowTextA(HWND hWnd, LPCSTR lpString) {
    if (g_WindowTitleW[0] != L'\0') {
        DbgLog("[NekokoiHook] SetWindowTextA: replacing '%s' with configured title\n", lpString ? lpString : "<null>");
        return SetWindowTextW(hWnd, g_WindowTitleW);
    }
    return Real_SetWindowTextA(hWnd, lpString);
}

static BOOL WINAPI Hook_SetWindowTextW(HWND hWnd, LPCWSTR lpString) {
    if (g_WindowTitleW[0] != L'\0') {
        return Real_SetWindowTextW(hWnd, g_WindowTitleW);
    }
    return Real_SetWindowTextW(hWnd, lpString);
}

static HWND WINAPI Hook_CreateWindowExA(
    DWORD dwExStyle, LPCSTR lpClassName, LPCSTR lpWindowName, DWORD dwStyle,
    int X, int Y, int nWidth, int nHeight,
    HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam)
{
    if (g_WindowTitleW[0] != L'\0' && lpWindowName != NULL && !IS_INTRESOURCE(lpWindowName)) {
        DbgLog("[NekokoiHook] CreateWindowExA: title replaced\n");
        HWND hWnd = Real_CreateWindowExA(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
        if (hWnd) {
            SetWindowTextW(hWnd, g_WindowTitleW);
        }
        return hWnd;
    }
    return Real_CreateWindowExA(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
}

static HWND WINAPI Hook_CreateWindowExW(
    DWORD dwExStyle, LPCWSTR lpClassName, LPCWSTR lpWindowName, DWORD dwStyle,
    int X, int Y, int nWidth, int nHeight,
    HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, LPVOID lpParam)
{
    if (g_WindowTitleW[0] != L'\0' && lpWindowName != NULL && !IS_INTRESOURCE(lpWindowName)) {
        HWND hWnd = Real_CreateWindowExW(dwExStyle, lpClassName, g_WindowTitleW, dwStyle, X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
        return hWnd;
    }
    return Real_CreateWindowExW(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
}

static void InstallHook(void* target, void* hook, void** original, const char* name) {
    if (!target || !hook) {
        DbgLog("[NekokoiHook] Failed to install hook for %s\n", name);
        return;
    }
    DWORD oldProtect;
    BYTE* p = (BYTE*)target;
    BYTE* tramp = (BYTE*)VirtualAlloc(NULL, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return;
    memcpy(tramp, p, 5);
    tramp[5] = 0xE9;
    *(DWORD*)(tramp + 6) = (DWORD)(p + 5) - (DWORD)(tramp + 10);
    *original = tramp;

    VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &oldProtect);
    p[0] = 0xE9;
    *(DWORD*)(p + 1) = (DWORD)hook - (DWORD)(p + 5);
    VirtualProtect(p, 5, oldProtect, &oldProtect);
    DbgLog("[NekokoiHook] Hook installed for %s\n", name);
}

static void HookIAT(HMODULE hMod, const char* targetDll, const char* funcName, void* newFunc) {
    if (!hMod) return;

    BYTE* pBase = (BYTE*)hMod;
    IMAGE_DOS_HEADER* pDos = (IMAGE_DOS_HEADER*)pBase;
    if (pDos->e_magic != IMAGE_DOS_SIGNATURE) return;

    IMAGE_NT_HEADERS* pNt = (IMAGE_NT_HEADERS*)(pBase + pDos->e_lfanew);
    if (pNt->Signature != IMAGE_NT_SIGNATURE) return;

    IMAGE_DATA_DIRECTORY* pDataDir = &pNt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!pDataDir->VirtualAddress || !pDataDir->Size) return;

    IMAGE_IMPORT_DESCRIPTOR* pImport = (IMAGE_IMPORT_DESCRIPTOR*)(pBase + pDataDir->VirtualAddress);

    for (; pImport->Name; pImport++) {
        char* modName = (char*)(pBase + pImport->Name);
        if (_stricmp(modName, targetDll) == 0) {
            IMAGE_THUNK_DATA* pThunk = (IMAGE_THUNK_DATA*)(pBase + pImport->FirstThunk);
            IMAGE_THUNK_DATA* pOrigThunk = pImport->OriginalFirstThunk ?
                (IMAGE_THUNK_DATA*)(pBase + pImport->OriginalFirstThunk) : pThunk;

            for (; pOrigThunk->u1.AddressOfData; pOrigThunk++, pThunk++) {
                if (!(pOrigThunk->u1.Ordinal & IMAGE_ORDINAL_FLAG)) {
                    IMAGE_IMPORT_BY_NAME* pName = (IMAGE_IMPORT_BY_NAME*)(pBase + pOrigThunk->u1.AddressOfData);
                    if (strcmp((char*)pName->Name, funcName) == 0) {
                        DWORD oldProtect;
                        VirtualProtect(&pThunk->u1.Function, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect);
                        pThunk->u1.Function = (DWORD)newFunc;
                        VirtualProtect(&pThunk->u1.Function, sizeof(void*), oldProtect, &oldProtect);
                        DbgLog("[NekokoiHook] HookIAT: Successfully patched %s in module %p\n", funcName, hMod);
                        return;
                    }
                }
            }
        }
    }
}

// Character substitution mapping:
// source_characters: "><+%#^@"
// target_characters: "ÓÕ¹²É«»"
// > -> Ó (U+00D3)
// < -> Õ (U+00D5)
// + -> ¹ (U+00B9)
// % -> ² (U+00B2)
// # -> É (U+00C9)
// ^ -> « (U+00AB)
// @ -> » (U+00BB)
static UINT RemapCharacterToUnicode(UINT ch) {
    switch (ch) {
        case '>': return 0x00D3; // Ó
        case '<': return 0x00D5; // Õ
        case '+': return 0x00B9; // ¹
        case '%': return 0x00B2; // ²
        case '#': return 0x00C9; // É
        case '^': return 0x00AB; // «
        case '@': return 0x00BB; // »
        default:  return ch;
    }
}

static WCHAR RemapCharW(char c) {
    switch (c) {
        case '>': return 0x00D3;
        case '<': return 0x00D5;
        case '+': return 0x00B9;
        case '%': return 0x00B2;
        case '#': return 0x00C9;
        case '^': return 0x00AB;
        case '@': return 0x00BB;
        default:  return 0;
    }
}

// Hook CharNextA to properly advance 2 bytes for Shift-JIS lead bytes on non-Japanese systems
typedef LPSTR (WINAPI *PFN_CharNextA)(LPCSTR);
static PFN_CharNextA Real_CharNextA = NULL;

static LPSTR WINAPI Hook_CharNextA(LPCSTR lpCurrentChar) {
    if (!lpCurrentChar || *lpCurrentChar == '\0') {
        return (LPSTR)lpCurrentChar;
    }
    unsigned char b = (unsigned char)*lpCurrentChar;
    if ((b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC)) {
        if (*(lpCurrentChar + 1) != '\0') {
            return (LPSTR)(lpCurrentChar + 2);
        }
    }
    return (LPSTR)(lpCurrentChar + 1);
}

// Hook GetGlyphOutlineA
typedef DWORD (WINAPI *PFN_GetGlyphOutlineA)(HDC, UINT, UINT, LPGLYPHMETRICS, DWORD, LPVOID, const MAT2*);
static PFN_GetGlyphOutlineA Real_GetGlyphOutlineA = NULL;

static DWORD WINAPI Hook_GetGlyphOutlineA(HDC hdc, UINT uChar, UINT fuFormat,
                                         LPGLYPHMETRICS lpgm, DWORD cjBuffer,
                                         LPVOID pvBuffer, const MAT2 *lpmat2) {
    UINT remapped = RemapCharacterToUnicode(uChar);
    if (remapped != uChar) {
        // Fetch outline using GetGlyphOutlineW for exact Unicode glyph metrics and bitmap
        return GetGlyphOutlineW(hdc, remapped, fuFormat, lpgm, cjBuffer, pvBuffer, lpmat2);
    }
    if (Real_GetGlyphOutlineA) {
        return Real_GetGlyphOutlineA(hdc, uChar, fuFormat, lpgm, cjBuffer, pvBuffer, lpmat2);
    }
    return GetGlyphOutlineA(hdc, uChar, fuFormat, lpgm, cjBuffer, pvBuffer, lpmat2);
}

// Hook GetTextExtentPoint32A
typedef BOOL (WINAPI *PFN_GetTextExtentPoint32A)(HDC, LPCSTR, int, LPSIZE);
static PFN_GetTextExtentPoint32A Real_GetTextExtentPoint32A = NULL;

static BOOL WINAPI Hook_GetTextExtentPoint32A(HDC hdc, LPCSTR lpString, int c, LPSIZE lpSize) {
    if (!lpString || c <= 0) {
        if (Real_GetTextExtentPoint32A) return Real_GetTextExtentPoint32A(hdc, lpString, c, lpSize);
        return GetTextExtentPoint32A(hdc, lpString, c, lpSize);
    }

    // Convert lpString to wide string, replacing source characters with target Unicode characters
    WCHAR wbuf[1024];
    int wlen = 0;
    for (int i = 0; i < c && wlen < 1023; ) {
        unsigned char b = (unsigned char)lpString[i];
        if ((b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC)) {
            // Shift-JIS lead byte
            if (i + 1 < c) {
                MultiByteToWideChar(932, 0, &lpString[i], 2, &wbuf[wlen++], 1);
                i += 2;
                continue;
            }
        }
        WCHAR repl = RemapCharW(lpString[i]);
        if (repl) {
            wbuf[wlen++] = repl;
        } else {
            // Russian CP1251 or ASCII
            MultiByteToWideChar(1251, 0, &lpString[i], 1, &wbuf[wlen++], 1);
        }
        i++;
    }
    wbuf[wlen] = L'\0';

    return GetTextExtentPoint32W(hdc, wbuf, wlen, lpSize);
}

// Hook GetTextExtentExPointA
typedef BOOL (WINAPI *PFN_GetTextExtentExPointA)(HDC, LPCSTR, int, int, LPINT, LPINT, LPSIZE);
static PFN_GetTextExtentExPointA Real_GetTextExtentExPointA = NULL;

static BOOL WINAPI Hook_GetTextExtentExPointA(HDC hdc, LPCSTR lpszStr, int cchString,
                                             int nMaxExtent, LPINT lpnFit, LPINT alpDx, LPSIZE lpSize) {
    if (!lpszStr || cchString <= 0) {
        if (Real_GetTextExtentExPointA) return Real_GetTextExtentExPointA(hdc, lpszStr, cchString, nMaxExtent, lpnFit, alpDx, lpSize);
        return GetTextExtentExPointA(hdc, lpszStr, cchString, nMaxExtent, lpnFit, alpDx, lpSize);
    }

    WCHAR wbuf[1024];
    int wlen = 0;
    for (int i = 0; i < cchString && wlen < 1023; ) {
        unsigned char b = (unsigned char)lpszStr[i];
        if ((b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC)) {
            if (i + 1 < cchString) {
                MultiByteToWideChar(932, 0, &lpszStr[i], 2, &wbuf[wlen++], 1);
                i += 2;
                continue;
            }
        }
        WCHAR repl = RemapCharW(lpszStr[i]);
        if (repl) {
            wbuf[wlen++] = repl;
        } else {
            MultiByteToWideChar(1251, 0, &lpszStr[i], 1, &wbuf[wlen++], 1);
        }
        i++;
    }
    wbuf[wlen] = L'\0';

    return GetTextExtentExPointW(hdc, wbuf, wlen, nMaxExtent, lpnFit, alpDx, lpSize);
}

// Hook TextOutA
typedef BOOL (WINAPI *PFN_TextOutA)(HDC, int, int, LPCSTR, int);
static PFN_TextOutA Real_TextOutA = NULL;

static BOOL WINAPI Hook_TextOutA(HDC hdc, int x, int y, LPCSTR lpString, int c) {
    if (!lpString || c <= 0) {
        if (Real_TextOutA) return Real_TextOutA(hdc, x, y, lpString, c);
        return TextOutA(hdc, x, y, lpString, c);
    }

    WCHAR wbuf[1024];
    int wlen = 0;
    for (int i = 0; i < c && wlen < 1023; ) {
        unsigned char b = (unsigned char)lpString[i];
        if ((b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC)) {
            if (i + 1 < c) {
                MultiByteToWideChar(932, 0, &lpString[i], 2, &wbuf[wlen++], 1);
                i += 2;
                continue;
            }
        }
        WCHAR repl = RemapCharW(lpString[i]);
        if (repl) {
            wbuf[wlen++] = repl;
        } else {
            MultiByteToWideChar(1251, 0, &lpString[i], 1, &wbuf[wlen++], 1);
        }
        i++;
    }
    wbuf[wlen] = L'\0';

    return TextOutW(hdc, x, y, wbuf, wlen);
}

// Hook ExtTextOutA
typedef BOOL (WINAPI *PFN_ExtTextOutA)(HDC, int, int, UINT, const RECT*, LPCSTR, UINT, const INT*);
static PFN_ExtTextOutA Real_ExtTextOutA = NULL;

static BOOL WINAPI Hook_ExtTextOutA(HDC hdc, int x, int y, UINT options, const RECT* lprect, LPCSTR lpString, UINT c, const INT* lpDx) {
    if (!lpString || c == 0) {
        if (Real_ExtTextOutA) return Real_ExtTextOutA(hdc, x, y, options, lprect, lpString, c, lpDx);
        return ExtTextOutA(hdc, x, y, options, lprect, lpString, c, lpDx);
    }

    WCHAR wbuf[1024];
    int wlen = 0;
    for (UINT i = 0; i < c && wlen < 1023; ) {
        unsigned char b = (unsigned char)lpString[i];
        if ((b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC)) {
            if (i + 1 < c) {
                MultiByteToWideChar(932, 0, &lpString[i], 2, &wbuf[wlen++], 1);
                i += 2;
                continue;
            }
        }
        WCHAR repl = RemapCharW(lpString[i]);
        if (repl) {
            wbuf[wlen++] = repl;
        } else {
            MultiByteToWideChar(1251, 0, &lpString[i], 1, &wbuf[wlen++], 1);
        }
        i++;
    }
    wbuf[wlen] = L'\0';

    return ExtTextOutW(hdc, x, y, options, lprect, wbuf, wlen, lpDx);
}

static void LoadPrivateFont() {
    char exePath[MAX_PATH];
    char fontPath[MAX_PATH];
    char fontFile[LF_FACESIZE + 8];

    snprintf(fontFile, sizeof(fontFile), "%s.ttf", g_FontNameA);

    if (GetModuleFileNameA(NULL, exePath, MAX_PATH)) {
        char* lastSlash = strrchr(exePath, '\\');
        if (lastSlash) {
            *lastSlash = '\0';
            snprintf(fontPath, sizeof(fontPath), "%s\\%s", exePath, fontFile);
        } else {
            snprintf(fontPath, sizeof(fontPath), ".\\%s", fontFile);
        }
    } else {
        snprintf(fontPath, sizeof(fontPath), ".\\%s", fontFile);
    }

    if (GetFileAttributesA(fontPath) != INVALID_FILE_ATTRIBUTES) {
        int res = AddFontResourceExA(fontPath, FR_PRIVATE, NULL);
        DbgLog("[NekokoiHook] AddFontResourceExA('%s'): added %d font(s)\n", fontPath, res);
    } else {
        // Also try current directory relative
        int res = AddFontResourceExA(fontFile, FR_PRIVATE, NULL);
        DbgLog("[NekokoiHook] AddFontResourceExA('%s'): added %d font(s)\n", fontFile, res);
    }
}

static void InitHooks() {
    HMODULE hGdi = GetModuleHandleA("gdi32.dll");
    if (!hGdi) hGdi = LoadLibraryA("gdi32.dll");
    if (hGdi) {
        void* pCFA = (void*)GetProcAddress(hGdi, "CreateFontA");
        if (pCFA) InstallHook(pCFA, (void*)Hook_CreateFontA, (void**)&Real_CreateFontA, "CreateFontA");

        void* pCFW = (void*)GetProcAddress(hGdi, "CreateFontW");
        if (pCFW) InstallHook(pCFW, (void*)Hook_CreateFontW, (void**)&Real_CreateFontW, "CreateFontW");

        void* pCFIA = (void*)GetProcAddress(hGdi, "CreateFontIndirectA");
        if (pCFIA) InstallHook(pCFIA, (void*)Hook_CreateFontIndirectA, (void**)&Real_CreateFontIndirectA, "CreateFontIndirectA");

        void* pCFIW = (void*)GetProcAddress(hGdi, "CreateFontIndirectW");
        if (pCFIW) InstallHook(pCFIW, (void*)Hook_CreateFontIndirectW, (void**)&Real_CreateFontIndirectW, "CreateFontIndirectW");

        void* pGGOA = (void*)GetProcAddress(hGdi, "GetGlyphOutlineA");
        if (pGGOA) InstallHook(pGGOA, (void*)Hook_GetGlyphOutlineA, (void**)&Real_GetGlyphOutlineA, "GetGlyphOutlineA");

        void* pTPA = (void*)GetProcAddress(hGdi, "GetTextExtentPoint32A");
        if (pTPA) InstallHook(pTPA, (void*)Hook_GetTextExtentPoint32A, (void**)&Real_GetTextExtentPoint32A, "GetTextExtentPoint32A");

        void* pTEPA = (void*)GetProcAddress(hGdi, "GetTextExtentExPointA");
        if (pTEPA) InstallHook(pTEPA, (void*)Hook_GetTextExtentExPointA, (void**)&Real_GetTextExtentExPointA, "GetTextExtentExPointA");

        void* pTOA = (void*)GetProcAddress(hGdi, "TextOutA");
        if (pTOA) InstallHook(pTOA, (void*)Hook_TextOutA, (void**)&Real_TextOutA, "TextOutA");

        void* pETOA = (void*)GetProcAddress(hGdi, "ExtTextOutA");
        if (pETOA) InstallHook(pETOA, (void*)Hook_ExtTextOutA, (void**)&Real_ExtTextOutA, "ExtTextOutA");
    }

    HMODULE hUser = GetModuleHandleA("user32.dll");
    if (!hUser) hUser = LoadLibraryA("user32.dll");
    if (hUser) {
        void* pSWTA = (void*)GetProcAddress(hUser, "SetWindowTextA");
        if (pSWTA) InstallHook(pSWTA, (void*)Hook_SetWindowTextA, (void**)&Real_SetWindowTextA, "SetWindowTextA");

        void* pSWTW = (void*)GetProcAddress(hUser, "SetWindowTextW");
        if (pSWTW) InstallHook(pSWTW, (void*)Hook_SetWindowTextW, (void**)&Real_SetWindowTextW, "SetWindowTextW");

        void* pCWEA = (void*)GetProcAddress(hUser, "CreateWindowExA");
        if (pCWEA) InstallHook(pCWEA, (void*)Hook_CreateWindowExA, (void**)&Real_CreateWindowExA, "CreateWindowExA");

        void* pCWEW = (void*)GetProcAddress(hUser, "CreateWindowExW");
        if (pCWEW) InstallHook(pCWEW, (void*)Hook_CreateWindowExW, (void**)&Real_CreateWindowExW, "CreateWindowExW");

        void* pCNA = (void*)GetProcAddress(hUser, "CharNextA");
        if (pCNA) InstallHook(pCNA, (void*)Hook_CharNextA, (void**)&Real_CharNextA, "CharNextA");
    }

    HMODULE hExe = GetModuleHandleA(NULL);
    if (hExe) {
        HookIAT(hExe, "GDI32.dll", "GetGlyphOutlineA", (void*)Hook_GetGlyphOutlineA);
        HookIAT(hExe, "GDI32.dll", "GetTextExtentPoint32A", (void*)Hook_GetTextExtentPoint32A);
        HookIAT(hExe, "GDI32.dll", "GetTextExtentExPointA", (void*)Hook_GetTextExtentExPointA);
        HookIAT(hExe, "GDI32.dll", "TextOutA", (void*)Hook_TextOutA);
        HookIAT(hExe, "GDI32.dll", "ExtTextOutA", (void*)Hook_ExtTextOutA);
        HookIAT(hExe, "USER32.dll", "CharNextA", (void*)Hook_CharNextA);
    }
}

static void LoadSystemVersionDll() {
    char sysDir[MAX_PATH];
    GetSystemDirectoryA(sysDir, MAX_PATH);
    strcat(sysDir, "\\version.dll");
    hRealVersion = LoadLibraryA(sysDir);
    if (hRealVersion) {
        pfnGetFileVersionInfoA = (PFN_GetFileVersionInfoA)GetProcAddress(hRealVersion, "GetFileVersionInfoA");
        pfnGetFileVersionInfoW = (PFN_GetFileVersionInfoW)GetProcAddress(hRealVersion, "GetFileVersionInfoW");
        pfnGetFileVersionInfoSizeA = (PFN_GetFileVersionInfoSizeA)GetProcAddress(hRealVersion, "GetFileVersionInfoSizeA");
        pfnGetFileVersionInfoSizeW = (PFN_GetFileVersionInfoSizeW)GetProcAddress(hRealVersion, "GetFileVersionInfoSizeW");
        pfnVerQueryValueA = (PFN_VerQueryValueA)GetProcAddress(hRealVersion, "VerQueryValueA");
        pfnVerQueryValueW = (PFN_VerQueryValueW)GetProcAddress(hRealVersion, "VerQueryValueW");
    }
}

static DWORD WINAPI TitleWatcherThread(LPVOID lpParam) {
    DWORD pid = GetCurrentProcessId();
    for (int i = 0; i < 100; i++) {
        Sleep(100);
        if (g_WindowTitleW[0] != L'\0') {
            HWND top = GetTopWindow(GetDesktopWindow());
            while (top) {
                DWORD winPid = 0;
                GetWindowThreadProcessId(top, &winPid);
                if (winPid == pid && IsWindowVisible(top)) {
                    WCHAR title[256];
                    GetWindowTextW(top, title, 256);
                    if (wcscmp(title, g_WindowTitleW) != 0 && wcslen(title) > 0) {
                        DbgLog("[NekokoiHook] TitleWatcher: changing title from '%ls'\n", title);
                        SetWindowTextW(top, g_WindowTitleW);
                    }
                }
                top = GetNextWindow(top, GW_HWNDNEXT);
            }
        }
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        g_hHookDll = (HMODULE)hinstDLL;
        DbgLog("[NekokoiHook] === version.dll attached (PID=%u) ===\n", GetCurrentProcessId());
        ApplyStarterPayload();
        LoadConfig();
        LoadSystemVersionDll();
        LoadPrivateFont();
        InitHooks();
        CreateThread(NULL, 0, TitleWatcherThread, NULL, 0, NULL);
    }
    return TRUE;
}



