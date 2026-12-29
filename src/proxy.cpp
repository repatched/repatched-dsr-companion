#include <windows.h>
#include <string>
#include "log.h"

void CompanionThread();

using CreateFn = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, void*);

extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE inst, DWORD ver, REFIID iid, LPVOID* out, void* outer) {
    static CreateFn real = [] {
        // Another dinput8 mod renamed to dinput8_chain.dll takes priority over Windows' own.
        wchar_t exe[MAX_PATH] = {}, sys[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        GetSystemDirectoryW(sys, MAX_PATH);
        std::wstring dir = exe;
        std::wstring chain = dir.substr(0, dir.find_last_of(L"\\/") + 1) + L"dinput8_chain.dll";
        std::wstring stock = std::wstring(sys) + L"\\dinput8.dll";
        auto load = [](const std::wstring& path, HMODULE& m) {
            m = LoadLibraryW(path.c_str());
            return m ? reinterpret_cast<CreateFn>(reinterpret_cast<void*>(GetProcAddress(m, "DirectInput8Create"))) : nullptr;
        };
        HMODULE m = nullptr;
        CreateFn fn = nullptr;
        if (GetFileAttributesW(chain.c_str()) != INVALID_FILE_ATTRIBUTES) {
            fn = load(chain, m);
            Log("proxy: dinput8_chain.dll %s (err %lu)", fn ? "loaded" : "FAILED, using System32", fn ? 0 : GetLastError());
        }
        if (!fn) fn = load(stock, m);
        Log("proxy: DirectInput8Create=%p from %p", reinterpret_cast<void*>(fn), (void*)m);
        return fn;
    }();
    return real ? real(inst, ver, iid, out, outer) : E_FAIL;
}

static DWORD WINAPI Start(LPVOID) { CompanionThread(); return 0; }

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(inst);
        if (HANDLE h = CreateThread(nullptr, 0, Start, nullptr, 0, nullptr)) CloseHandle(h);
    }
    return TRUE;
}
