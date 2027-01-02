/*
 * Runs the game's own vital.dll input code against the test build of the proxy.
 * Usage: harness.exe <folder with vital.dll, its dependencies, DINPUT.dll, GAME.INI>
 */
#include <windows.h>
#include <xinput.h>
#include <stdio.h>
#include <math.h>
#include <setjmp.h>

#define RVA_INIT 0x50050   /* ecx = hwnd, eax = ini path */
#define RVA_POLL 0x506a0
#define RVA_DT   0xa4f89c  /* engine frame time, float seconds */
#define RVA_BTN  0x440dac8 /* mouse button bits */
#define RVA_FOCUS 0x93e220 /* focus table, 8 bytes per slot, entity id in the first word */

static BYTE *V;
static HWND g_wnd;
static void (*SetPad)(const XINPUT_GAMEPAD *);
static void (*Connect)(LONG);
static float (*KeyState)(int, int);
static void (*Enable)(DWORD), (*Disable)(DWORD);
static int g_fail, g_down[256], g_up[256];

/* Real key presses, as Windows sees them. However the test ends, they are released: a key left
 * down here makes the player walk by himself in the next game. */
static BYTE g_pressed[256];
static void Key(int vk, int down)
{
    INPUT in = { 0 };
    in.type = INPUT_KEYBOARD; in.ki.wVk = (WORD)vk; in.ki.wScan = (WORD)MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
    in.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | (vk >= VK_PRIOR && vk <= VK_DOWN ? KEYEVENTF_EXTENDEDKEY : 0);
    g_pressed[vk] = (BYTE)down;
    SendInput(1, &in, sizeof in); Sleep(20);
}
__attribute__((noreturn)) static void Quit(int code)
{
    for (int vk = 1; vk < 256; vk++) if (g_pressed[vk]) Key(vk, 0);
    ExitProcess(code);
}
static int g_msg[16];               /* WM_MOUSEMOVE.. counts, index = message - 0x200 */
static int g_wheel;

static void Check(const char *n, int ok, const char *fmt, double a, double b)
{
    printf("%s  %-44s ", ok ? "PASS" : "FAIL", n);
    printf(fmt, a, b);
    puts("");
    if (!ok) g_fail++;
}

/* Stand-in for the player: what the game does with its stance keys. */
static BYTE g_ent[0x1a400], g_sv[0x1a400];   /* the player as drawn (its stance never changes) and as simulated */
static int g_real, g_show = 1;      /* real stance; whether the mod can read it */
static void StanceKey(int vk)
{
    if (vk == VK_NEXT && g_real < 2) g_real++;
    if (vk == VK_PRIOR && g_real > 0) g_real--;
    if (vk == 'C') g_real = 0;
    if (g_show) g_sv[0x1a1d5] = (BYTE)g_real;
}

static LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM a, LPARAM b)
{
    if (m == WM_KEYDOWN) StanceKey((int)a);
    if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN) { g_down[a & 255]++; return 0; }
    if (m == WM_KEYUP || m == WM_SYSKEYUP) { g_up[a & 255]++; return 0; }
    if (m == WM_MOUSEWHEEL) g_wheel += (SHORT)HIWORD(a);
    if (m >= WM_MOUSEFIRST && m < WM_MOUSEFIRST + 16) g_msg[m - WM_MOUSEFIRST]++;
    return DefWindowProcA(w, m, a, b);
}
static void Pump(void) { MSG m; while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&m); }

static void Init(const char *ini)
{
    void *fn = V + RVA_INIT; HWND w = g_wnd;
    __asm__ volatile("call *%2" : "+c"(w), "+a"(ini) : "r"(fn) : "edx", "memory", "cc");
}
static void Poll(float dt) { *(float *)(V + RVA_DT) = dt; ((void (*)(void))(V + RVA_POLL))(); }

static double Now(void)
{
    LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f);
    return (double)c.QuadPart / f.QuadPart;
}
static const int ids[] = { 1, 2, 0x28, 0x29, 3, 4, 0x24, 0x25, 0x26, 0x27 };
enum { FWD, BACK, SL, SR, TL, TR, MXN, MXP, MYN, MYP, NID };
static double acc[NID];

/* Runs the engine poll at a frame rate; acc[] = accumulated value / second. */
static LONG (*RealMouse)(void);
static LONG g_hand;          /* real mouse counts during the last run */
static int RunOnce(double fps, double secs)
{
    int lost = 0;
    double t0, last, next;
    for (int i = 0; i < 6; i++) { Sleep(8); Pump(); Poll(0.008f); }  /* let filters settle */
    for (int i = 0; i < NID; i++) { KeyState(ids[i], 2); acc[i] = 0; }
    RealMouse();
    t0 = last = Now(); next = t0 + 1 / fps;
    while (last - t0 < secs) {
        while (Now() < next) Sleep(next - Now() > 0.003 ? 1 : 0);
        double n = Now();
        if (GetForegroundWindow() != g_wnd) lost++;
        Pump();
        Poll((float)(n - last)); last = n; next = n + 1 / fps;
        for (int i = 0; i < NID; i++) acc[i] += KeyState(ids[i], 2);
    }
    for (int i = 0; i < NID; i++) acc[i] /= last - t0;
    g_hand = RealMouse();
    return lost;
}
/* A run disturbed by focus loss or a real mouse says nothing about the mod: redo it. */
static void Run(double fps, double secs)
{
    for (int i = 0; i < 4; i++) {
        int lost = RunOnce(fps, secs);
        if (!lost && !g_hand) return;
        printf("      disturbed (focus lost in %d frames, real mouse moved %ld), retrying\n", lost, g_hand);
        if (lost) { SetForegroundWindow(g_wnd); SetActiveWindow(g_wnd); Sleep(500); Pump(); }
    }
    /* Without focus every following test would fail and say nothing about the mod. */
    printf("\nSTOPPED: another window keeps the focus. No result, run it again.\n");
    Quit(3);
}
static void Pad(WORD b, int lt, int rt, double lx, double ly, double rx, double ry)
{
    XINPUT_GAMEPAD p = { b, (BYTE)lt, (BYTE)rt, (SHORT)(lx * 32767), (SHORT)(ly * 32767), (SHORT)(rx * 32767), (SHORT)(ry * 32767) };
    SetPad(&p); Sleep(40);
}
static int Near(double v, double want, double tol) { return fabs(v - want) <= tol; }

/* Pretends the player's input goes to an entity of this type, as when driving. */
static void Focus(DWORD type)
{
    BYTE **cl = (void *)GetProcAddress((HMODULE)V, "?cl_ent@@3PAPAVt_entity@@A");
    *(DWORD *)(g_ent + 8) = type;
    cl[500] = type ? g_ent : NULL;
    BYTE **sv = (void *)GetProcAddress((HMODULE)V, "?sv_ent@@3PAPAVt_entity@@A");
    *(DWORD *)(g_sv + 8) = type; sv[500] = type ? g_sv : NULL;
    *(WORD *)(V + RVA_FOCUS + 4 * 8) = type ? 500 : 0;
    Poll(0.016f); Sleep(30);        /* the mod looks at this from the engine poll */
}
static void Centre(void)
{
    RECT r; POINT o = { 0, 0 };
    GetClientRect(g_wnd, &r); ClientToScreen(g_wnd, &o);
    SetCursorPos(o.x + r.right / 2, o.y + r.bottom / 2); Sleep(30); Pump();
}
/* Cursor travel in pixels while the pad is held for ms. */
static POINT Travel(WORD b, double lx, double ly, int ms)
{
    POINT a, z; Centre(); GetCursorPos(&a);
    XINPUT_GAMEPAD p = { b, 0, 0, (SHORT)(lx * 32767), (SHORT)(ly * 32767), 0, 0 };
    SetPad(&p); Sleep(ms); ZeroMemory(&p, sizeof p); SetPad(&p); Sleep(20); Pump();
    GetCursorPos(&z); z.x -= a.x; z.y -= a.y; return z;
}

static void TestVehicle(double kW, double kD)
{
    static const struct { DWORD tag; const char *n; } v[] = {
        { 0x65636172, "car" }, { 0x65746e6b, "tank" }, { 0x6e746e6b, "tank 2" },
        { 0x65736870, "ship" }, { 0x6568656c, "helicopter" }, { 0x65706c6e, "plane" } };
    char name[96];
    for (size_t i = 0; i < sizeof v / sizeof *v; i++) {
        Focus(v[i].tag); Pad(0, 0, 255, 0, 0, 0, 0); Run(60, 0.3);
        snprintf(name, sizeof name, "%s: RT = accelerate, does not fire", v[i].n);
        Check(name, Near(acc[FWD], kW, 0.08) && acc[BACK] == 0 && !*(int *)(V + RVA_BTN), "%.3f (want %.3f)", acc[FWD], kW);
    }
    Focus(0x65636172);
    Pad(0, 255, 0, 0, 0, 0, 0); Run(60, 0.5);
    Check("car: LT = brake, no zoom", Near(acc[BACK], kW, 0.06) && acc[FWD] == 0 && !*(int *)(V + RVA_BTN), "%.3f (want %.3f)", acc[BACK], kW);
    Pad(0, 0, 143, 0, 0, 0, 0); Run(60, 0.5);
    Check("car: half trigger = half throttle", Near(acc[FWD], kW / 2, 0.05), "%.3f (want %.3f)", acc[FWD], kW / 2);
    Pad(0, 0, 0, 0, 1, 0, 0); Run(60, 0.5);
    Check("car: stick forward does nothing", acc[FWD] == 0 && acc[BACK] == 0, "%.3f (want %.0f)", acc[FWD], 0);
    Pad(0, 0, 255, 1, 0, 0, 0); Run(60, 0.5);
    Check("car: steer right on full throttle", Near(acc[SR], kD, 0.05) && Near(acc[FWD], kW, 0.06), "steer=%.3f gas=%.3f", acc[SR], acc[FWD]);
    Pad(XINPUT_GAMEPAD_RIGHT_SHOULDER, 0, 0, 0, 0, 0, 0); Poll(0.016f);
    Check("car: RB = fire", (*(int *)(V + RVA_BTN) & 3) == 1, "bits=%.0f (want %.0f)", *(int *)(V + RVA_BTN), 1);

    Pad(0, 0, 255, 0, 0, 0, 0); Focus(0x706c6179); Poll(0.016f);
    Check("getting out with RT held does not shoot", !*(int *)(V + RVA_BTN), "bits=%.0f (want %.0f)", *(int *)(V + RVA_BTN), 0);
    Pad(0, 0, 0, 0, 0, 0, 0); Pad(0, 0, 255, 0, 0, 0, 0); Poll(0.016f);
    Check("on foot: RT fires again", (*(int *)(V + RVA_BTN) & 3) == 1, "bits=%.0f (want %.0f)", *(int *)(V + RVA_BTN), 1);
    Focus(0x6576756c); Pad(0, 0, 0, 0, 0, 0, 0); Pad(0, 0, 255, 0, 0, 0, 0); Poll(0.016f);
    Check("mounted gun: RT fires", (*(int *)(V + RVA_BTN) & 3) == 1, "bits=%.0f (want %.0f)", *(int *)(V + RVA_BTN), 1);
    Pad(0, 0, 0, 0, 0, 0, 0); Focus(0); Poll(0.016f);
}

/* Gives the focus to another program and takes it back. */
static void Away(void)
{
    HWND other = GetWindow(g_wnd, GW_HWNDNEXT);
    while (other && !IsWindowVisible(other)) other = GetWindow(other, GW_HWNDNEXT);
    SetForegroundWindow(other ? other : GetDesktopWindow());
    for (int i = 0; i < 10; i++) { Sleep(20); Pump(); }
    printf("      focus away: %s\n", GetForegroundWindow() != g_wnd ? "yes" : "NO");
    for (int i = 0; i < 20 && GetForegroundWindow() != g_wnd; i++) { SetForegroundWindow(g_wnd); SetActiveWindow(g_wnd); Sleep(50); Pump(); }
}

