/* The map screen and the labels of the answer list. Included by dinput.c.
 *
 * Map: Xenus.exe scrolls it when the cursor is near an edge, with a fixed step every 70 ms.
 * MapStub sits in front of that check. While the controller is used it gives the game our own
 * step instead; the game then checks the edges of the map and moves it as usual. With the
 * mouse nothing changes.
 *
 * Labels: the game writes "F1", "F2".. in front of the answers. With a controller the
 * highlighted answer gets the button that chooses it, the others get nothing. */

#define HUD_MAP    0x1000000
#define HUD_POPUPS 0x1c000000           /* help window, text input, sleep: these block scrolling */

static int g_mapFixed, g_labelFixed;
static volatile LONG g_mapPad;          /* the controller was used last, not the mouse */
static BOOL g_mapWas;                   /* the map was open at the last look */
static float g_mapX, g_mapY;            /* wanted speed in map pixels per second */
static DWORD g_mapTime;                 /* when the controller thread set it */

static int MapOpen(void)
{
    return g_mapFixed && g_hudFlags && !*g_mainMenu && (*g_hudFlags & (HUD_MAP | HUD_POPUPS)) == HUD_MAP;
}

static void MapSpeed(float x, float y)
{
    EnterCriticalSection(&g_lock);
    g_mapX = x; g_mapY = y; g_mapTime = GetTickCount();
    LeaveCriticalSection(&g_lock);
}

/* Game thread, every frame the map is open. Returns 0 to let the game do its own thing. */
__attribute__((used, force_align_arg_pointer)) int __cdecl MapStep(int *step)
{
    static LARGE_INTEGER clock;
    static float fx, fy;
    LARGE_INTEGER now, f;
    QueryPerformanceCounter(&now); QueryPerformanceFrequency(&f);
    float dt = clock.QuadPart ? (float)(now.QuadPart - clock.QuadPart) / f.QuadPart : 0;
    clock = now;
    if (dt > 0.1f) dt = 0.1f;
    step[0] = step[1] = 0;
    if (!g_mapPad) return 0;
    EnterCriticalSection(&g_lock);
    float x = g_mapX, y = g_mapY;
    if (GetTickCount() - g_mapTime > 250) x = y = 0;
    LeaveCriticalSection(&g_lock);
    if (!x) fx = 0;
    if (!y) fy = 0;
    fx += x * dt; fy += y * dt;
    step[0] = (int)fx; step[1] = (int)fy;   /* keep the fraction */
    fx -= step[0]; fy -= step[1];
    *(DWORD *)0x5b59432c = 1;           /* the game only scrolls while this says "cursor at an edge" */
    *(DWORD *)0x5907aa8c = 0;           /* time of the last step: do not wait 70 ms */
    return 1;
}

/* Right after a step. The game plays a click with each one, far too often now, and would
 * change the cursor into an arrow. */
__attribute__((used)) DWORD __cdecl MapSound(void)
{
    if (!g_mapPad) return *(DWORD *)0x5907aaa8;
    *(DWORD *)0x5b59432c = 0;
    return 0;
}

/* On entry ebx, ecx, ebp and edi are 0; ebp and edi are the step. */
void MapStub(void);
__asm__(
    ".globl _MapStub\n_MapStub:\n"
    "  pushl $0\n  pushl $0\n  movl %esp, %eax\n  pushl %eax\n  call _MapStep\n  addl $4, %esp\n"
    "  popl %ecx\n  popl %edx\n  testl %eax, %eax\n  jz 1f\n"
    "  movl %ecx, %ebp\n  movl %edx, %edi\n  xorl %ecx, %ecx\n  pushl $0x59040b00\n  ret\n"
    "1: xorl %ecx, %ecx\n  flds 0x5b58bb98\n  pushl $0x59040961\n  ret\n");

static void PadName(int code, int mode, char *out, int size);
static volatile LONG g_padOn;           /* a controller is connected */

static BOOL g_padLabel;                 /* the label just written is a button name */

static int __cdecl AnswerLabel(char *out, const char *format, int number)
{
    char name[16];
    g_padLabel = FALSE;
    if (g_padOn) {
        PadName(VK_RETURN, MODE_TALK, name, sizeof name);
        if (name[0]) {
            g_padLabel = TRUE;
            return wsprintfA(out, "%s", number - 1 == *(const int *)0x5b565410 ? name : "");
        }
    }
    return wsprintfA(out, format, number);
}

