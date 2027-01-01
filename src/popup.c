/* The popups with a green check mark and a red cross. Included by dinput.c.
 *
 * Trading and containers ("Confirm?") and "how many" take Enter and Esc as window messages, the
 * popup of the upgrade screen only takes clicks. The answer goes straight to the function of
 * Xenus.exe that handles window messages, not through the keyboard: game.dll also acts on Esc.
 * That has to happen on the game's own thread, so a message hook delivers it.
 *
 * The number in "how many" is drawn every frame from one variable, next to the lowest and
 * highest amount the game allows. The D-pad changes that variable, on the game's thread too. */

enum { POP_NONE, POP_TRADE, POP_UPGRADE, POP_AMOUNT };
#define HUD_TRADE   0x20
#define HUD_UPGRADE 0x100000
#define HUD_AMOUNT  0x2000000
#define HUD_COVERS  0x1c000000          /* help window, text input, sleep */
#define WM_ANSWER   (WM_APP + 0x2b7)
#define ANSWER_AMOUNT 2                 /* wParam: 0 = decline, 1 = accept, 2 = change the amount by lParam */
#define ANSWER_NAME   3                 /* give an empty place on the save screen a name */

static struct {
    const volatile LONG *toBuy, *toSell;    /* number of moved stacks */
    const volatile LONG *upgrade;           /* -1 = nothing to confirm */
    const volatile float *cursor;           /* in HUD pixels */
    const BYTE *const volatile *screen;     /* height at +0x2c */
    volatile LONG *amount;                  /* lowest, highest, now */
} g_pop;

#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
int FindPopup(void)
{
    static const struct { DWORD at; const char *code; int n; } kCode[] = {
        { 0x57b30, "\x8b\x44\x24\x08\x3d\x00\x02\x00", 8 },
        { 0x52ede, "\xa0\x04\x11\x56\x5b\xa8\x20", 7 }, { 0x52ee7, "\x8b\x0d\x30\x45\x57\x5b", 6 },
        { 0x52ef1, "\x8b\x0d\x58\x36\x58\x5b", 6 }, { 0x537a4, "\xa9\x00\x00\x00\x02", 5 },
        { 0x53e99, "\xa1\x04\x37\x58\x5b", 5 }, { 0x53ea8, "\x8b\x15\xdc\xc9\x58\x5b", 6 },
        { 0x53ebd, "\x8b\x0d\xe0\xc9\x58\x5b", 6 }, { 0x53f01, "\x05\xe2\x03\x00\x00", 5 },
        { 0x4bf20, "\x8b\x0d\x10\x44\x59\x5b\x3b\x0d\x08\x44\x59\x5b", 12 }, { 0x4bf32, "\x3b\x0d\x0c\x44\x59\x5b", 6 },
    };
    const BYTE *x = (const BYTE *)0x59000000;
    if (!g_hudFlags) return 0;          /* FindTalk checks that this is the known Xenus.exe */
    for (int i = 0; i < (int)(sizeof kCode / sizeof *kCode); i++)
        if (memcmp(x + kCode[i].at, kCode[i].code, kCode[i].n)) return 0;
    g_pop.toBuy   = (const volatile LONG *)0x5b583658;
    g_pop.toSell  = (const volatile LONG *)0x5b574530;
    g_pop.upgrade = (const volatile LONG *)0x5b583704;
    g_pop.cursor  = (const volatile float *)0x5b58bb98;
    g_pop.screen  = (const BYTE *const volatile *)0x5b5d6474;
    g_pop.amount  = (volatile LONG *)0x5b594408;
    return 1;
}

static int PopupState(void)
{
    if (!g_pop.toBuy || !g_hudFlags || *g_mainMenu) return POP_NONE;
    const DWORD f = *g_hudFlags;
    if (f & (HUD_COVERS | HUD_ANSWERS)) return POP_NONE;
    if (f & HUD_AMOUNT) return POP_AMOUNT;
    if ((f & HUD_TRADE) && (*g_pop.toBuy > 0 || *g_pop.toSell > 0)) return POP_TRADE;
    if ((f & HUD_UPGRADE) && *g_pop.upgrade >= 0) return POP_UPGRADE;
    return POP_NONE;
}

static int ScreenHeight(void)
{
    const BYTE *s = *g_pop.screen;
    return s ? *(const int *)(const void *)(s + 0x2c) : 0;
}

/* The cursor is on something you can click: the popup itself (A on the cross must not accept),
 * and unless a window blocks them the tabs and the two scroll bars. */
static BOOL OnControl(int state)
{
    const float x = g_pop.cursor[0], y = g_pop.cursor[1];
    const int mid = ScreenHeight() / 2;
    if (y >= mid - 3 && y <= mid + 38 && x >= 150 && x <= 800) return TRUE;
    if (state == POP_AMOUNT) return FALSE;
    return y < 36 || (x >= 434 && x <= 456) || (x >= 670 && x <= 692);
}