/* Windows thinks S is down from before the game had the focus: walking or driving backwards. */
static void TestOldKey(void)
{
    Poll(0.016f); Key('S', 1); Pump(); Run(60, 0.3); double ghost = acc[BACK];
    Check("S pressed during play walks back", ghost > 0, "%.3f%.0f", ghost, 0);
    Away(); Run(60, 0.3); BYTE ks[256]; GetKeyboardState(ks);
    Check("S from before the focus does nothing", (GetAsyncKeyState('S') & 0x8000) && !acc[BACK], "down=%.0f back=%.3f", (GetAsyncKeyState('S') & 0x8000) != 0, acc[BACK]);
    Key('S', 1); Pump(); Run(60, 0.3);          /* what a keyboard sends while a key is held */
    Check("S that is really held works again", acc[BACK] > 0, "%.3f%.0f", acc[BACK], 0);
    Key('S', 0); Pump(); Run(60, 0.3);
    Check("S released stops", !acc[BACK], "%.3f%.0f", acc[BACK], 0);
}

/* The game missed a key release: walking or spinning by itself. */
static void TestStale(void)
{
    static const struct { int vk, id, i; const char *n; } k[] = {
        { VK_RIGHT, 4, TR, "Right Arrow (camera spins)" }, { 'A', 0x28, SL, "A (walks left)" } };
    char name[96];
    for (int j = 0; j < 2; j++) {
        BYTE ks[256]; float before = 0;
        Pump(); GetKeyboardState(ks); ks[k[j].vk] |= 0x80; SetKeyboardState(ks);
        KeyState(k[j].id, 2);
        for (int i = 0; i < 5; i++) { Poll(0.016f); before += KeyState(k[j].id, 2); Sleep(10); }
        for (int i = 0; i < 25; i++) { Poll(0.016f); Sleep(16); }
        Run(60, 0.3);
        snprintf(name, sizeof name, "stuck %s stops", k[j].n);
        Check(name, before > 0 && acc[k[j].i] == 0, "before=%.4f after=%.4f", before, acc[k[j].i]);
        Key(k[j].vk, 1); Run(60, 0.4);      /* turning starts slowly, leave that out */
        Run(60, 0.6); double held = acc[k[j].i]; Run(60, 0.3);
        snprintf(name, sizeof name, "really holding %s keeps working", k[j].n);
        Check(name, held > 0 && Near(acc[k[j].i], held, held * 0.1), "%.4f then %.4f", held, acc[k[j].i]);
        Key(k[j].vk, 0); Pump();
    }
}

/* The game's texts are not loaded here: stand in for its text lookup. */
static const char *g_text;
static int g_probe;                 /* ask for key names from inside the help function, then leave it */
static char g_probed[2][64];
static jmp_buf g_out;
static int __cdecl FakeText(int id, char *out, int max)
{
    (void)max;
    if (g_probe) {
        int (*Name)(int, char *) = (void *)GetProcAddress((HMODULE)V, "?kmGetHardkeyName@@YAHHPAD@Z");
        g_probe = 0;
        Name('W', g_probed[0]); Name('Q', g_probed[1]);
        longjmp(g_out, 1);
    }
    if (g_text) { lstrcpyA(out, g_text); g_text = NULL; } else sprintf(out, "text%x", id & 0xffff);
    return 1;
}

/* Runs the real popup text code of game.dll (build of 2005-07-29). */
static void TestPopup(void)
{
    static const struct { DWORD in; const char *text, *has[4]; } t[] = {
        { 0, "Press the {11} key to view the Mission List.", { "C or B key to view" } },
        { 0, "To climb: use {1} and {2}. Use the {10} key to jump. Take: {7}.", { "W or LS and", "S or LS. Use", " or A key", " or Y." } },
        { 0x65636172, "Drive forwards: {1} |Drive in reverse: {2}|Turn left/right: {40}, {41}|Fire {6}", { "W or RT |", "S or LT|", "A or LS, D or LS|", " or RB" } } };
    HMODULE g = LoadLibraryA("game_clean.dll");
    DWORD at = 0xca700;                 /* 0xca6c0 in the Unofficial Patch */
    if (g && memcmp((BYTE *)g + at, "\xb8\x80\x10\x00\x00", 5)) at = 0xca6c0;
    if (!g || memcmp((BYTE *)g + at, "\xb8\x80\x10\x00\x00", 5)) { printf("SKIP  popup texts: game_clean.dll missing or another build (%lu)\n", GetLastError()); return; }
    void (*Format)(int, char *) = (void *)((BYTE *)g + at);
    char s[4096], n[64];
    for (int i = 0; i < 3; i++) {
        Focus(t[i].in); g_text = t[i].text; memset(s, 0, sizeof s);
        Format(0x14, s);
        int ok = 1; for (int j = 0; j < 4 && t[i].has[j]; j++) ok &= strstr(s, t[i].has[j]) != NULL;
        snprintf(n, sizeof n, "popup text %d", i + 1);
        Check(n, ok, "", 0, 0); printf("      \"%s\"\n", s);
    }
    /* Getting in: the text is made while the input still goes to the player. */
    int (*Show)(DWORD) = (void *)GetProcAddress(GetModuleHandleA("game.dll"), "tutorialShow");
    int (*Name)(int, char *) = (void *)GetProcAddress((HMODULE)V, "?kmGetHardkeyName@@YAHHPAD@Z");
    if (!Show || *(BYTE *)Show != 0xe9) { Check("help text function is hooked", 0, "%.0f", 0, 0); return; }
    /* The original looks up its texts in the running game, so let it end at once:
     * its own switch for "help texts off" is zero here. Ask for a name from inside. */
    Focus(0x706c6179);
    Check("help texts off: nothing breaks", Show(0x65636172) == 0, "%.0f", 0, 0);
    /* Now with help texts on, through the real function up to its text lookup. */
    DWORD *on = *(DWORD **)((BYTE *)Show + 11), was = *on;
    float *clock = (float *)GetProcAddress((HMODULE)V, "?DrawFrameTime@@3MA"), t0 = *clock;
    *on = 1; *clock = 1000; g_probe = 1;
    if (!setjmp(g_out)) Show(0x65636172);
    int reached = !g_probe; g_probe = 0; *on = was; *clock = t0;
    Check("car help text while getting in: vehicle buttons", reached && !strcmp(g_probed[0], "W or RT") && !strcmp(g_probed[1], "Q or A"), "reached=%.0f", reached, 0);
    printf("      \"%s\", \"%s\"\n", g_probed[0], g_probed[1]);
    Show(0x65636172);                   /* a normal return, so the mod forgets the car */
    Name('W', s); Check("on foot again after a vehicle help text", !strcmp(s, "W or LS"), "", 0, 0);
    g_text = NULL; Focus(0);
}

/* Frames pass, as in the game. */
static void Frames(int ms) { for (double t = Now() + ms / 1000.0; Now() < t; ) { Pump(); Poll(0.016f); Sleep(12); } }

/* Presses buttons for ms and checks exactly which keys the game gets, in order of vk. */
static void Press(const char *n, WORD first, WORD b, int ms, int vk1, int vk2)
{
    if (first) { Pad(first, 0, 0, 0, 0, 0, 0); Frames(60); }
    ZeroMemory(g_down, sizeof g_down); ZeroMemory(g_up, sizeof g_up);
    Pad(first | b, 0, 0, 0, 0, 0, 0); Frames(ms);
    Pad(first, 0, 0, 0, 0, 0, 0); Frames(first ? 60 : 350);
    if (first) { Pad(0, 0, 0, 0, 0, 0, 0); Frames(350); }
    int bad = 0, d = 0, u = 0; char got[64] = "";
    for (int i = 0; i < 256; i++) {
        d += g_down[i]; u += g_up[i];
        int want = (i == vk1) + (i == vk2);
        if (i && (g_down[i] != want || g_up[i] != want)) bad = 1;
        if (g_down[i] && strlen(got) < 50) sprintf(got + strlen(got), " %d", i);
    }
    Check(n, !bad && !(GetAsyncKeyState(vk1) & 0x8000), "down=%.0f up=%.0f", d, u);
    if (bad) printf("      keys pressed:%s\n", got);
}

static void Stance(const char *n, int ms, int want)
{
    char s[96]; snprintf(s, sizeof s, "%s", n);
    Pad(XINPUT_GAMEPAD_B, 0, 0, 0, 0, 0, 0); Frames(ms);
    Pad(0, 0, 0, 0, 0, 0, 0); Frames(900);
    Check(s, g_real == want, "stance=%.0f (want %.0f)", g_real, want);
}

/* The list of things to take, in the real game.dll. */
static void Loot(int container, int all)
{
    BYTE *f = (BYTE *)GetModuleHandleA("game.dll") + 0xbfe20;
    BYTE *e = *(BYTE **)(f + 17);
    ZeroMemory(e, 144);
    *(WORD *)e = 1; *(DWORD *)(e + 8) = container != 0;
    if (all) { *(WORD *)(e + 12) = 12; *(DWORD *)(e + 20) = 1; }
    **(WORD **)(f + 3) = (WORD)container;
    Frames(80);
}

/* The menu at a vehicle, in the real game.dll: entries 1 to n. */
static void Vehicle(int id, int n)
{
    BYTE *v = (BYTE *)GetModuleHandleA("game.dll") + 0xcd3c0;
    BYTE *e = *(BYTE **)(v + 0x3d);
    ZeroMemory(e, 120);
    for (int i = 0; i < n; i++) { *(WORD *)(e + 12 * i) = (WORD)(i + 1); *(DWORD *)(e + 12 * i + 8) = 1; }
    **(DWORD **)(v + 5) = id;
    Frames(80);
}

static void TestVehicleMenu(void)
{
    const WORD Y = XINPUT_GAMEPAD_Y, UP = XINPUT_GAMEPAD_DPAD_UP, DN = XINPUT_GAMEPAD_DPAD_DOWN;
    Focus(0x706c6179); Loot(0, 0); Vehicle(1386, 2);
    Press("at a car: tap Y = get in", 0, Y, 80, VK_RETURN, 0);
    Press("at a car: hold Y = trunk (F2) once", 0, Y, 900, VK_F2, 0);
    Press("at a car, 2 entries: D-pad up = inventory", 0, UP, 700, 'I', 0);
    Press("at a car: D-pad left = quick save", 0, XINPUT_GAMEPAD_DPAD_LEFT, 700, VK_F7, 0);
    Vehicle(1386, 4);
    Press("4 entries: hold D-pad up = third (F3)", 0, UP, 700, VK_F3, 0);
    Press("4 entries: hold D-pad down = fourth (F4)", 0, DN, 700, VK_F4, 0);
    Press("4 entries: tap D-pad up = inventory", 0, UP, 80, 'I', 0);
    Press("4 entries: tap D-pad down = map", 0, DN, 80, 'M', 0);
    Vehicle(1386, 1); Press("car without trunk: holding Y = use", 0, Y, 700, VK_RETURN, 0);
    Vehicle(0, 4); Press("walked away: holding Y = use", 0, Y, 700, VK_RETURN, 0);
    Press("walked away: holding D-pad up = inventory", 0, UP, 700, 'I', 0);
    Vehicle(1386, 4); Focus(0x65636172); Frames(100);
    Press("in the car: Y = get out, also when held", 0, Y, 700, VK_RETURN, 0);
    Focus(0x706c6179); Loot(5, 1);
    Press("loot list goes before the car: hold Y = F12", 0, Y, 700, VK_F12, 0);
    Loot(0, 0); Vehicle(0, 0); Focus(0); Frames(60);
}

static void TestLoot(void)
{
    const WORD Y = XINPUT_GAMEPAD_Y;
    int (*Name)(int, char *) = (void *)GetProcAddress((HMODULE)V, "?kmGetHardkeyName@@YAHHPAD@Z");
    char s[80] = "";
    Focus(0x706c6179); Loot(0, 0);
    Press("nothing to take: holding Y = use, once", 0, Y, 700, VK_RETURN, 0);
    Pad(Y, 0, 0, 0, 0, 0, 0); Frames(100);
    Check("nothing to take: Y is down at once (TNT)", GetAsyncKeyState(VK_RETURN) & 0x8000, "", 0, 0);
    Pad(0, 0, 0, 0, 0, 0, 0); Frames(200);
    Loot(5, 1);
    Press("list open: tap Y = search", 0, Y, 80, VK_RETURN, 0);
    Press("list open: hold Y = take all once, no search", 0, Y, 1200, VK_F12, 0);
    ZeroMemory(g_down, sizeof g_down);
    float seen = 0; KeyState(0x9e, 2);
    Pad(Y, 0, 0, 0, 0, 0, 0);
    for (double t = Now() + 0.7; Now() < t; ) { Pump(); Poll(0.016f); float k = KeyState(0x9e, 2); if (k > seen) seen = k; Sleep(5); }
    Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("the game sees its take all action", seen > 0, "%.2f", seen, 0);
    Press("list open: Back+Y = notepad", XINPUT_GAMEPAD_BACK, Y, 700, 'L', 0);
    Loot(5, 0); Press("list without take all: holding Y = use", 0, Y, 700, VK_RETURN, 0);
    Loot(5, 1); Pad(Y, 0, 0, 0, 0, 0, 0); ZeroMemory(g_down, sizeof g_down); Frames(100); Loot(0, 0); Frames(600);
    Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("list closes while holding: no take all", !g_down[VK_F12], "f12=%.0f", g_down[VK_F12], 0);
    Loot(5, 1); Focus(0x65636172); Frames(100);
    Press("in a car: holding Y = use", 0, Y, 700, VK_RETURN, 0);
    Focus(0x706c6179); Loot(0, 0);
    Name(VK_F12, s); Check("name of F12 has the button", strstr(s, " or hold Y") != NULL, "", 0, 0); printf("      \"%s\"\n", s);
    Focus(0); Frames(60);
}

