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
        DbgLog("[NekokoiHook] === version.dll attached (PID=%u) ===\n", GetCurrentProcessId());
        LoadConfig();
        LoadSystemVersionDll();
        LoadPrivateFont();
        InitHooks();
        CreateThread(NULL, 0, TitleWatcherThread, NULL, 0, NULL);
    }
    return TRUE;
}



