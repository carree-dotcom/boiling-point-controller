/* A name for a new save. Included by dinput.c, after popup.c.
 *
 * The save screen only saves when the chosen place has a name, and that takes a keyboard. After
 * a click with the controller on an empty place, the mod gives the letters of "SAVE 4" to the
 * game's own function for key messages, so they can be changed or removed with a keyboard as
 * usual. The game adds the date itself. Nothing is saved until the player chooses Save.
 *
 * The menus are an array of pages in Xenus.exe, each with 50 controls. The save screen has one
 * of the kind MAPBOX. The first three places are for quick saves and take no name. */

#define PAGE_SIZE    0x19ecf0
#define CONTROL_SIZE 0x84bc

static BOOL g_saveNames;                /* the code is as expected */
static const volatile int *g_question;  /* not 0 = "Are you sure?" and the like are on top */
static volatile float g_clickX, g_clickY;

#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
int FindSaveName(void)
{
    static const struct { DWORD at; const char *code; int n; } kCode[] = {
        { 0x57b30, "\x8b\x44\x24\x08\x3d\x00\x02\x00", 8 }, { 0x526e1, "\xa1\xa8\x39\xde\x59", 5 },
        { 0x526ec, "\x8b\xa8\x9c\x26\xf8\x59", 6 }, { 0x5292a, "\x8d\xb0\xe4\x39\xde\x59", 6 },
        { 0x5296f, "\x83\xfd\x02", 3 }, { 0x52978, "\x8a\x0d\x2a\x39\xde\x59", 6 },
        { 0x52986, "\x8a\x0d\xd0\x41\x59\x5b", 6 }, { 0x529aa, "\x8d\x94\x2a\x7c\x3e\xde\x59", 7 },
    };
    const BYTE *x = (const BYTE *)0x59000000;
    if (!g_hudFlags) return 0;          /* FindTalk checks that this is the known Xenus.exe */
    for (int i = 0; i < (int)(sizeof kCode / sizeof *kCode); i++)
        if (memcmp(x + kCode[i].at, kCode[i].code, kCode[i].n)) return 0;
    g_question = (const volatile int *)0x5b5947d8;
    g_saveNames = TRUE;
    return 1;
}

/* Controller thread, for the left button in menus. A click that answers a question does not
 * count: a save that was just deleted must not seem to come back. */
static void SaveClick(BOOL down, DWORD now)
{
    static BOOL was, counts;
    static DWORD at;
    if (down && !was) counts = g_mainMenu && *g_mainMenu && !(g_question && *g_question);
    if (!down && was && counts) {
        if (g_pop.cursor) { g_clickX = g_pop.cursor[0]; g_clickY = g_pop.cursor[1]; }
        at = now + 200;                 /* the game has selected the place by then */
    }
    was = down;
    if (at && (LONG)(now - at) >= 0) { at = 0; SendAnswer(ANSWER_NAME, 0); }
}

/* Game thread. */
#ifdef BPC_TEST
static volatile LONG g_nameAsked;
__declspec(dllexport) int TestNameAsked(void) { return InterlockedExchange(&g_nameAsked, 0); }
__declspec(dllexport) void TestQuestion(const int *q) { g_question = q; }
__declspec(dllexport) void TestClickAt(float x, float y) { g_clickX = x; g_clickY = y; }
__declspec(dllexport)
#endif
void FillSaveName(HWND w)
{
#ifdef BPC_TEST
    g_nameAsked++;
#endif
    if (!g_saveNames || !*g_mainMenu) return;
    /* a question on top, a screen that is closing, not in a game, the player is dead */
    if (*g_question || *(const volatile BYTE *)0x59de3988) return;
    if (!*(const volatile BYTE *)0x59de392a || *(const volatile BYTE *)0x5b5941d0) return;
    const int page = *(const volatile int *)0x59de39a8;
    if (page < 0 || page > 13) return;
    const BYTE *p = (const BYTE *)0x59de39b0 + page * PAGE_SIZE;
    const int place = *(const volatile int *)(const void *)(p + 0x59f8269c - 0x59de39b0);
    if (place < 3 || place > 15) return;
    for (int i = 0; i < 50; i++) {
        const BYTE *control = p + 0x34 + i * CONTROL_SIZE;
        if (memcmp(control, "MAPBOX", 7)) continue;
        const float *box = (const float *)(const void *)(control + 0x424);     /* x, y, width, height */
        if (g_clickX < box[0] || g_clickX > box[0] + box[2] || g_clickY < box[1] || g_clickY > box[1] + box[3]) return;
        const volatile char *name = (const volatile char *)control + 0x498 + place * 0x200;
        if (*name) return;
        int (__cdecl *const message)(HWND, UINT, WPARAM, LPARAM) = (void *)0x59057b30;
        char text[16];
        wsprintfA(text, "SAVE %d", place + 1);
        for (const char *s = text; *s; s++) message(w, WM_KEYDOWN, (BYTE)*s, 1);
        Log("save name for place %d: %s", place + 1, *name ? text : "not accepted");
        return;
    }
}