/* A bar with a knife (1), pistol (2), rifle (4) and a medkit (7); 3, 5, 6, 8, 9 are empty. */
static int g_bar[12] = { 0, 11, 12, 0, 14, 0, 0, 17, 0, 0, 99, 12 }, g_barShown = -1, g_barShows;
static void __cdecl BarGet(int i, int *item, int *n) { *item = g_bar[i]; *n = g_bar[i] ? 1 : 0; }
static void __cdecl BarShow(BYTE s) { g_barShown = s; g_barShows++; }
static void BarClear(void) { ZeroMemory(g_down, sizeof g_down); ZeroMemory(g_up, sizeof g_up); g_wheel = 0; g_barShows = 0; g_barShown = -1; }
static int BarKeys(int vk) { int d = 0; for (int i = 1; i < 256; i++) d += g_down[i]; return vk ? d == 1 && g_down[vk] == 1 && g_up[vk] == 1 : d == 0; }
static void TestWeaponBar(HMODULE px)
{
    void (*Set)(void *, void *) = (void *)GetProcAddress(px, "TestBar"); int (*Slot)(void) = (void *)GetProcAddress(px, "TestBarSlot");
    const WORD LB = XINPUT_GAMEPAD_LEFT_SHOULDER, L = XINPUT_GAMEPAD_DPAD_LEFT, R = XINPUT_GAMEPAD_DPAD_RIGHT;
    Set((void *)BarGet, (void *)BarShow); Focus(0x706c6179); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);

    int (*Wheel)(void) = (void *)GetProcAddress(px, "TestWheel"); Wheel();
    BarClear(); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(80); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300); int steps = Wheel();
    Check("tap LB: previous weapon, one step", steps == -1, "steps=%.0f (want %.0f)", steps, -1);
    Check("tap LB: no bar, no number key", BarKeys(0) && !g_barShows && !Slot(), "shown=%.0f slot=%.0f", g_barShows, Slot());

    BarClear(); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(1500);
    Check("hold LB: bar stays, on the weapon in the hand", g_barShown == 2 && g_barShows >= 2 && g_barShows < 6, "slot=%.0f shows=%.0f", g_barShown, g_barShows);
    Pad(0, 0, 0, 0, 0, 0, 0); Frames(300); steps = Wheel(); Check("let go without choosing: nothing", BarKeys(0) && !Slot() && !steps, "slot=%.0f steps=%.0f", Slot(), steps);

    /* D-pad: one press one step, empty slots skipped, no quick load, key only at the end */
    BarClear(); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(500); Pad(LB | R, 0, 0, 0, 0, 0, 0); Frames(80); int a = Slot();
    Pad(LB, 0, 0, 0, 0, 0, 0); Frames(60); Pad(LB | R, 0, 0, 0, 0, 0, 0); Frames(80); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(60); int b = Slot(), quiet = BarKeys(0);
    Check("D-pad right skips empty slots, no quick load", a == 4 && b == 7 && quiet, "%.0f then %.0f", a, b);
    Pad(0, 0, 0, 0, 0, 0, 0); Frames(300); Check("let go: key of that slot, once", BarKeys('7'), "7=%.0f F8=%.0f", g_down['7'], g_down[VK_F8]);

    BarClear(); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(500); Pad(LB | L, 0, 0, 0, 0, 0, 0); Frames(80); a = Slot();
    Pad(LB, 0, 0, 0, 0, 0, 0); Frames(60); Pad(LB | L, 0, 0, 0, 0, 0, 0); Frames(80); b = Slot();
    Check("D-pad left, and around to putting the weapon away", a == 1 && b == 10 && g_barShown == 0, "%.0f then %.0f", a, b);
    Pad(L, 0, 0, 0, 0, 0, 0); Frames(300); Pad(0, 0, 0, 0, 0, 0, 0); Frames(200);
    Check("LB released first: key 0 and no quick save", BarKeys('0'), "0=%.0f F7=%.0f", g_down['0'], g_down[VK_F7]);

    BarClear(); Pad(LB | L, 0, 0, 0, 0, 0, 0); Frames(150); a = Slot(); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("LB and D-pad left at once: bar, no quick save", a == 1 && BarKeys('1'), "slot=%.0f F7=%.0f", a, g_down[VK_F7]);

    /* stick: steps with a pause, and the view does not turn */
    BarClear(); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(500); Pad(LB, 0, 0, 0, 0, 1, 0); Run(60, 0.15); a = Slot(); double turn = acc[MXN] + acc[MXP];
    Pad(0, 0, 0, 0, 0, 1, 0); Run(60, 0.3); turn += acc[MXN] + acc[MXP];
    Check("right stick: one step, view does not turn", a == 4 && turn == 0 && BarKeys('4'), "slot=%.0f turned=%.4f", a, turn);
    Pad(0, 0, 0, 0, 0, 0, 0); Frames(60); Pad(0, 0, 0, 0, 0, 1, 0); Run(60, 0.3);
    Check("afterwards the stick turns the view again", acc[MXN] + acc[MXP] > 0, "%.4f %.0f", acc[MXN] + acc[MXP], 0); Pad(0, 0, 0, 0, 0, 0, 0); Frames(60);
    BarClear(); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(500); Pad(LB, 0, 0, 0, 0, 1, 0); Frames(700); a = Slot(); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(60); b = g_barShown;
    Check("stick held: keeps stepping", a != 2 && a != 4, "slot=%.0f shown=%.0f", a, b); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);

    /* the weapon in the hand is not on the bar; and nothing in the hand */
    g_bar[11] = 55; BarClear(); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(600); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("weapon not on the bar is kept when nothing is chosen", BarKeys(0), "0=%.0f %.0f", g_down['0'], 0);
    g_bar[11] = 0; BarClear(); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(500); Pad(LB | R, 0, 0, 0, 0, 0, 0); Frames(80); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("empty hands: right gives the first slot", BarKeys('1'), "1=%.0f %.0f", g_down['1'], 0); g_bar[11] = 12;

    /* taps: the bar shows the new weapon, but only if the weapon changes */
    for (int i = 0; i < 2; i++) {
        WORD k = i ? LB : XINPUT_GAMEPAD_RIGHT_SHOULDER; g_bar[11] = 12; Frames(1200); BarClear(); Wheel();
        Pad(k, 0, 0, 0, 0, 0, 0); Frames(80); Pad(0, 0, 0, 0, 0, 0, 0); Frames(150); int early = g_barShows; steps = Wheel();
        g_bar[11] = i ? 11 : 14; Frames(200);
        Check(i ? "tap LB: bar shows the previous weapon" : "tap RB: bar shows the next weapon", !early && steps == (i ? -1 : 1) && g_barShows == 1 && g_barShown == (i ? 1 : 4) && BarKeys(0), "slot=%.0f shows=%.0f", g_barShown, g_barShows);
    }
    g_bar[11] = 12; Frames(1200); BarClear(); Pad(XINPUT_GAMEPAD_RIGHT_SHOULDER, 0, 0, 0, 0, 0, 0); Frames(80); Pad(0, 0, 0, 0, 0, 0, 0); Frames(1200);
    Check("tap RB without a change (zoom): no bar", !g_barShows, "shows=%.0f %.0f", g_barShows, 0);
    g_bar[11] = 14; Frames(200); Check("weapon changed by something else later: no bar", !g_barShows, "shows=%.0f %.0f", g_barShows, 0); g_bar[11] = 12;

    /* a menu opens, or the player gets into a car, while the bar is open */
    BarClear(); Pad(LB, 0, 0, 0, 0, 0, 0); Frames(500); Pad(LB | R, 0, 0, 0, 0, 0, 0); Frames(80); Focus(0x65636172); Frames(100);
    a = Slot(); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300); Check("into a car with the bar open: bar gone, no key", !a && BarKeys(0), "slot=%.0f %.0f", a, 0);
    Focus(0x706c6179); Frames(100);
    Set(NULL, NULL); Frames(60);
}

/* The list in the corner: a fake list of the HUD, entries given as the numbers of their F keys. */
typedef struct { WORD key, amount, item, pad; DWORD used; } Entry;
static Entry *g_corner; static int (*g_pickIs)(void);
static void Corner(int a, int b, int c)
{
    const int k[3] = { a, b, c }; ZeroMemory(g_corner, 144);
    for (int i = 0; i < 3; i++) if (k[i]) { Entry *e = g_corner + (k[i] == 12 ? 11 : i * 2); e->key = (WORD)k[i]; e->item = (WORD)(100 + k[i]); e->used = 1; }
}
/* hold RB, then so many steps with the D-pad, let go */
static int Choose(int dir, int steps)
{
    const WORD RB = XINPUT_GAMEPAD_RIGHT_SHOULDER, d = dir > 0 ? XINPUT_GAMEPAD_DPAD_RIGHT : XINPUT_GAMEPAD_DPAD_LEFT;
    BarClear(); Pad(RB, 0, 0, 0, 0, 0, 0); Frames(500);
    for (int i = 0; i < steps; i++) { Pad(RB | d, 0, 0, 0, 0, 0, 0); Frames(70); Pad(RB, 0, 0, 0, 0, 0, 0); Frames(60); }
    const int p = g_pickIs(); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    return p;
}
static void TestActions(HMODULE px)
{
    void *(*List)(DWORD) = (void *)GetProcAddress(px, "TestList"); void (*Off)(void) = (void *)GetProcAddress(px, "TestListOff");
    int (*Wheel)(void) = (void *)GetProcAddress(px, "TestWheel"); g_pickIs = (void *)GetProcAddress(px, "TestPick");
    const WORD RB = XINPUT_GAMEPAD_RIGHT_SHOULDER, R = XINPUT_GAMEPAD_DPAD_RIGHT, L = XINPUT_GAMEPAD_DPAD_LEFT, Y = XINPUT_GAMEPAD_Y;
    Focus(0x706c6179); Loot(0, 0); Vehicle(0, 0); g_corner = List(0x200000); Corner(1, 2, 0); Frames(100); Wheel();

    BarClear(); Pad(RB, 0, 0, 0, 0, 0, 0); Frames(80); int p = g_pickIs(); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300); int w = Wheel();
    Check("list there: tap RB = next weapon, nothing chosen", w == 1 && !p && BarKeys(0), "steps=%.0f pick=%.0f", w, p);
    p = Choose(1, 0); w = Wheel(); Check("hold RB and let go: first entry (F1), no weapon change", p == 1 && !w && BarKeys(VK_F1), "pick=%.0f steps=%.0f", p, w);
    p = Choose(1, 1); Check("one to the right: second entry (F2), no quick load", p == 3 && BarKeys(VK_F2), "pick=%.0f F8=%.0f", p, g_down[VK_F8]);
    p = Choose(1, 2); Check("two to the right: around to the first", p == 1 && BarKeys(VK_F1), "pick=%.0f %.0f", p, 0);
    p = Choose(-1, 1); Check("one to the left: around to the last, no quick save", p == 3 && BarKeys(VK_F2), "pick=%.0f F7=%.0f", p, g_down[VK_F7]);
    Corner(1, 3, 12); p = Choose(1, 1); Check("loot: a single item (F3)", p == 3 && BarKeys(VK_F3), "pick=%.0f %.0f", p, 0);
    p = Choose(-1, 1); Check("loot: take all (F12)", p == 12 && BarKeys(VK_F12), "pick=%.0f %.0f", p, 0);

    Corner(1, 2, 0); BarClear(); Pad(RB, 0, 0, 0, 0, 0, 0); Frames(500); Pad(RB, 0, 0, 0, 0, 1, 0); Run(60, 0.15); p = g_pickIs(); double turn = acc[MXN] + acc[MXP];
    Pad(0, 0, 0, 0, 0, 1, 0); Run(60, 0.3); turn += acc[MXN] + acc[MXP]; Pad(0, 0, 0, 0, 0, 0, 0); Frames(200);
    Check("right stick chooses, view does not turn", p == 3 && turn == 0 && BarKeys(VK_F2), "pick=%.0f turned=%.4f", p, turn);
    BarClear(); Pad(RB, 0, 0, 0, 0, 0, 0); Frames(500); Pad(RB | XINPUT_GAMEPAD_B, 0, 0, 0, 0, 0, 0); Frames(80); p = g_pickIs(); Pad(RB, 0, 0, 0, 0, 0, 0); Frames(60); Pad(RB | R, 0, 0, 0, 0, 0, 0); Frames(80); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("B while choosing: never mind, no crouch, no quick load", !p && BarKeys(0), "pick=%.0f F8=%.0f", p, g_down[VK_F8]);
    BarClear(); Pad(RB | L, 0, 0, 0, 0, 0, 0); Frames(150); p = g_pickIs(); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("RB and D-pad left at once: opens, no quick save", p && !g_down[VK_F7], "pick=%.0f F7=%.0f", p, g_down[VK_F7]);

    /* the list changes while choosing */
    BarClear(); Pad(RB, 0, 0, 0, 0, 0, 0); Frames(500); Corner(0, 0, 0); Frames(80); p = g_pickIs(); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("list gone while choosing: no key", !p && BarKeys(0), "pick=%.0f %.0f", p, 0);
    Corner(1, 2, 0); BarClear(); Pad(RB, 0, 0, 0, 0, 0, 0); Frames(500); g_corner[0].item = 999; Frames(80); p = g_pickIs(); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("another thing under the same key: no key", !p && BarKeys(0), "pick=%.0f %.0f", p, 0);
    Corner(1, 2, 0); BarClear(); Pad(RB, 0, 0, 0, 0, 0, 0); Frames(500); memmove(g_corner + 4, g_corner, 12); g_corner[0].used = 0; Frames(80); p = g_pickIs(); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("the entry moves: it stays chosen", p == 5 && BarKeys(VK_F1), "pick=%.0f %.0f", p, 0);

    List(0); Corner(1, 2, 0); Wheel(); BarClear(); Pad(RB, 0, 0, 0, 0, 0, 0); Frames(700); p = g_pickIs(); Pad(0, 0, 0, 0, 0, 0, 0); Frames(300); w = Wheel();
    Check("list not on the screen: holding RB = next weapon", w == 1 && !p && BarKeys(0), "steps=%.0f pick=%.0f", w, p);
    List(0x200000); Corner(1, 2, 0); Focus(0x65636172); Frames(100); p = Choose(1, 1); Check("in a car with fraud and graft: same", p == 3 && BarKeys(VK_F2), "pick=%.0f %.0f", p, 0);
    Focus(0x706c6179); Frames(100); Off();

    /* fraud and graft open in the real game.dll: F2 is not the trunk then */
    int *open = *(int **)((BYTE *)GetProcAddress(GetModuleHandleA("game.dll"), "?auIsOpened@@YAHXZ") + 1);
    Vehicle(1386, 2); *open = 1; Frames(80); Press("fraud and graft at a car: holding Y is not F2", 0, Y, 700, VK_RETURN, 0);
    *open = 0; Frames(80); Press("closed: holding Y = trunk again", 0, Y, 700, VK_F2, 0);
    Vehicle(0, 0); Focus(0); Frames(60);
}

