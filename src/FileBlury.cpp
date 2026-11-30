// FileBlury.exe - loads FileBluryHook.dll into explorer.exe.
//   FileBlury.exe            turn the blur on
//   FileBlury.exe --restore  restart Explorer to turn it off

#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cwchar>

#pragma comment(lib, "user32.lib")

static bool Inject(DWORD pid, const wchar_t* dll) {
    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_VM_OPERATION |
                              PROCESS_VM_WRITE | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!proc) return false;
    SIZE_T size = (wcslen(dll) + 1) * sizeof(wchar_t);
    void* mem = VirtualAllocEx(proc, nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    bool ok = false;
    if (mem && WriteProcessMemory(proc, mem, dll, size, nullptr)) {
        auto loadLib = (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
        HANDLE t = CreateRemoteThread(proc, nullptr, 0, loadLib, mem, 0, nullptr);
        if (t) {
            WaitForSingleObject(t, 5000);
            DWORD code = 0;
            GetExitCodeThread(t, &code);
            ok = code != 0;
            CloseHandle(t);
        }
    }
    if (mem) VirtualFreeEx(proc, mem, 0, MEM_RELEASE);
    CloseHandle(proc);
    return ok;
}

int wmain(int argc, wchar_t** argv) {
    if (argc > 1 && wcscmp(argv[1], L"--restore") == 0) {
        wprintf(L"Restarting Explorer...\n");
        _wsystem(L"taskkill /f /im explorer.exe >nul & start explorer.exe");
        return 0;
    }

    wchar_t dll[MAX_PATH];
    GetModuleFileNameW(nullptr, dll, MAX_PATH);
    wchar_t* slash = wcsrchr(dll, L'\\');
    wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - dll), L"FileBluryHook.dll");
    if (GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES) {
        wprintf(L"FileBluryHook.dll must be in the same folder as FileBlury.exe\n");
        return 1;
    }

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{ sizeof(pe) };
    int count = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"explorer.exe") == 0) {
                bool ok = Inject(pe.th32ProcessID, dll);
                wprintf(L"explorer.exe (pid %lu): %s\n", pe.th32ProcessID, ok ? L"blur on" : L"failed");
                count += ok;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    if (!count) wprintf(L"Couldn't hook Explorer.\n");
    else wprintf(L"Done. Open a File Explorer window. To undo: FileBlury.exe --restore\n");
    Sleep(4000);
    return count ? 0 : 1;
}
