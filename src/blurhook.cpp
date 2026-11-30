// FileBluryHook.dll - runs inside explorer.exe and makes File Explorer see-through.
//
// How it works:
//  1. Extends the DWM frame over the whole Explorer window and asks for an
//     Acrylic backdrop. Pixels that Explorer paints pure black (alpha 0) now
//     show the blurred desktop behind the window.
//  2. Hooks user32!FillRect in every loaded module (IAT patch). Whenever
//     Explorer fills a background with a dark colour, we fill with pure black
//     instead, so that area turns into blur.
//
// Experimental: if something looks broken, run FileBlury.exe --restore.

#include <windows.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#include <cstring>
#include <cwchar>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

static int (WINAPI* RealFillRect)(HDC, const RECT*, HBRUSH) = nullptr;

static HRESULT (WINAPI* RealDwmExtend)(HWND, const MARGINS*) = nullptr;

// Explorer keeps resetting its own frame margins; force them to cover the whole window.
static HRESULT WINAPI HookDwmExtend(HWND hwnd, const MARGINS*) {
    MARGINS m = { -1, -1, -1, -1 };
    return RealDwmExtend(hwnd, &m);
}

// Undocumented but stable API used by most blur tools.
struct ACCENT_POLICY { int AccentState; int AccentFlags; DWORD GradientColor; int AnimationId; };
struct WINCOMPATTRDATA { int Attribute; PVOID Data; SIZE_T SizeOfData; };
static BOOL (WINAPI* SetWCA)(HWND, WINCOMPATTRDATA*) = nullptr;

// 0 = blur (default), 1 = acrylic. Put the word "acrylic" in effect.txt next to the DLL to switch.
static int g_effect = 0;

static void LoadEffect(HMODULE self) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(self, path, MAX_PATH);
    wchar_t* slash = wcsrchr(path, L'\\');
    if (!slash) return;
    lstrcpyW(slash + 1, L"effect.txt");
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    char buf[32] = {};
    DWORD n = 0;
    ReadFile(f, buf, sizeof(buf) - 1, &n, nullptr);
    CloseHandle(f);
    if (strstr(buf, "acrylic")) g_effect = 1;
}

static bool IsDark(COLORREF c) {
    return GetRValue(c) < 60 && GetGValue(c) < 60 && GetBValue(c) < 60;
}

static int WINAPI HookFillRect(HDC hdc, const RECT* rc, HBRUSH br) {
    COLORREF color;
    ULONG_PTR v = (ULONG_PTR)br;
    if (v > 0 && v <= 31) {
        color = GetSysColor((int)v - 1);          // (HBRUSH)(COLOR_xxx + 1)
    } else {
        LOGBRUSH lb{};
        if (!GetObjectW(br, sizeof(lb), &lb) || lb.lbStyle != BS_SOLID)
            return RealFillRect(hdc, rc, br);
        color = lb.lbColor;
    }
    if (IsDark(color))
        return RealFillRect(hdc, rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
    return RealFillRect(hdc, rc, br);
}

// Patch the import table of one module so its FillRect calls go to us.
static void PatchModule(HMODULE mod) {
    auto base = (BYTE*)mod;
    auto dos = (IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return;

    for (auto imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); imp->Name; ++imp) {
        auto thunk = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);
        for (; thunk->u1.Function; ++thunk) {
            ULONG_PTR repl;
            if ((void*)thunk->u1.Function == (void*)RealFillRect) repl = (ULONG_PTR)HookFillRect;
            else if (RealDwmExtend && (void*)thunk->u1.Function == (void*)RealDwmExtend) repl = (ULONG_PTR)HookDwmExtend;
            else continue;
            DWORD old;
            if (VirtualProtect(&thunk->u1.Function, sizeof(void*), PAGE_READWRITE, &old)) {
                thunk->u1.Function = repl;
                VirtualProtect(&thunk->u1.Function, sizeof(void*), old, &old);
            }
        }
    }
}

static void PatchAllModules() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return;
    MODULEENTRY32W me{ sizeof(me) };
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&HookFillRect, &self);
    if (Module32FirstW(snap, &me)) {
        do {
            if (me.hModule != self) PatchModule(me.hModule);
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
}

static BOOL CALLBACK StyleWindow(HWND hwnd, LPARAM) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;

    wchar_t cls[64];
    GetClassNameW(hwnd, cls, 64);
    if (lstrcmpW(cls, L"CabinetWClass") != 0) return TRUE;
    if (GetPropW(hwnd, L"FileBluryDone")) return TRUE;

    // Explorer's own private Mica (attribute 1029) paints an opaque layer
    // over everything - that's why our black areas stayed black. Turn it off.
    int off = 0;
    DwmSetWindowAttribute(hwnd, 1029, &off, sizeof(off));

    MARGINS m = { -1, -1, -1, -1 };
    RealDwmExtend(hwnd, &m);

    DWM_BLURBEHIND bb = {};
    bb.dwFlags = DWM_BB_ENABLE;
    bb.fEnable = TRUE;
    DwmEnableBlurBehindWindow(hwnd, &bb);

    int dark = 1;
    DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));

    if (g_effect == 0 && SetWCA) {
        // Classic blur-behind: always blurs, even when the window isn't focused.
        int none = 1;
        DwmSetWindowAttribute(hwnd, 38, &none, sizeof(none));
        ACCENT_POLICY ap = { 3 /* ACCENT_ENABLE_BLURBEHIND */, 0, 0, 0 };
        WINCOMPATTRDATA d = { 19 /* WCA_ACCENT_POLICY */, &ap, sizeof(ap) };
        SetWCA(hwnd, &d);
    } else {
        int backdrop = 3; // Acrylic system backdrop
        DwmSetWindowAttribute(hwnd, 38, &backdrop, sizeof(backdrop));
    }
    SetPropW(hwnd, L"FileBluryDone", (HANDLE)1);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME | RDW_ERASE);
    return TRUE;
}

static DWORD WINAPI Worker(LPVOID) {
    for (;;) {
        PatchAllModules();          // catches DLLs Explorer loads later
        EnumWindows(StyleWindow, 0);
        Sleep(1000);
    }
}

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(mod);
        LoadEffect(mod);
        RealFillRect = (int (WINAPI*)(HDC, const RECT*, HBRUSH))
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "FillRect");
        RealDwmExtend = (HRESULT (WINAPI*)(HWND, const MARGINS*))
            GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmExtendFrameIntoClientArea");
        SetWCA = (BOOL (WINAPI*)(HWND, WINCOMPATTRDATA*))
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
        if (RealFillRect && RealDwmExtend) CloseHandle(CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr));
    }
    return TRUE;
}