/* Stand-in for the game's aiming switch, fed with the mouse button the engine reads. */
static struct { int on, kind, walk, clicks, was; } g_aim;
static double WalkLimit(int at) { return **(double **)((BYTE *)GetModuleHandleA("game.dll") + at + 2); }
/* Runs the comparison the game does after a press, for a player who walks: 1 = it ends aiming. */
static int EndsAim(int kind)
{
    BYTE *at = (BYTE *)GetModuleHandleA("game.dll") + 0x751c2, *f = at + 5 + *(int *)(at + 1), r; static BYTE p[0x1a400];
    p[0x1a020] = (BYTE)kind;
    __asm__ volatile("push %%ebp\n mov %2, %%ebp\n call *%1\n pop %%ebp\n sete %0" : "=a"(r) : "c"(f), "d"(p) : "cc", "memory");
    return r;
}
static int Rules(void) { return WalkLimit(0x72e66) == 0.5 && WalkLimit(0x75173) == 0.5 && EndsAim(2) && !EndsAim(3) && !EndsAim(0); }
static int Lifted(void) { return WalkLimit(0x72e66) > 1e20 && WalkLimit(0x75173) > 1e20 && !EndsAim(2) && !EndsAim(3) && !EndsAim(0); }
static void AimFrames(int ms)
{
    for (double end = Now() + ms / 1000.0; Now() < end;) {
        Pump(); Poll(0.016f);
        const int b = (*(int *)(V + RVA_BTN) & 2) != 0;
        if (b && !g_aim.was) { g_aim.clicks++; g_aim.on = g_aim.on ? 0 : g_aim.walk && Rules() ? 0 : g_aim.kind; }
        if (g_aim.on && g_aim.on != 4 && g_aim.walk && Rules()) g_aim.on = 0;
        g_aim.was = b;
        g_sv[0x1a020] = (BYTE)g_aim.on; *(float *)(g_sv + 0x1a2d4) = g_aim.walk ? 5.0f : 0;
        Sleep(12);
    }
}
static void Aim(const char *n, int lt, int ms, int on, int clicks)
{
    g_aim.clicks = 0; Pad(0, lt, 0, 0, 0, 0, 0); AimFrames(ms);
    Check(n, g_aim.on == on && g_aim.clicks == clicks, "aim=%.0f clicks=%.0f", g_aim.on, g_aim.clicks);
}
static void TestAim(HMODULE px)
{
    double (*Limit)(void) = (void *)GetProcAddress(px, "TestTurnLimit"); BYTE *g = (BYTE *)GetModuleHandleA("game.dll");
    /* game.dll adds Magnify (6f, right mouse button) to the engine's actions; here it borrows the place of crouch */
    int *key = (int *)(V + 0xad358); while (key[0] && key[0] != 0x0b) key += 16;
    const int id = key[0], code = key[2]; key[0] = 0x6f; key[2] = 'M';
    Pad(0, 0, 0, 0, 0, 0, 0); g_aim.kind = 2; Focus(0x706c6179); AimFrames(1500);
    Pad(0, 255, 0, 0, 0, 0, 0); AimFrames(300); Check("Magnify on another key: a plain mouse button", g_aim.was && Limit() == 0.1, "down=%.0f limit=%.1f", g_aim.was, Limit());
    Pad(0, 0, 0, 0, 0, 0, 0); AimFrames(100); g_aim.on = 0; key[2] = -3; AimFrames(1500);
    Check("the game's turn limit looks at the mod", g && **(double **)(g + 0x6b0ee) == 0.1 && Limit() == 0.1, "%.2f %.2f", Limit(), 0.1);
    void (*Walk)(int) = (void *)GetProcAddress(px, "TestWalkAim"); BYTE *c = g + 0x751c2;
    Check("the walking rules are the game's own", c[0] == 0xe8 && c[5] == 0x90 && c[6] == 0x90 && c[7] == 0x75 && Rules(), "%.2f %.2f", WalkLimit(0x72e66), WalkLimit(0x75173));
    Walk(1); Aim("walking, hold LT: aims", 255, 1000, 2, 1 + 0 * (g_aim.walk = 1)); Check("the walking rules are lifted", Lifted(), "%g %g", WalkLimit(0x72e66), WalkLimit(0x75173));
    g_aim.walk = 0; AimFrames(300); g_aim.walk = 1; AimFrames(300); Check("stop and walk again: still aims", g_aim.on == 2 && g_aim.clicks == 1, "aim=%.0f clicks=%.0f", g_aim.on, g_aim.clicks);
    Aim("let go while walking: stops, one click", 0, 1000, 0, 1); Check("the game's own rules again", Rules() && Limit() == 0.1, "%.2f %.2f", WalkLimit(0x72e66), Limit());
    Aim("walking, hold LT once more", 255, 800, 2, 1); g_aim.on = 0; Aim("new weapon while walking: aims again", 255, 800, 2, 1); Aim("let go", 0, 800, 0, 1);
    g_aim.kind = 0; Aim("walking, a weapon that cannot aim: at most three clicks", 255, 2500, 0, 3); Aim("let go: nothing", 0, 600, 0, 0); g_aim.kind = 2;
    g_aim.walk = 0; Walk(0); AimFrames(200);
    Aim("hold LT: aims, one click", 255, 1500, 2, 1); Check("AimWhileWalking=0: the walking rules stay", Rules(), "%.2f %.2f", WalkLimit(0x72e66), WalkLimit(0x75173));
    Check("and turning does not end it", Limit() > 1e20 && **(double **)(g + 0x6b0ee) > 1e20, "%g %g", Limit(), 0);
    Aim("let go: stops, one click", 0, 1000, 0, 1); Check("normal turn limit again", Limit() == 0.1, "%.2f %.0f", Limit(), 0);
    Pad(0, 255, 0, 0, 0, 0, 0); AimFrames(20); Pad(0, 0, 0, 0, 0, 0, 0); AimFrames(1000); Check("short pull: not aiming afterwards", !g_aim.on, "aim=%.0f clicks=%.0f", g_aim.on, g_aim.clicks);
    for (int i = 0; i < 4; i++) { Pad(0, 255, 0, 0, 0, 0, 0); AimFrames(60); Pad(0, 0, 0, 0, 0, 0, 0); AimFrames(60); }
    Pad(0, 255, 0, 0, 0, 0, 0); AimFrames(1200); Check("four quick pulls, then hold: aims", g_aim.on == 2, "aim=%.0f %.0f", g_aim.on, 0); AimFrames(600); Check("and stays", g_aim.on == 2, "aim=%.0f %.0f", g_aim.on, 0);
    g_aim.on = 0; g_aim.walk = 1; Aim("walking ends it: no clicks while walking", 255, 1200, 0, 0);
    g_aim.walk = 0; Aim("standing still: aims again", 255, 800, 2, 1);
    g_aim.on = 0; g_aim.walk = 1; AimFrames(300); Aim("let go while walking: nothing", 0, 800, 0, 0);
    Aim("pull while walking: one click", 255, 1000, 0, 1); g_aim.walk = 0; Aim("then stand still: aims", 255, 800, 2, 1); Aim("let go", 0, 800, 0, 1);
    g_aim.kind = 0; Aim("a weapon that cannot aim: at most three clicks", 255, 2500, 0, 3); Aim("let go: nothing", 0, 800, 0, 0); g_aim.kind = 3;
    g_aim.on = 3; AimFrames(100); Aim("already aiming by mouse: LT keeps it", 255, 800, 3, 0); Aim("let go: stops", 0, 800, 0, 1);
    Aim("before a menu", 255, 600, 3, 1); Disable(1); AimFrames(400); Enable(1); Aim("menu with LT held: still aims", 255, 800, 3, 0);
    Disable(1); Pad(0, 0, 0, 0, 0, 0, 0); AimFrames(400); Enable(1); Aim("LT let go in a menu: stops afterwards", 0, 800, 0, 1);
    g_aim.on = 4; AimFrames(100); Aim("binoculars: LT puts them away, one click", 255, 1200, 0, 1); Aim("let go: nothing", 0, 800, 0, 0);
    Aim("aim", 255, 600, 3, 1); g_aim.on = 4; Aim("binoculars while LT is held: left alone", 255, 600, 4, 0); Aim("let go: left alone too", 0, 600, 4, 0);
    Walk(1); g_aim.on = 0; AimFrames(100); Focus(0); key[0] = id; key[2] = code; Frames(60);
    Pad(0, 255, 0, 0, 0, 0, 0); Poll(0.016f); Check("not on foot: a plain mouse button", (*(int *)(V + RVA_BTN) & 3) == 2, "bits=%.0f %.0f", *(int *)(V + RVA_BTN), 0);
    Pad(0, 0, 0, 0, 0, 0, 0); Poll(0.016f);
}

