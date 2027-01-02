/*
 * Boiling Point: Road to Hell - HUD scale, as a plugin for an ASI loader (hudscale.asi).
 *
 * Works on its own or next to the controller mod. The work is done in hud.c; DINPUT.dll, the
 * controller mod without an ASI loader, has the same code built in.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static char g_ini[MAX_PATH], g_logPath[MAX_PATH];
static int g_log;

static void Log(const char *fmt, ...)
{
    if (!g_log) return;
    FILE *f = fopen(g_logPath, "a");
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a);
    fputc('\n', f);
    fclose(f);
}

#include "hud.c"

/* Called while the plugin loads (last = 0) and by the ASI loader afterwards (last = 1): an ASI loader
 * can load plugins before the game's own DLLs are there. */
static void Start(int last)
{
    static int done;
    char b[64];
    if (done) return;
    GetPrivateProfileStringA("HudScale", "HudScale", "1", b, sizeof b, g_ini);
    float scale = (float)atof(b);       /* stops at a comment */
    if (!(scale >= 1)) scale = 1;
    if (scale > 4) scale = 4;
    /* Has the game already asked for the screen size? Then it needs the late way. */
    int late = GetModuleHandleA("Xenus.exe") == (HMODULE)0x59000000 && *(void **)0x5b5d6474;
    done = HudInstall(scale, late) || last;
    if (done) Log("Boiling Point HUD scale 1.10 test 3: %s", g_hudState);
}

void __cdecl InitializeASI(void) { Start(1); }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    (void)r;
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        DWORD n = GetModuleFileNameA(h, g_ini, MAX_PATH - 24);
        char *s = strrchr(g_ini, '\\');
        if (!n || n >= MAX_PATH - 24 || !s) return TRUE;
        s[1] = 0;
        lstrcpyA(g_logPath, g_ini);
        lstrcatA(g_ini, "hudscale.ini");
        lstrcatA(g_logPath, "hudscale.log");
        g_log = GetPrivateProfileIntA("HudScale", "Log", 1, g_ini);
        DeleteFileA(g_logPath);
        Start(0);
    }
    return TRUE;
}
