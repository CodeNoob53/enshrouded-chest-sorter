// Forwards every dinput8 export to the original DLL in System32. It is loaded
// on first use because LoadLibrary must not be called from DllMain.
#include <windows.h>
#include <unknwn.h>

#include <string>

namespace {

FARPROC original(const char* name) {
    static const HMODULE module = [] {
        wchar_t directory[MAX_PATH]{};
        GetSystemDirectoryW(directory, MAX_PATH);
        return LoadLibraryW((std::wstring(directory) + L"\\dinput8.dll").c_str());
    }();
    return module ? GetProcAddress(module, name) : nullptr;
}

template <typename... Args>
HRESULT forward(const char* name, Args... args) {
    const auto function = reinterpret_cast<HRESULT(WINAPI*)(Args...)>(original(name));
    return function ? function(args...) : E_FAIL;
}

}  // namespace

extern "C" {

HRESULT WINAPI Proxy_DirectInput8Create(HINSTANCE instance, DWORD version, REFIID iid, LPVOID* out, LPUNKNOWN outer) {
    return forward<HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN>("DirectInput8Create", instance, version, iid, out,
                                                                 outer);
}
HRESULT WINAPI Proxy_DllCanUnloadNow() { return forward<>("DllCanUnloadNow"); }
HRESULT WINAPI Proxy_DllGetClassObject(REFCLSID clsid, REFIID iid, LPVOID* out) {
    return forward<REFCLSID, REFIID, LPVOID*>("DllGetClassObject", clsid, iid, out);
}
HRESULT WINAPI Proxy_DllRegisterServer() { return forward<>("DllRegisterServer"); }
HRESULT WINAPI Proxy_DllUnregisterServer() { return forward<>("DllUnregisterServer"); }
LPCVOID WINAPI Proxy_GetdfDIJoystick() {
    const auto function = reinterpret_cast<LPCVOID(WINAPI*)()>(original("GetdfDIJoystick"));
    return function ? function() : nullptr;
}

}