static void TestTapHold(void)
{
    const WORD BK = XINPUT_GAMEPAD_BACK;
    Focus(0x706c6179); Frames(100);
    Press("tap X = reload", 0, XINPUT_GAMEPAD_X, 80, 'R', 0);
    Press("hold X = put weapon away, no reload", 0, XINPUT_GAMEPAD_X, 700, '0', 0);
    Press("tap Back = objectives", 0, BK, 80, 'O', 0);
    Press("hold Back alone = nothing", 0, BK, 800, 0, 0);
    Press("Back+A = phone, no jump, no objectives", BK, XINPUT_GAMEPAD_A, 80, 'K', 0);
    Press("Back+B = binoculars, no crouch", BK, XINPUT_GAMEPAD_B, 80, 'B', 0);
    Press("Back+X held = ammo type, not the hold action", BK, XINPUT_GAMEPAD_X, 700, 'V', 0);
    Press("Back+Y = notepad", BK, XINPUT_GAMEPAD_Y, 80, 'L', 0);
    Press("Back+LB = 1st person", BK, XINPUT_GAMEPAD_LEFT_SHOULDER, 80, VK_F9, 0);
    Press("Back+RB = 3rd person", BK, XINPUT_GAMEPAD_RIGHT_SHOULDER, 80, VK_F10, 0);
    Press("Back+D-pad down = mini map", BK, XINPUT_GAMEPAD_DPAD_DOWN, 80, VK_TAB, 0);
    Press("Back+L3 keeps slow walk", BK, XINPUT_GAMEPAD_LEFT_THUMB, 80, VK_SHIFT, 0);

    /* Back let go first: the phone key must be released with A, and A must not jump. */
    ZeroMemory(g_down, sizeof g_down); ZeroMemory(g_up, sizeof g_up);
    Pad(BK, 0, 0, 0, 0, 0, 0); Frames(50); Pad(BK | XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0); Frames(50);
    Pad(XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0); Frames(50); int still = !g_up['K'];
    Pad(0, 0, 0, 0, 0, 0, 0); Frames(300);
    Check("Back released before A: no jump", still && g_up['K'] == 1 && !g_down[VK_SPACE] && !g_down['O'], "phone=%.0f jump=%.0f", g_down['K'], g_down[VK_SPACE]);

    for (int blind = 0; blind < 2; blind++) {
        g_real = 0; g_sv[0x1a1d5] = 0; g_show = !blind; Frames(500);
        if (blind) {        /* the number never moves: two presses to find out, then correct */
            puts("      now with a stance the mod cannot read:");
            for (int i = 0; i < 2; i++) { Pad(XINPUT_GAMEPAD_B, 0, 0, 0, 0, 0, 0); Frames(60); Pad(0, 0, 0, 0, 0, 0, 0); Frames(900); }
        } else Stance("tap B: crouch and stay down", 60, 1);
        Stance("tap B again: stand up", 60, 0);
        Stance("hold B: prone", 700, 2);
        Stance("tap B while prone: crouch", 60, 1);
        Stance("hold B while crouched: prone", 700, 2);
        Stance("hold B while prone: stand up", 700, 0);
    }
    g_show = 1; g_real = 0; g_sv[0x1a1d5] = 0; StanceKey(VK_NEXT); Frames(300); StanceKey(VK_PRIOR); Frames(100);

    /* The player crouched with the keyboard: the mod has to notice. */
    StanceKey(VK_NEXT); Frames(100);
    Stance("crouched by keyboard, tap B: stand up", 60, 0);
    static const struct { int save, ms, want; const char *n; } t[] = {
        { 1, 60, 0, "save made crouched, tap B: stand up" }, { 1, 700, 2, "save made crouched, hold B: prone" },
        { 2, 60, 1, "save made prone, tap B: crouch" }, { 2, 700, 0, "save made prone, hold B: stand up" },
        { 0, 60, 1, "save made standing, tap B: crouch" }, { 0, 700, 2, "save made standing, hold B: prone" } };
    for (int i = 0; i < 6; i++) { g_real = t[i].save; g_sv[0x1a1d5] = (BYTE)g_real; Frames(100); Stance(t[i].n, t[i].ms, t[i].want); }
    g_real = 0; g_sv[0x1a1d5] = 0; Frames(100);

    Focus(0x65636172); Frames(100);
    Press("car: A = start engine", 0, XINPUT_GAMEPAD_A, 500, 'Q', 0);
    Press("car: B = stop engine, no crouch", 0, XINPUT_GAMEPAD_B, 500, 'Z', 0);
    Press("car: X = jump key, no hold action", 0, XINPUT_GAMEPAD_X, 700, VK_SPACE, 0);
    Press("car: L3 = reload", 0, XINPUT_GAMEPAD_LEFT_THUMB, 80, 'R', 0);
    Press("car: Back+RB = 3rd person", BK, XINPUT_GAMEPAD_RIGHT_SHOULDER, 80, VK_F10, 0);
    Focus(0x6573616d); Pad(0, 0, 255, 0, 0, 0, 0); Run(60, 0.3);
    Check("SAM launcher: RT = accelerate, does not fire", acc[FWD] > 0.9 && !*(int *)(V + RVA_BTN), "%.3f %.0f", acc[FWD], *(int *)(V + RVA_BTN));
    Pad(0, 0, 0, 0, 0, 0, 0); Focus(0); Frames(60);
}

static void TestNames(void)
{
    static const struct { int code; DWORD in; const char *end; } t[] = {
        { VK_SPACE, 0, " or A" }, { 'C', 0, " or B" }, { VK_RETURN, 0, " or Y" }, { 'R', 0, " or X" },
        { 'W', 0, " or LS" }, { 'A', 0, " or LS" }, { VK_UP, 0, "" }, { -2, 0, " or RT" }, { -3, 0, " or LT" },
        { -6, 0, " or RB" }, { -7, 0, " or LB" }, { 'I', 0, " or D-pad Up" }, { 'F', 0, " or R3" },
        { VK_SHIFT, 0, " or L3" }, { 'Q', 0, "" }, { '1', 0, "" }, { '0', 0, " or hold X" }, { VK_NEXT, 0, " or hold B" }, { VK_PRIOR, 0, "" },
        { 'K', 0, " or Back+A" }, { VK_F9, 0, " or Back+LB" }, { 'O', 0, " or Back" }, { 'G', 0, "" },
        { 'Q', 0x65636172, " or A" }, { 'Z', 0x65636172, " or B" }, { VK_SPACE, 0x65636172, " or X" }, { VK_F10, 0x65636172, " or Back+RB" }, { -4, 0, "" },
        { 'W', 0x65636172, " or RT" }, { 'S', 0x65636172, " or LT" }, { 'A', 0x65636172, " or LS" },
        { -2, 0x65636172, " or RB" }, { VK_RETURN, 0x65636172, " or Y" } };
    int (*Name)(int, char *) = (void *)GetProcAddress((HMODULE)V, "?kmGetHardkeyName@@YAHHPAD@Z");
    char s[80], n[128];
    BYTE *res = (BYTE *)GetProcAddress((HMODULE)V, "?resGetString@@YAHHPAD0@Z"); DWORD old;
    VirtualProtect(res, 5, PAGE_EXECUTE_READWRITE, &old);
    res[0] = 0xe9; *(LONG *)(res + 1) = (LONG)((BYTE *)FakeText - (res + 5));
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        Focus(t[i].in); memset(s, '#', sizeof s);
        Name(t[i].code, s);
        const char *o = strstr(s, " or ");
        int ok = memchr(s, 0, 64) && s[0] && s[0] != ' ' && (t[i].end[0] ? o && !strcmp(o, t[i].end) : !o);
        snprintf(n, sizeof n, "name of %d%s: \"%s\"", t[i].code, t[i].in ? " in a car" : "", s);
        Check(n, ok, "", 0, 0);
    }
    Focus(0); memset(s, '#', sizeof s); Name(-1, s);
    Check("unbound key stays empty", !strstr(s, " or "), "%.0f", 0, 0);
    Connect(0); Sleep(60); Name(VK_SPACE, s);
    Check("no controller: plain key name", !strstr(s, " or ") && s[0], "%.0f", 0, 0);
    Connect(1); Sleep(2100);
    TestPopup();
}

static void TestMenu(void)
{
    POINT was, d, e; RECT r; GetCursorPos(&was); GetClientRect(g_wnd, &r);
    d = Travel(0, 1, 0, 200);
    Check("in game: stick does not move the cursor", !d.x && !d.y, "%.0f,%.0f", d.x, d.y);
    Disable(1); Sleep(40);              /* what the game does when a menu opens */

    d = Travel(0, 1, 0, 300);
    Check("menu: stick right moves cursor right", Near(d.x, r.bottom * 0.3, r.bottom * 0.08) && !d.y, "%.0f px (want about %.0f)", d.x, r.bottom * 0.3);
    d = Travel(0, 0, 1, 300);
    Check("menu: stick up moves cursor up", d.y < -20 && !d.x, "%.0f,%.0f", d.x, d.y);
    d = Travel(XINPUT_GAMEPAD_DPAD_DOWN, 0, 0, 300); e = Travel(XINPUT_GAMEPAD_DPAD_LEFT, 0, 0, 300);
    Check("menu: D-pad down / left", d.y > 10 && !d.x && e.x < -10 && !e.y, "down=%.0f left=%.0f", d.y, e.x);
    for (int i = 0; i < 3; i++) { d = Travel(0, 1, 0, 1500); if (d.x > 0) break; puts("      cursor went the other way (real mouse?), retrying"); }
    Check("menu: cursor stops at the window edge", d.x > 0 && d.x <= r.right / 2, "%.0f (max %.0f)", d.x, r.right / 2);

    static const struct { WORD b; int down, up, vk; const char *n; } k[] = {
        { XINPUT_GAMEPAD_A, WM_LBUTTONDOWN, WM_LBUTTONUP, 0, "menu: A = left click, no jump" },
        { XINPUT_GAMEPAD_X, WM_RBUTTONDOWN, WM_RBUTTONUP, 0, "menu: X = right click" },
        { XINPUT_GAMEPAD_B, 0, 0, VK_ESCAPE, "menu: B = Esc, no crouch" } };
    for (int i = 0; i < 3; i++) {
        Centre(); POINT c; GetCursorPos(&c);
        if (WindowFromPoint(c) != g_wnd) { printf("SKIP  %s: another window covers the test window\n", k[i].n); continue; }
        ZeroMemory(g_msg, sizeof g_msg); ZeroMemory(g_down, sizeof g_down); ZeroMemory(g_up, sizeof g_up);
        Pad(k[i].b, 0, 0, 0, 0, 0, 0); Pump(); Pad(0, 0, 0, 0, 0, 0, 0); Pump();
        int keys = 0; for (int j = 0; j < 256; j++) keys += g_down[j];
        int dn = k[i].vk ? g_down[k[i].vk] : g_msg[k[i].down - 0x200], up = k[i].vk ? g_up[k[i].vk] : g_msg[k[i].up - 0x200];
        Check(k[i].n, dn == 1 && up == 1 && keys == (k[i].vk != 0), "down=%.0f up=%.0f", dn, up);
    }
    Centre(); g_wheel = 0;
    Pad(XINPUT_GAMEPAD_LEFT_SHOULDER, 0, 0, 0, 0, 0, 0); Pump(); Pad(0, 0, 0, 0, 0, 0, 0); Pump();
    Check("menu: LB scrolls down one step", g_wheel == -WHEEL_DELTA, "%.0f (want %.0f)", g_wheel, -WHEEL_DELTA);

    /* A click closes the menu while A is still down. */
    Centre(); ZeroMemory(g_msg, sizeof g_msg); ZeroMemory(g_down, sizeof g_down);
    Pad(XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0); Pump(); Enable(1); Sleep(60); Pump();
    Check("A that closes a menu does not jump", !g_down[VK_SPACE], "space=%.0f (want %.0f)", g_down[VK_SPACE], 0);
    printf("      Windows thinks the left button is %s while the game holds the mouse\n", GetAsyncKeyState(VK_LBUTTON) & 0x8000 ? "DOWN" : "up");
    Pad(0, 0, 0, 0, 0, 0, 0); Pad(XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0); Pump();
    Check("next press of A jumps", g_down[VK_SPACE] == 1, "space=%.0f (want %.0f)", g_down[VK_SPACE], 1);
    Pad(0, 0, 0, 0, 0, 0, 0); Pump();
    Disable(1); Sleep(60); Pump();
    Check("next menu opens with the button released", !(GetAsyncKeyState(VK_LBUTTON) & 0x8000), "%.0f (want %.0f)", GetAsyncKeyState(VK_LBUTTON) & 0x8000, 0);
    ZeroMemory(g_msg, sizeof g_msg); Centre();
    Pad(XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0); Pump(); Pad(0, 0, 0, 0, 0, 0, 0); Pump();
    Check("and A clicks once there", g_msg[WM_LBUTTONDOWN - 0x200] == 1 && g_msg[WM_LBUTTONUP - 0x200] == 1, "down=%.0f up=%.0f", g_msg[WM_LBUTTONDOWN - 0x200], g_msg[WM_LBUTTONUP - 0x200]);
    Enable(1); Sleep(40);
    SetCursorPos(was.x, was.y);
}

