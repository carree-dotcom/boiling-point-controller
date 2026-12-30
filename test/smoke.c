/* Loads the RELEASE DLL given on the command line and exercises it with real hardware. */
#define DIRECTINPUT_VERSION 0x0700
#include <windows.h>
#include <dinput.h>
#include <stdio.h>

int main(int argc, char **argv)
{
    HMODULE h = argc > 1 ? LoadLibraryA(argv[1]) : NULL;
    HRESULT (WINAPI *create)(HINSTANCE, DWORD, LPDIRECTINPUTA *, LPUNKNOWN) = h ? (void *)GetProcAddress(h, "DirectInputCreateA") : NULL;
    LPDIRECTINPUTA di; LPDIRECTINPUTDEVICEA m;
    if (!create) { printf("load failed %lu\n", GetLastError()); return 1; }
    HRESULT hr = create(GetModuleHandleA(NULL), 0x0700, &di, NULL);
    printf("DirectInputCreateA %08lx\n", hr);
    if (FAILED(hr)) return 1;
    hr = di->lpVtbl->CreateDevice(di, &GUID_SysMouse, &m, NULL);
    printf("CreateDevice(mouse) %08lx\n", hr);
    if (FAILED(hr)) return 1;
    Sleep(500);
    m->lpVtbl->Release(m);
    printf("DirectInput refs left: %lu\n", di->lpVtbl->Release(di));
    return 0;
}