/* Game thread. */
#ifdef BPC_TEST
static int g_answers[2];
__declspec(dllexport)
#else
static
#endif
void Answer(HWND w, int yes)
{
    const int state = PopupState();     /* it can be gone by now */
#ifdef BPC_TEST
    if (state) g_answers[!!yes]++;
    if (g_pop.cursor != (const volatile float *)0x5b58bb98) return;
#endif
    int (__cdecl *const message)(HWND, UINT, WPARAM, LPARAM) = (void *)0x59057b30;
    if (state == POP_TRADE || state == POP_AMOUNT) message(w, WM_KEYDOWN, yes ? VK_RETURN : VK_ESCAPE, 1);
    if (state != POP_UPGRADE) return;
    /* The same sum as the game: the place depends on the width of the text. */
    int (__cdecl *const measure)(int, const char *, int *) = (void *)0x59059330;
    const char *word = *(const char *const *)(*g_pop.upgrade ? 0x5b58c9dc : 0x5b58c9e0);
    char text[64];
    int wh[2] = { 0, 0 };
    if (!word || lstrlenA(word) > 60) return;
    wsprintfA(text, "%s?", word);
    measure(*(const int *)0x5b561114, text, wh);
    const int x = ((int)(wh[0] * 0.73333335f) + 0x3e2) / 2 - (yes ? 0xad : 0x57) + 0x27, y = ScreenHeight() / 2 + 2 + 0xf;
    const int wasX = (int)g_pop.cursor[0], wasY = (int)g_pop.cursor[1];
    message(w, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    message(w, WM_LBUTTONUP, 0, MAKELPARAM(wasX, wasY));    /* and the cursor is back where it was */
}

/* Game thread. */
#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
void ChangeAmount(int by)
{
    if (PopupState() != POP_AMOUNT) return;
    const LONG low = g_pop.amount[0], high = g_pop.amount[1];
    LONG n = g_pop.amount[2] + by;
    if (n > high) n = high;
    if (n < low) n = low;
    g_pop.amount[2] = n;
}

void FillSaveName(HWND w);              /* savename.c */

static LRESULT CALLBACK AnswerHook(int code, WPARAM removed, LPARAM lp)
{
    MSG *m = (MSG *)lp;
    if (code == HC_ACTION && removed == PM_REMOVE && m->message == WM_ANSWER) {
        const int what = (int)m->wParam, by = (int)m->lParam;
        m->message = WM_NULL;
        if (what == ANSWER_NAME) FillSaveName(m->hwnd);
        else if (what == ANSWER_AMOUNT) ChangeAmount(by);
        else Answer(m->hwnd, what);
    }
    return CallNextHookEx(NULL, code, removed, lp);
}

/* Controller thread. */
static void SendAnswer(int what, int by)
{
    static DWORD hooked;
    HWND w = GetForegroundWindow();
    DWORD pid = 0, thread = w ? GetWindowThreadProcessId(w, &pid) : 0;
    if (!thread || pid != GetCurrentProcessId()) return;
    if (hooked != thread) {
        if (!SetWindowsHookExA(WH_GETMESSAGE, AnswerHook, NULL, thread)) { Log("popup: no hook (%lu)", GetLastError()); return; }
        hooked = thread;
    }
    if (what < ANSWER_AMOUNT) Log("popup %d: %s", PopupState(), what ? "accept" : "decline");
    PostMessageA(w, WM_ANSWER, what, by);
}

/* D-pad left and right change the amount by 1, up and down by 10, repeating while held. A
 * direction that was already down when the window appeared does nothing until released. */
static void AmountInput(WORD buttons, BOOL first, DWORD now)
{
    static int was;
    static BOOL wait;
    static DWORD next;
    const int by = buttons & XINPUT_GAMEPAD_DPAD_RIGHT ? 1 : buttons & XINPUT_GAMEPAD_DPAD_LEFT ? -1
                 : buttons & XINPUT_GAMEPAD_DPAD_UP ? 10 : buttons & XINPUT_GAMEPAD_DPAD_DOWN ? -10 : 0;
    if (first) wait = TRUE;
    if (!by) wait = FALSE;
    if (!by || wait) { was = 0; return; }
    if (by == was && (LONG)(now - next) < 0) return;
    next = now + (by == was ? 80 : 400);
    was = by;
    SendAnswer(ANSWER_AMOUNT, by);
}

#ifdef BPC_TEST
__declspec(dllexport) void TestPopupIs(DWORD flags, int buy, int sell, int upgrade, float x, float y)
{
    static LONG n[3], amount[3]; static float at[2]; static BYTE screen[0x30]; static const BYTE *p = screen;
    n[0] = buy; n[1] = sell; n[2] = upgrade; at[0] = x; at[1] = y; *(int *)(void *)(screen + 0x2c) = 720;
    g_pop.toBuy = &n[0]; g_pop.toSell = &n[1]; g_pop.upgrade = &n[2]; g_pop.cursor = at; g_pop.screen = &p; g_pop.amount = amount;
    TestTalk(flags, 0, 0);
}
__declspec(dllexport) volatile LONG *TestAmount(void) { return g_pop.amount; }
__declspec(dllexport) int TestAnswers(int yes) { int n = g_answers[yes]; g_answers[yes] = 0; return n; }
#endif