/* A conversation: flags 0x200 = the answers are on screen, speech = somebody talks. */
static void (*Talk)(DWORD, int, int);
static void Zero(void) { Pump(); ZeroMemory(g_down, sizeof g_down); ZeroMemory(g_up, sizeof g_up); }
static int Total(void) { int n = 0; for (int i = 0; i < 256; i++) n += g_down[i]; return n; }
static void Hold(WORD b, double ly, int rt, int ms) { Pad(b, 0, rt, 0, ly, 0, 0); Sleep(ms); Pump(); Pad(0, 0, 0, 0, 0, 0, 0); Sleep(60); Run(60, 0.3); Pump(); }

static void TestTalkMode(void)
{
    Talk(0x200, 0, 0); Sleep(400); Zero();
    Hold(XINPUT_GAMEPAD_DPAD_DOWN, 0, 0, 80); Check("answers: D-pad down = one step down", g_down[VK_DOWN] == 1 && g_up[VK_DOWN] == 1 && Total() == 1, "down=%.0f all=%.0f", g_down[VK_DOWN], Total()); Zero();
    Hold(XINPUT_GAMEPAD_DPAD_UP, 0, 0, 80); Check("answers: D-pad up = one step up", g_down[VK_UP] == 1 && Total() == 1, "up=%.0f all=%.0f", g_down[VK_UP], Total()); Zero();
    Hold(0, -1, 0, 80); Check("answers: stick down = one step, no walking", g_down[VK_DOWN] == 1 && Total() == 1 && acc[BACK] == 0, "down=%.0f all=%.0f", g_down[VK_DOWN], Total()); Zero();
    Hold(0, 1, 0, 80); Check("answers: stick up = one step up", g_down[VK_UP] == 1 && Total() == 1 && acc[FWD] == 0, "up=%.0f all=%.0f", g_down[VK_UP], Total()); Zero();
    Hold(0, -1, 0, 1000); Check("answers: holding the stick repeats", g_down[VK_DOWN] >= 4 && g_down[VK_DOWN] <= 6, "steps=%.0f (want %.0f)", g_down[VK_DOWN], 5); Zero();
    Hold(XINPUT_GAMEPAD_A, 0, 0, 80); Check("answers: A = Enter once, no jump", g_down[VK_RETURN] == 1 && g_up[VK_RETURN] == 1 && Total() == 1, "enter=%.0f all=%.0f", g_down[VK_RETURN], Total()); Zero();
    Hold(XINPUT_GAMEPAD_B, 0, 0, 80); Check("answers: B = Esc, no crouch", g_down[VK_ESCAPE] == 1 && Total() == 1, "esc=%.0f all=%.0f", g_down[VK_ESCAPE], Total()); Zero();
    Pad(XINPUT_GAMEPAD_X, 0, 255, 0, 0, 0, 0); Poll(0.016f); int fire = *(int *)(V + RVA_BTN); Pump(); Pad(0, 0, 0, 0, 0, 0, 0); Pump();
    Check("answers: RT does not fire, X does nothing", !fire && !Total(), "mouse=%.0f all=%.0f", fire, Total()); Zero();

    Talk(0, 1, 0); Sleep(60);
    Hold(XINPUT_GAMEPAD_A, 0, 0, 80); Check("speech: A = Backspace (skip)", g_down[VK_BACK] == 1 && Total() == 1, "skip=%.0f all=%.0f", g_down[VK_BACK], Total()); Zero();
    Hold(XINPUT_GAMEPAD_B, 0, 0, 80); Hold(0, -1, 0, 80); Check("speech: B and stick do nothing", !Total(), "all=%.0f (want %.0f)", Total(), 0); Zero();
    Pad(0, 0, 0, 0, -1, 0, 0); Sleep(60); Talk(0x200, 1, 0); Pad(XINPUT_GAMEPAD_A, 0, 0, 0, -1, 0, 0); Sleep(600); Run(60, 0.2); Pump();
    Check("late A and held stick do not pick an answer", !g_down[VK_RETURN] && !g_down[VK_DOWN], "enter=%.0f down=%.0f", g_down[VK_RETURN], g_down[VK_DOWN]);
    Pad(0, 0, 0, 0, 0, 0, 0); Sleep(60); Zero();

    Talk(0x200, 0, 1); Sleep(60);
    Hold(XINPUT_GAMEPAD_A, 0, 0, 80); Check("main menu over a conversation: normal buttons", !g_down[VK_RETURN], "enter=%.0f (want %.0f)", g_down[VK_RETURN], 0); Zero();
    Talk(0x200, 0, 0); Sleep(400); Pad(XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0); Talk(0, 0, 0); Sleep(100); Run(60, 0.2); Pump();
    Check("A that ends the conversation does not jump", !g_down[VK_SPACE], "space=%.0f (want %.0f)", g_down[VK_SPACE], 0);
    Pad(0, 0, 0, 0, 0, 0, 0); Zero();
    Hold(XINPUT_GAMEPAD_A, 0, 0, 80); Check("afterwards A jumps again", g_down[VK_SPACE] == 1 && !g_down[VK_RETURN], "space=%.0f enter=%.0f", g_down[VK_SPACE], g_down[VK_RETURN]); Zero();
}

/* Popups with a check mark and a cross. Answers are counted where the game would get them. */
static void TestPopups(HMODULE px)
{
    void (*Is)(DWORD, int, int, int, float, float) = (void *)GetProcAddress(px, "TestPopupIs");
    int (*Got)(int) = (void *)GetProcAddress(px, "TestAnswers");
    static const struct { DWORD f; int buy, sell, up; float x, y; WORD b; int ms, yes, no, click, esc; const char *n; } k[] = {
        { 0x22, 1, 0, -1, 80, 600, XINPUT_GAMEPAD_A, 80, 1, 0, 0, 0, "trade: A accepts, no click" },
        { 0x22, 0, 2, -1, 80, 600, XINPUT_GAMEPAD_A, 80, 1, 0, 0, 0, "trade, selling: A accepts" },
        { 0x22, 1, 0, -1, 80, 600, XINPUT_GAMEPAD_B, 80, 0, 1, 0, 0, "trade: B declines, no Esc" },
        { 0x22, 1, 0, -1, 80, 600, XINPUT_GAMEPAD_A, 700, 0, 0, 1, 0, "trade: holding A = mouse button (drag)" },
        { 0x22, 1, 0, -1, 480, 375, XINPUT_GAMEPAD_A, 80, 0, 0, 1, 0, "trade: A with the cursor on the cross = click" },
        { 0x22, 1, 0, -1, 200, 20, XINPUT_GAMEPAD_A, 80, 0, 0, 1, 0, "trade: A on a tab = click" },
        { 0x22, 1, 0, -1, 445, 600, XINPUT_GAMEPAD_A, 80, 0, 0, 1, 0, "trade: A on a scroll bar = click" },
        { 0x22, 1, 0, -1, 80, 600, XINPUT_GAMEPAD_START, 80, 0, 0, 0, 1, "trade: Start stays Esc" },
        { 0x22, 0, 0, -1, 80, 600, XINPUT_GAMEPAD_A, 80, 0, 0, 1, 0, "trade without popup: A = click" },
        { 0x22, 0, 0, -1, 80, 600, XINPUT_GAMEPAD_B, 80, 0, 0, 0, 1, "trade without popup: B = Esc" },
        { 0x100002, 0, 0, 0, 80, 200, XINPUT_GAMEPAD_A, 80, 1, 0, 0, 0, "upgrade: A accepts" },
        { 0x100002, 0, 0, 1, 80, 200, XINPUT_GAMEPAD_B, 80, 0, 1, 0, 0, "upgrade: B declines" },
        { 0x100002, 0, 0, -1, 80, 200, XINPUT_GAMEPAD_A, 80, 0, 0, 1, 0, "upgrade without popup: A = click" },
        { 0x2000022, 0, 0, -1, 200, 20, XINPUT_GAMEPAD_A, 80, 1, 0, 0, 0, "how many: A accepts" },
        { 0x2000022, 1, 0, -1, 80, 600, XINPUT_GAMEPAD_B, 80, 0, 1, 0, 0, "how many: B declines" },
        { 0x4000022, 1, 0, -1, 80, 600, XINPUT_GAMEPAD_A, 80, 0, 0, 1, 0, "help window on top: A = click" } };
    Disable(1); Sleep(40);
    for (int i = 0; i < (int)(sizeof k / sizeof *k); i++) {
        Is(0, 0, 0, -1, 0, 0); Sleep(30); Is(k[i].f, k[i].buy, k[i].sell, k[i].up, k[i].x, k[i].y);
        Centre(); Sleep(320); Pump(); Got(0); Got(1); Zero(); ZeroMemory(g_msg, sizeof g_msg);
        Pad(k[i].b, 0, 0, 0, 0, 0, 0); Sleep(k[i].ms); Pump(); Pad(0, 0, 0, 0, 0, 0, 0); Sleep(80); Pump();
        const int yes = Got(1), no = Got(0), c = g_msg[1], u = g_msg[2], e = g_down[VK_ESCAPE];
        Check(k[i].n, yes == k[i].yes && no == k[i].no && c == k[i].click && u == c && e == k[i].esc, "yes/no=%.0f click/esc=%.0f", yes * 10 + no, c * 10 + e);
    }
    /* main menu: after a click the save screen is asked for a name, but not when it answered a question */
    void (*Talk)(DWORD, int, int) = (void *)GetProcAddress(px, "TestTalk"); void (*Question)(const int *) = (void *)GetProcAddress(px, "TestQuestion");
    int (*Asked)(void) = (void *)GetProcAddress(px, "TestNameAsked"); static int question;
    static const struct { int menu, q; WORD b; int want; const char *n; } sn[] = {
        { 1, 0, XINPUT_GAMEPAD_A, 1, "main menu: a click asks for a save name once" }, { 1, 1, XINPUT_GAMEPAD_A, 0, "main menu: answering a question does not" },
        { 1, 0, XINPUT_GAMEPAD_B, 0, "main menu: B does not" }, { 0, 0, XINPUT_GAMEPAD_A, 0, "inventory: a click does not" } };
    Question(&question);
    for (int i = 0; i < (int)(sizeof sn / sizeof *sn); i++) {
        Is(0x22, 0, 0, -1, 80, 600); Talk(0x22, 0, sn[i].menu); question = sn[i].q; Centre(); Sleep(320); Pump(); Asked();
        Pad(sn[i].b, 0, 0, 0, 0, 0, 0); Sleep(80); Pump(); Pad(0, 0, 0, 0, 0, 0, 0); Sleep(60); Pump(); question = 0;
        for (int t = 0; t < 10; t++) { Sleep(40); Pump(); }
        const int n = Asked(); Check(sn[i].n, n == sn[i].want, "asked=%.0f (want %.0f)", n, sn[i].want);
    }
    Talk(0, 0, 0);
    /* the number in "how many": 1 to 30 */
    volatile LONG *(*Amount)(void) = (void *)GetProcAddress(px, "TestAmount");
    static const struct { WORD b; int from, ms, low, high; const char *n; } m[] = {
        { XINPUT_GAMEPAD_DPAD_RIGHT, 5, 80, 6, 6, "how many: D-pad right = 1 more" }, { XINPUT_GAMEPAD_DPAD_LEFT, 5, 80, 4, 4, "how many: D-pad left = 1 less" },
        { XINPUT_GAMEPAD_DPAD_UP, 5, 80, 15, 15, "how many: D-pad up = 10 more" }, { XINPUT_GAMEPAD_DPAD_DOWN, 25, 80, 15, 15, "how many: D-pad down = 10 less" },
        { XINPUT_GAMEPAD_DPAD_UP, 25, 80, 30, 30, "how many: not above the highest" }, { XINPUT_GAMEPAD_DPAD_DOWN, 5, 80, 1, 1, "how many: not below the lowest" },
        { XINPUT_GAMEPAD_DPAD_RIGHT, 5, 1000, 11, 14, "how many: holding repeats" } };
    for (int i = 0; i < (int)(sizeof m / sizeof *m); i++) {
        Is(0x2000022, 0, 0, -1, 80, 600); Centre(); Sleep(60); Pump(); Amount()[0] = 1; Amount()[1] = 30; Amount()[2] = m[i].from;
        POINT s, t; GetCursorPos(&s); Pad(m[i].b, 0, 0, 0, 0, 0, 0); Sleep(m[i].ms); Pad(0, 0, 0, 0, 0, 0, 0); Sleep(40); Pump(); GetCursorPos(&t);
        Check(m[i].n, Amount()[2] >= m[i].low && Amount()[2] <= m[i].high && s.x == t.x && s.y == t.y, "amount=%.0f cursor moved=%.0f", Amount()[2], labs(t.x - s.x) + labs(t.y - s.y));
    }
    Is(0x22, 0, 0, -1, 80, 600); Pad(XINPUT_GAMEPAD_DPAD_RIGHT, 0, 0, 0, 0, 0, 0); Sleep(60); Amount()[2] = 5; Is(0x2000022, 0, 0, -1, 80, 600); Sleep(600); Pump();
    Check("how many: D-pad held from before does nothing", Amount()[2] == 5, "amount=%.0f (want %.0f)", Amount()[2], 5); Pad(0, 0, 0, 0, 0, 0, 0); Sleep(40);
    Is(0x22, 1, 0, -1, 80, 600); Centre(); Sleep(60); Amount()[2] = 5; { POINT s, t; GetCursorPos(&s); Pad(XINPUT_GAMEPAD_DPAD_RIGHT, 0, 0, 0, 0, 0, 0); Sleep(300); Pad(0, 0, 0, 0, 0, 0, 0); Pump(); GetCursorPos(&t);
    Check("trade popup: D-pad still moves the cursor", t.x > s.x + 20 && Amount()[2] == 5, "%.0f px, amount=%.0f", t.x - s.x, Amount()[2]); }
    /* the click that opens the popup, and a drag with the stick */
    Is(0x22, 0, 0, -1, 80, 600); Sleep(60); Is(0x22, 1, 0, -1, 80, 600); Sleep(40); Got(1); ZeroMemory(g_msg, sizeof g_msg);
    Pad(XINPUT_GAMEPAD_A, 0, 0, 0, 0, 0, 0); Sleep(60); Pad(0, 0, 0, 0, 0, 0, 0); Sleep(60); Pump(); int early = Got(1);
    Check("a tap right after the popup appears does nothing", !early && !g_msg[1], "yes=%.0f click=%.0f", early, g_msg[1]);
    Sleep(300); Centre(); Pump(); ZeroMemory(g_msg, sizeof g_msg); POINT a, b; GetCursorPos(&a);
    Pad(XINPUT_GAMEPAD_A, 0, 0, 1, 0, 0, 0); Sleep(80); GetCursorPos(&b); Sleep(220); Pump(); POINT d; GetCursorPos(&d);
    int down = g_msg[1], up = g_msg[2]; Pad(0, 0, 0, 0, 0, 0, 0); Sleep(60); Pump(); early = Got(1);
    Check("dragging: the cursor waits for the button", labs(b.x - a.x) < 20 && d.x - a.x > 40, "%.0f px, then %.0f", b.x - a.x, d.x - a.x);
    Check("dragging: button stays down, nothing accepted", down == 1 && !up && g_msg[2] == 1 && !early, "down=%.0f yes=%.0f", down, early);
    Is(0, 0, 0, -1, 0, 0); Enable(1); Sleep(60); Pump(); Zero();
}

