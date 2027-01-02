/* Checks how controller.asi starts: asi.exe <folder with vital.dll and its DLLs> <controller.asi> <taken: 0 or 1>
 * Run a copy of asi.exe in that folder: Windows looks for DINPUT.dll next to the program first.
 * taken = 1: the folder has the mod's own DINPUT.dll, so the plugin must leave everything alone. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void **Slot(BYTE *v)
{
    IMAGE_NT_HEADERS *nt = (void *)(v + ((IMAGE_DOS_HEADER *)(void *)v)->e_lfanew);
    IMAGE_IMPORT_DESCRIPTOR *i = (void *)(v + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; i->Name; i++) {
        if (lstrcmpiA((char *)v + i->Name, "DINPUT.dll") || !i->OriginalFirstThunk) continue;
        DWORD *n = (void *)(v + i->OriginalFirstThunk);
        void **t = (void *)(v + i->FirstThunk);
        for (; *n; n++, t++) if (!(*n & 0x80000000) && !strcmp((char *)v + *n + 2, "DirectInputCreateA")) return t;
    }
    return NULL;
}

static HMODULE Owner(void *f)
{
    MEMORY_BASIC_INFORMATION mi;
    return VirtualQuery(f, &mi, sizeof mi) ? mi.AllocationBase : NULL;
}

static int g_bad;
static void Check(int ok, const char *what) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); g_bad += !ok; }

int main(int c, char **a)
{
    if (c < 4) return 2;
    int taken = atoi(a[3]);
    SetCurrentDirectoryA(a[1]);
    HMODULE p = LoadLibraryA(a[2]);             /* as an ASI loader may do: before the game's DLLs are there */
    Check(p != NULL, "the plugin loads without vital.dll");
    HMODULE v = LoadLibraryA("vital.dll");
    if (!p || !v) { printf("FAIL vital.dll, error %lu\n", GetLastError()); return 1; }
    void **s = Slot((BYTE *)(void *)v), *was = s ? *s : NULL;
    void (__cdecl *init)(void) = (void *)GetProcAddress(p, "InitializeASI");
    Check(s && init, "the entry and InitializeASI exist");
    if (!s || !init) return 1;
    init();
    if (taken) Check(*s == was, "leaves the game to the DINPUT.dll that is already there");
    else Check(*s != was && Owner(*s) == p, "the game now calls the plugin");
    void *now = *s;
    init();
    Check(*s == now, "a second start changes nothing");
    if (!taken) {
        void *di = NULL;
        HRESULT (WINAPI *make)(HINSTANCE, DWORD, void **, void *) = (void *)*s;
        Check(make(GetModuleHandleA(NULL), 0x0700, &di, NULL) == 0 && di, "DirectInput is created through the plugin");
    }
    fflush(stdout);
    ExitProcess(g_bad != 0);
}