/* Draws the label. The game puts F1 16 pixels left of the answer and 3 lower, in a small font.
 * A button gets the font, size and line of the answer, just in front of it. Names too wide for
 * that (Start) stay as the game draws them. Both calls go through the game's import table, so
 * HudScale keeps working. */
static int __cdecl LabelText(int id, int layer, const float *pos, const char *text, int font, int colour, int zero, const float *scale)
{
    int (__cdecl *const add)(int, int, const float *, const char *, int, int, int, const float *) = (void *)0x59059294;
    int (__cdecl *const measure)(int, const char *, int *) = (void *)0x59059330;
    static const float size[2] = { 0.73333335f, 0.73333335f };
    if (g_padLabel && text[0]) {
        const int answer = *(const int *)0x5b561114;
        int wh[2] = { 0, 0 };
        measure(answer, text, wh);
        const float w = wh[0] * size[0];
        if (w > 0 && w <= 14) {
            const float at[2] = { pos[0] + 16 - 3 - w, pos[1] - 3 };
            return add(id, layer, at, text, answer, colour, zero, size);
        }
    }
    return add(id, layer, pos, text, font, colour, zero, scale);
}

/* Writes a call (0xe8) or jump (0xe9) over code that must still be the original. */
static int Patch(BYTE *at, BYTE op, const void *to, const void *was, int size)
{
    DWORD old;
    if (memcmp(at, was, size) || !VirtualProtect(at, size, PAGE_EXECUTE_READWRITE, &old)) return 0;
    LONG rel = (LONG)((const BYTE *)to - at - 5);
    memset(at, 0x90, size);
    at[0] = op;
    memcpy(at + 1, &rel, 4);
    VirtualProtect(at, size, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, size);
    return 1;
}

/* After FindTalk, which checks that this is the known Xenus.exe. */
#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
int FixScreens(void)
{
    BYTE *x = (BYTE *)0x59000000;
    if (!g_hudFlags) return 0;
    if (!g_labelFixed && !memcmp(x + 0x2d430, "\xe8\x88\xd5\x02\x00", 5))
        g_labelFixed = Patch(x + 0x2d461, 0xe8, (const void *)LabelText, "\xe8\x2e\xbe\x02\x00", 5)
            && Patch(x + 0x2d430, 0xe8, (const void *)AnswerLabel, "\xe8\x88\xd5\x02\x00", 5);
    /* 0x5b59432c must be compared with 0 and the clock with 0x5907aa8c, as MapStep expects */
    if (!g_mapFixed && !memcmp(x + 0x40c0d, "\x39\x1d\x2c\x43\x59\x5b", 6) && !memcmp(x + 0x40c1f, "\x8b\x15\x8c\xaa\x07\x59\x83\xc2\x46", 9)
        && !memcmp(x + 0x40961, "\xd8\x1d\xc0\xca\x06\x59", 6) && !memcmp(x + 0x40b00, "\x8d\x84\x24\xcc\x00\x00\x00", 7)
        && Patch(x + 0x40c88, 0xe8, (const void *)MapSound, "\xa1\xa8\xaa\x07\x59", 5))
        g_mapFixed = Patch(x + 0x4095b, 0xe9, (const void *)MapStub, "\xd9\x05\x98\xbb\x58\x5b", 6);
    return g_labelFixed | g_mapFixed << 1;
}

/* Controller thread. Decides who moves the map: the last one that did something. */
static void MapInput(float lx, float ly, float speed, BOOL cursor, BOOL first)
{
    static POINT was;
    POINT p;
    GetCursorPos(&p);
    if (first || lx || ly || cursor) InterlockedExchange(&g_mapPad, 1);
    else if (p.x != was.x || p.y != was.y) InterlockedExchange(&g_mapPad, 0);
    was = p;
    MapSpeed(lx * speed, -ly * speed);
}

#ifdef BPC_TEST
__declspec(dllexport) void TestMap(float x, float y, int pad) { MapSpeed(x, y); g_mapPad = pad; }
__declspec(dllexport) void TestPadOn(int on) { if (on) LoadConfig(); g_padOn = on; }
__declspec(dllexport) void TestMapFixed(int on) { g_mapFixed = on; }
__declspec(dllexport) float TestMapSpeed(int y) { return y ? g_mapY : g_mapX; }
#endif