/* X in the quest log is Delete, in other menus the right mouse button. */
static void TestQuestLogButton(HMODULE px)
{
    void (*Talk)(DWORD, int, int) = (void *)GetProcAddress(px, "TestTalk"); void (*Log)(int) = (void *)GetProcAddress(px, "TestQuestLog");
    static const struct { DWORD f; int menu, known; WORD b; int del, right, left; const char *n; } k[] = {
        { 0x8002, 0, 1, XINPUT_GAMEPAD_X, 1, 0, 0, "quest log: X = Delete once, no right click" },
        { 0x8002, 0, 1, XINPUT_GAMEPAD_A, 0, 0, 1, "quest log: A is still a click" },
        { 0x22, 0, 1, XINPUT_GAMEPAD_X, 0, 1, 0, "inventory: X = right click, no Delete" },
        { 0x1000002, 0, 1, XINPUT_GAMEPAD_X, 0, 1, 0, "map: X = right click, no Delete" },
        { 0x4008002, 0, 1, XINPUT_GAMEPAD_X, 0, 1, 0, "help window over the quest log: no Delete" },
        { 0x8008002, 0, 1, XINPUT_GAMEPAD_X, 0, 1, 0, "text input over the quest log: no Delete" },
        { 0x8002, 1, 1, XINPUT_GAMEPAD_X, 0, 1, 0, "main menu over the quest log: no Delete" },
        { 0x8002, 0, 0, XINPUT_GAMEPAD_X, 0, 1, 0, "unknown game version: no Delete" } };
    Disable(1); Sleep(40);
    for (int i = 0; i < (int)(sizeof k / sizeof *k); i++) {
        Talk(k[i].f, 0, k[i].menu); Log(k[i].known); Centre(); Sleep(60); Pump(); Zero(); ZeroMemory(g_msg, sizeof g_msg);
        Pad(k[i].b, 0, 0, 0, 0, 0, 0); Sleep(600); Pump(); Pad(0, 0, 0, 0, 0, 0, 0); Sleep(80); Pump();
        Check(k[i].n, g_down[VK_DELETE] == k[i].del && g_msg[4] == k[i].right && g_msg[5] == k[i].right && g_msg[1] == k[i].left, "delete=%.0f right=%.0f", g_down[VK_DELETE], g_msg[4]);
    }
    Log(0); Talk(0, 0, 0); Enable(1); Sleep(60); Pump(); Zero();
}

/* The right stick in a car: turns the view, not the wheels. The camera itself is tested in hud.c. */
static void TestCarLook(HMODULE px)
{
    void (*On)(int) = (void *)GetProcAddress(px, "TestLookOn"); void (*At)(float, float) = (void *)GetProcAddress(px, "TestLookAt");
    float (*Look)(int) = (void *)GetProcAddress(px, "TestLook"); void (*Cam)(BYTE, BYTE) = (void *)GetProcAddress((HMODULE)V, "?XCameraSet@@YAXEE@Z");
#define MOUSE (acc[MXN] + acc[MXP] + acc[MYN] + acc[MYP])
    On(0); Focus(0x65636172); Pad(0, 0, 0, 0, 0, 1, 0); Run(60, 0.3);
    Check("car, camera unknown: right stick = mouse", MOUSE > 0 && !Look(0), "mouse=%.3f view=%.2f", MOUSE, Look(0));
    On(1); Cam(1, 1);
    static const struct { double x, y; int up, sign; const char *n; } k[] = { { 1, 0, 0, 1, "car: right stick right looks right" }, { -1, 0, 0, -1, "car: right stick left looks left" },
        { 0, 1, 1, 1, "car: right stick up looks up" }, { 0, -1, 1, -1, "car: right stick down looks down" } };
    for (int i = 0; i < 4; i++) {
        Pad(0, 0, 0, 0, 0, 0, 0); Poll(0.016f); At(0, 0); Pad(0, 0, 0, 0, 0, k[i].x, k[i].y); Run(60, 0.3);
        Check(k[i].n, Look(k[i].up) * k[i].sign > 0.3 && !Look(!k[i].up) && !MOUSE, "view=%.2f mouse=%.3f", Look(k[i].up), MOUSE);
    }
    for (int i = 0; i < 2; i++) {
        Pad(0, 0, 0, 0, 0, 0, 0); Poll(0.016f); At(0, 0); Pad(0, 0, 0, 0, 0, 1, 0); double t = Now(), fps = i ? 144 : 30; float from = Look(0);
        Poll(0.016f); t = Now(); from = Look(0); while (Now() - t < 0.6) { Sleep((DWORD)(1000 / fps)); Pump(); Poll(0.016f); }
        double s = (Look(0) - from) / (Now() - t) * 57.29578; Check(i ? "car: 150 degrees per second at 144 fps" : "car: 150 degrees per second at 30 fps", Near(s, 150, 12), "%.0f (want %.0f)", s, 150);
    }
    Pad(0, 0, 0, 1, 0, 1, 0); Run(60, 0.3); Check("car: steer and look at the same time", acc[SR] > 0.3 && !MOUSE, "steer=%.3f mouse=%.3f", acc[SR], MOUSE);
    Pad(0, 0, 0, 0, 0, 0, 0); At(1, 0.2f); Run(60, 0.6); double kept = Look(0); Run(60, 2.2);
    Check("car: view waits, then returns to straight ahead", Near(kept, 1, 0.01) && !Look(0) && !Look(1), "after 0.6 s=%.2f, later=%.2f", kept, Look(0));
    At(0, 9); Poll(0.016f); double top = Look(1); At(0, -9); Poll(0.016f); Check("car: up and down are limited", Near(top, 0.35, 0.02) && Near(Look(1), -1.1, 0.05), "up=%.2f down=%.2f", top, Look(1));
    At(1, 0.2f); Cam(1, 0); Pad(0, 0, 0, 1, 0, 1, 1); Run(60, 0.3);
    Check("car, 1st person: right stick does nothing", !MOUSE && !Look(0) && !Look(1), "mouse=%.3f view=%.2f", MOUSE, Look(0));
    Check("car, 1st person: left stick still steers", acc[SR] > 0.3, "steer=%.3f%.0f", acc[SR], 0);
    Cam(1, 2); Pad(0, 0, 0, 0, 0, 1, 0); Run(60, 0.3); Check("car, alternative camera: the game looks around itself", MOUSE > 0 && !Look(0), "mouse=%.3f view=%.2f", MOUSE, Look(0)); Cam(1, 0);
    Focus(0x65746e6b); Run(60, 0.3); Check("tank: right stick still aims", MOUSE > 0 && !Look(0), "mouse=%.3f view=%.2f", MOUSE, Look(0));
    Focus(0x65636172); At(1, 0); Focus(0x706c6179); Run(60, 0.3); Check("on foot after a car: looking is normal again", MOUSE > 0 && !Look(0), "mouse=%.3f view=%.2f", MOUSE, Look(0));
    Pad(0, 0, 0, 0, 0, 0, 0); Focus(0); On(0); Poll(0.016f);
}

static void TestMapMode(HMODULE px)
{
    void (*Fixed)(int) = (void *)GetProcAddress(px, "TestMapFixed"); float (*Speed)(int) = (void *)GetProcAddress(px, "TestMapSpeed");
    POINT d; RECT r; GetClientRect(g_wnd, &r);
    Fixed(1); Disable(1); Talk(0x1000000, 0, 0); Sleep(60);
    POINT a, b; Centre(); GetCursorPos(&a); Pad(0, 0, 0, 0, 0, 1, 0); Sleep(300); float x = Speed(0); Pad(0, 0, 0, 0, 0, 0, 1); Sleep(40); float y = Speed(1); GetCursorPos(&b);
    Check("map: right stick moves the map, not the cursor", a.x == b.x && a.y == b.y && Near(x, 700, 20) && Near(y, -700, 20), "right=%.0f up=%.0f", x, y);
    Pad(0, 0, 0, 0, 0, 0, 0); Sleep(40); Check("map: stops when the stick is released", !Speed(0) && !Speed(1), "%.0f %.0f", Speed(0), Speed(1));
    d = Travel(0, 1, 0, 300);
    Check("map: left stick moves the cursor, not the map", Near(d.x, r.bottom * 0.3, r.bottom * 0.1) && !Speed(0), "%.0f px (want about %.0f)", d.x, r.bottom * 0.3);
    Talk(0x5000000, 0, 0); Sleep(60); d = Travel(0, 1, 0, 300);
    Check("help window over the map: left stick is the cursor", d.x > 20 && !Speed(0), "%.0f speed=%.0f", d.x, Speed(0));
    Talk(0, 0, 0); Enable(1); Fixed(0); Sleep(60); Pump();
}

static LONG CALLBACK Crash(EXCEPTION_POINTERS *e)
{
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    DWORD *sp = (DWORD *)e->ContextRecord->Esp;
    printf("CRASH eip=%08lx (vital base %p) addr=%08lx stack:", e->ContextRecord->Eip, (void *)V, (DWORD)e->ExceptionRecord->ExceptionInformation[1]);
    for (int i = 0; i < 24; i++) printf(" %08lx", sp[i]);
    puts("");
    Quit(9);
}

int main(int argc, char **argv)
{
    AddVectoredExceptionHandler(1, Crash);
    char ini[MAX_PATH], name[96];
    if (argc < 2 || !SetCurrentDirectoryA(argv[1])) return 2;
    setvbuf(stdout, NULL, _IONBF, 0);
    SetDllDirectoryA(argv[1]);
    timeBeginPeriod(1);
    HMODULE px = LoadLibraryA("DINPUT.dll");
    SetPad = px ? (void *)GetProcAddress(px, "TestSetPad") : NULL;
    Connect = px ? (void *)GetProcAddress(px, "TestConnect") : NULL;
    Talk = px ? (void *)GetProcAddress(px, "TestTalk") : NULL;
    RealMouse = px ? (void *)GetProcAddress(px, "TestRealMouse") : NULL;
    if (!SetPad || !RealMouse) { printf("test proxy not loaded (%lu)\n", GetLastError()); return 2; }
    V = (BYTE *)LoadLibraryA("vital.dll");
    if (!V) { printf("vital.dll not loaded (%lu)\n", GetLastError()); return 2; }
    char where[MAX_PATH]; GetModuleFileNameA(px, where, MAX_PATH); printf("proxy: %s\n", where);
    if (!LoadLibraryA("game.dll")) printf("game.dll not loaded (%lu)\n", GetLastError());
    KeyState = (void *)GetProcAddress((HMODULE)V, "?kmGetKeyState@@YAMHH@Z");
    Enable = (void *)GetProcAddress((HMODULE)V, "kmEnable");
    Disable = (void *)GetProcAddress((HMODULE)V, "kmDisable");

    WNDCLASSA wc = { 0 }; wc.lpfnWndProc = Proc; wc.lpszClassName = "bpctest"; wc.hInstance = GetModuleHandleA(NULL);
    RegisterClassA(&wc);
    g_wnd = CreateWindowA("bpctest", "Controller mod test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 640, 480, NULL, NULL, wc.hInstance, NULL);
    SetForegroundWindow(g_wnd); SetActiveWindow(g_wnd); Pump(); Sleep(200); Pump();
    /* Windows may refuse focus to a program started in the background. */
    if (GetForegroundWindow() != g_wnd) { ShowWindow(g_wnd, SW_MINIMIZE); Pump(); Sleep(200); ShowWindow(g_wnd, SW_RESTORE); SetForegroundWindow(g_wnd); }
    SetWindowTextA(g_wnd, "CLICK HERE to start the test");
    for (int i = 0; i < 200 && GetForegroundWindow() != g_wnd; i++) { Pump(); Sleep(100); }
    SetActiveWindow(g_wnd); Pump(); Sleep(200); Pump();
    int fg = GetForegroundWindow() == g_wnd;
    printf("window has focus: %s\n", fg ? "yes" : "NO");
    if (!fg) { puts("cannot test without focus"); return 3; }

    GetFullPathNameA("GAME.INI", MAX_PATH, ini, NULL);
    ((void (*)(void))(V + 0x55880))();  /* the engine's list allocator, normally set up at startup */
    /* The game itself adds its actions to the engine's 17. The tests need one: take all, on F12. */
    int *item = (int *)(V + 0xad358);
    while (item[0]) item += 16;
    item[0] = 0x9e; item[1] = (int)"TakeAll"; item[2] = VK_F12; item[3] = -1; item[4] = 0;
    Init(ini);
    Enable(2);                          /* mouse on, as during gameplay */
    Pad(0, 0, 0, 0, 0, 0, 0); Sleep(300);

    if (argc > 2 && !strcmp(argv[2], "car")) { TestOldKey(); TestCarLook(px); TestMapMode(px); printf("\n%d failure(s), car view and map only\n", g_fail); Quit(g_fail ? 1 : 0); }
    if (argc > 2 && !strcmp(argv[2], "aim")) { TestAim(px); printf("\n%d failure(s), aiming only\n", g_fail); Quit(g_fail ? 1 : 0); }
    if (argc > 2) { TestWeaponBar(px); TestCarLook(px); TestLoot(); TestVehicleMenu(); TestActions(px); TestTalkMode(); TestMapMode(px); TestPopups(px); TestQuestLogButton(px); printf("\n%d failure(s), loot, conversation and map tests only\n", g_fail); Quit(g_fail ? 1 : 0); }

    Run(60, 0.7);
    printf("      idle detail:"); for (int i = 0; i < NID; i++) printf(" %x=%.3f", ids[i], acc[i]); puts("");
    double sum = 0; for (int i = 0; i < NID; i++) sum += fabs(acc[i]);
    Check("idle pad produces nothing", sum == 0, "sum=%.4f (want %.0f)", sum, 0);

    /* Reference: what a real held key gives the engine. */
    Key('W', 1); Key('D', 1);
    Run(60, 0.7);
    double kW = acc[FWD], kD = acc[SR];
    Key('W', 0); Key('D', 0); Pump();
    printf("      keyboard reference: W=%.3f D=%.3f per second\n", kW, kD);

    static const double fpss[] = { 25, 60, 144, 300 };
    for (int i = 0; i < 4; i++) {
        Pad(0, 0, 0, 0, 1, 0, 0); Run(fpss[i], 0.6);
        snprintf(name, sizeof name, "stick forward = W key at %.0f fps", fpss[i]);
        Check(name, Near(acc[FWD], kW, 0.06) && acc[BACK] == 0, "%.3f (want %.3f)", acc[FWD], kW);
    }
    Pad(0, 0, 0, 1, 0, 0, 0); Run(60, 0.7);
    Check("stick right = D key, no turning", Near(acc[SR], kD, 0.05) && acc[SL] == 0 && acc[TR] == 0, "%.3f (want %.3f)", acc[SR], kD);
    Pad(0, 0, 0, -1, 0, 0, 0); Run(60, 0.7);
    Check("stick left = strafe left", Near(acc[SL], kD, 0.05) && acc[SR] == 0, "%.3f (want %.3f)", acc[SL], kD);
    Pad(0, 0, 0, 0, -1, 0, 0); Run(60, 0.7);
    Check("stick back = move backward", Near(acc[BACK], kW, 0.06) && acc[FWD] == 0, "%.3f (want %.3f)", acc[BACK], kW);
    Pad(0, 0, 0, 0, 0.605, 0, 0); Run(60, 0.7);
    Check("half stick = half speed", Near(acc[FWD], 0.5 * kW, 0.05), "%.3f (want %.3f)", acc[FWD], 0.5 * kW);
    Enable(4);
    Pad(0, 0, 0, 0, 1, 0, 0); Run(60, 0.7);
    Check("forward still forward with Invert Mouse", Near(acc[FWD], kW, 0.08) && acc[BACK] == 0, "%.3f (want %.3f)", acc[FWD], kW);
    Disable(4);

    double look[2];
    for (int i = 0; i < 2; i++) { Pad(0, 0, 0, 0, 0, 1, 0); Run(i ? 144 : 30, 0.6); look[i] = acc[MXN] + acc[MXP]; }
    Check("look speed equal at 30 and 144 fps", look[0] > 0 && Near(look[1] / look[0], 1, 0.06), "%.4f vs %.4f", look[0], look[1]);
    int xpos = acc[MXP] > acc[MXN];
    Pad(0, 0, 0, 0, 0, -1, 0); Run(60, 0.5);
    Check("look left is opposite of look right", (acc[MXN] > acc[MXP]) == xpos && acc[MXN] + acc[MXP] > 0, "%.4f %.4f", acc[MXN], acc[MXP]);
    Pad(0, 0, 0, 0, 0, 0, 1); Run(60, 0.5);
    Check("look up moves Y only", acc[MYN] + acc[MYP] > 0 && acc[MXN] + acc[MXP] == 0, "%.4f %.4f", acc[MYN], acc[MYP]);

    Pad(0, 0, 255, 0, 0, 0, 0); Poll(0.016f);
    Check("RT = left mouse button", (*(int *)(V + RVA_BTN) & 3) == 1, "bits=%.0f (want %.0f)", *(int *)(V + RVA_BTN), 1);
    Pad(0, 255, 0, 0, 0, 0, 0); Poll(0.016f);
    Check("LT = right mouse button", (*(int *)(V + RVA_BTN) & 3) == 2, "bits=%.0f (want %.0f)", *(int *)(V + RVA_BTN), 2);
    Pad(0, 0, 0, 0, 0, 0, 0); Poll(0.016f);
    Check("triggers release", *(int *)(V + RVA_BTN) == 0, "bits=%.0f (want %.0f)", *(int *)(V + RVA_BTN), 0);

    static const struct { WORD b; int vk; const char *n; } keys[] = {
        { XINPUT_GAMEPAD_A, VK_SPACE, "A = Space" },
        { XINPUT_GAMEPAD_Y, VK_RETURN, "Y = Enter" },
        { XINPUT_GAMEPAD_START, VK_ESCAPE, "Start = Esc" },
        { XINPUT_GAMEPAD_LEFT_THUMB, VK_SHIFT, "L3 = Shift" }, { XINPUT_GAMEPAD_RIGHT_THUMB, 'F', "R3 = F" },
        { XINPUT_GAMEPAD_DPAD_UP, 'I', "D-pad up = I" }, { XINPUT_GAMEPAD_DPAD_DOWN, 'M', "D-pad down = M" },
        { XINPUT_GAMEPAD_DPAD_LEFT, VK_F7, "D-pad left = F7" }, { XINPUT_GAMEPAD_DPAD_RIGHT, VK_F8, "D-pad right = F8" },
    };
    for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) {
        if (!RegisterHotKey(NULL, 1, 0, keys[i].vk)) { printf("SKIP  %s: another program owns this key as a global hotkey\n", keys[i].n); continue; }
        UnregisterHotKey(NULL, 1);
        ZeroMemory(g_down, sizeof g_down); ZeroMemory(g_up, sizeof g_up);
        Pad(keys[i].b, 0, 0, 0, 0, 0, 0); Pump();
        BYTE s[256]; GetKeyboardState(s);
        int held = s[keys[i].vk] >> 7;
        Pad(0, 0, 0, 0, 0, 0, 0); Pump();
        int total = 0; for (int k = 0; k < 256; k++) total += g_down[k];
        Check(keys[i].n, held && g_down[keys[i].vk] == 1 && g_up[keys[i].vk] == 1 && total == 1, "down=%.0f up=%.0f", g_down[keys[i].vk], g_up[keys[i].vk]);
    }

    TestVehicle(kW, kD);
    TestCarLook(px);
    TestTapHold(); TestAim(px);
    TestWeaponBar(px);
    TestLoot();
    TestVehicleMenu(); TestActions(px);
    TestNames();
    TestStale();
    TestOldKey();
    TestMenu();
    TestTalkMode();
    TestMapMode(px); TestPopups(px); TestQuestLogButton(px);

    Pad(XINPUT_GAMEPAD_A, 0, 255, 0, 1, 0, 0); Pump(); g_up[VK_SPACE] = 0;
    Connect(0); Sleep(60); Pump(); Run(60, 0.3);
    Check("unplugging releases everything", g_up[VK_SPACE] == 1 && acc[FWD] == 0 && !*(int *)(V + RVA_BTN), "up=%.0f fwd=%.3f", g_up[VK_SPACE], acc[FWD]);
    Connect(1); Pad(0, 0, 0, 0, 0, 0, 0); Sleep(2100);

    Pad(XINPUT_GAMEPAD_A, 0, 255, 0, 1, 0, 0); Pump(); g_up[VK_SPACE] = 0;
    HWND prev = GetWindow(g_wnd, GW_HWNDNEXT);
    while (prev && !IsWindowVisible(prev)) prev = GetWindow(prev, GW_HWNDNEXT);
    SetForegroundWindow(prev ? prev : GetDesktopWindow()); Sleep(80);
    int away = GetForegroundWindow() != g_wnd;
    Poll(0.016f);
    Check("losing focus releases Space in Windows", away && !(GetAsyncKeyState(VK_SPACE) & 0x8000), "away=%.0f %.0f", away, 0);
    Pad(0, 0, 0, 0, 0, 0, 0);
    printf("\n%d failure(s)\n", g_fail);
    Quit(g_fail ? 1 : 0);
}
