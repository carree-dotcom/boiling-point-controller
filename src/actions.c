/* Choosing from the list in the bottom right corner. Included by dinput.c, after weapons.c.
 *
 * Whatever you can do with the thing in front of you is in that list: what is in a container or
 * on a body, what you can do with a vehicle, and fraud and graft with someone who does not trust
 * you. game.dll sends all of them to the HUD in the same form, and every entry has the number of
 * its function key. While a button with ACTIONS is down, the right stick or D-pad chooses an
 * entry, and letting go presses its key.
 *
 * The HUD draws the list in one function: for each entry a few texts, and then all boxes at once
 * with an array of colours. Those calls are redirected so that the chosen entry stands out.
 *
 * F1, F2 and so on mean nothing with a controller, so with ButtonPrompts=1 they make place for
 * one "Hold RB" above the list. The F is a text. The number is part of the picture of the box,
 * on a small tab; a piece of the same frame without a tab is drawn there instead. */

typedef struct { WORD key, amount, item, pad; DWORD used; } Entry;
#define LIST_SIZE 12
#define HUD_LIST  0x200000
#define ID_F1     0x93                  /* the game's actions for F1 to F12 */
static const volatile Entry *g_list;    /* in Xenus.exe */
static volatile LONG g_keyF[LIST_SIZE] = { VK_F1, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, VK_F9, VK_F10, VK_F11, VK_F12 };
static volatile LONG g_pick;            /* chosen place on the list + 1, 0 = none. Also read on the game thread */
static DWORD g_boxColor[LIST_SIZE + 4];

#define CHOSEN 0xff60ff60               /* the same whether red or blue comes first */
#define DIMMED 0xff707070

static char g_listLabel[32];            /* game thread: "Hold RB", empty = the F keys stay */
#define TEXT_NAME 0x868                 /* numbers of the texts for the first place */
#define TEXT_F    0x898
#define TEXT_TEN  0x8a4                 /* the 1, 2 or 3 of F10 to F12 */

/* The button that chooses from the list, if texts must show buttons. */
static void ListLabel(void)
{
    const char *name = NULL;
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < B_COUNT && !name && g_cfg.enabled && g_cfg.prompts; i++) if (g_cfg.hold[i].type == ACT_LIST) name = kButtons[i].name;
    LeaveCriticalSection(&g_lock);
    g_listLabel[0] = 0;
    if (name) wsprintfA(g_listLabel, "Hold %.16s", name);
}

static BOOL OnList(int i)
{
    return g_list && i >= 0 && i < LIST_SIZE && (*g_hudFlags & HUD_LIST) && g_list[i].used && g_list[i].key >= 1 && g_list[i].key <= LIST_SIZE;
}

/* Game thread, instead of the game's calls of HUD_AddObject_Text. Each kind of text has 12
 * numbers, one for each place. The name is always drawn, and before the boxes. */
static void __cdecl ListText(int id, int layer, const float *at, const char *text, int font, DWORD color, int flags, const float *scale)
{
    void (__cdecl *const real)(int, int, const float *, const char *, int, DWORD, int, const float *) = (void *)0x59059294;
    const int place = (id - TEXT_NAME) % LIST_SIZE;
    const LONG pick = g_pick;
    int box = 0;
    for (int i = 0; i < place; i++) if (g_list[i].used) box++;
    if (id < TEXT_NAME + LIST_SIZE) {
        if (!box) for (int i = 0; i < LIST_SIZE + 4; i++) g_boxColor[i] = ~0u;
        if (!box) ListLabel();
        if (pick && pick != place + 1) g_boxColor[box] = DIMMED;
    }
    if (g_listLabel[0] && id >= TEXT_TEN) return;
    if (g_listLabel[0] && id >= TEXT_F) {
        const BYTE *screen = *(const BYTE *const *)0x5b5d6474;
        const float corner[2] = { *(const int *)(const void *)(screen + 0x28) - 6.0f, *(const int *)(const void *)(screen + 0x2c) - 74.0f };
        if (!box) real(id, layer, corner, g_listLabel, font, color, 0x22, scale);    /* 0x22: ends at that point */
        return;
    }
    real(id, layer, at, text, font, !pick ? color : pick == place + 1 ? CHOSEN : DIMMED, flags, scale);
}

/* Game thread, instead of the game's call of HUD_AddObject_Quads, which takes up to 200. Of each
 * box (54 x 65) the part with the tab is replaced by what is left of it. The last one is the end
 * of the frame on the left, without a number. */
static void __cdecl ListBoxes(int id, int layer, int n, const float *pos, const float *off, const float *size,
                              const float *uv, const float *uvSize, const WORD *mat, const DWORD *color)
{
    void (__cdecl *const real)(int, int, int, const float *, const float *, const float *, const float *, const float *, const WORD *, const DWORD *) = (void *)0x5905929a;
    static const float kPiece[4][5] = {     /* x, y, width, height, x in the picture */
        { 0, 0, 54, 52, 0 }, { 0, 52, 34, 13, 0 }, { 34, 52, 18.5f, 13, 8 }, { 52.5f, 52, 1.5f, 13, 52.5f } };
    enum { MOST = LIST_SIZE * 4 + 1 };
    static float p[MOST * 2], o[MOST * 2], s[MOST * 2], u[MOST * 2], us[MOST * 2];
    static WORD m[MOST];
    static DWORD c[MOST];
    if (!g_listLabel[0] || n < 1 || n > LIST_SIZE + 1) { real(id, layer, n, pos, off, size, uv, uvSize, mat, color); return; }
    int k = 0;
    for (int i = 0; i < n; i++)
        for (int j = 0; j < (i < n - 1 ? 4 : 1); j++, k++) {
            const float *q = kPiece[j];
            const BOOL box = i < n - 1;
            p[k * 2] = pos[i * 2]; p[k * 2 + 1] = pos[i * 2 + 1];
            o[k * 2] = off[i * 2] + (box ? q[0] : 0); o[k * 2 + 1] = off[i * 2 + 1] + (box ? q[1] : 0);
            s[k * 2] = box ? q[2] : size[i * 2]; s[k * 2 + 1] = box ? q[3] : size[i * 2 + 1];
            u[k * 2] = uv[i * 2] + (box ? q[4] / 512 : 0); u[k * 2 + 1] = uv[i * 2 + 1] + (box ? q[1] / 512 : 0);
            us[k * 2] = box ? q[2] / 512 : uvSize[i * 2]; us[k * 2 + 1] = box ? q[3] / 512 : uvSize[i * 2 + 1];
            m[k] = mat[i]; c[k] = color[i];
        }
    real(id, layer, k, p, o, s, u, us, m, c);
}

/* After FindTalk, which checks that this is the known Xenus.exe. */
#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
int FindList(void)
{
    static const struct { DWORD at; const char *was; } kText[] = {
        { 0x3ab5f, "\xe8\x30\xe7\x01\x00" }, { 0x3aba8, "\xe8\xe7\xe6\x01\x00" }, { 0x3ac23, "\xe8\x6c\xe6\x01\x00" },
        { 0x3ac86, "\xe8\x09\xe6\x01\x00" }, { 0x3ace9, "\xe8\xa6\xe5\x01\x00" } };
    BYTE *x = (BYTE *)0x59000000, *push = x + 0x3ad4e;
    const int n = sizeof kText / sizeof *kText;
    if (!g_hudFlags) return 0;
    if (g_list) return 1;
    if (memcmp(x + 0x566fa, "\xb9\x24\x00\x00\x00\xbf\xe4\x45\x56\x5b\xf3\xa5", 12) || memcmp(x + 0x56719, "\x81\xca\x00\x00\x20\x00", 6)
        || memcmp(x + 0x3a8a0, "\xbd\xe8\x45\x56\x5b", 5) || memcmp(push, "\x68\xb0\x93\x07\x59", 5) || memcmp(x + 0x3add2, "\xe8\xc3\xe4\x01\x00", 5)) return 0;
    for (int i = 0; i < n; i++) if (memcmp(x + kText[i].at, kText[i].was, 5)) return 0;
    for (int i = 0; i < LIST_SIZE + 4; i++) g_boxColor[i] = ~0u;
    g_list = (const volatile Entry *)0x5b5645e4;
    int ok = 1;
    for (int i = 0; i < n; i++) ok &= Patch(x + kText[i].at, 0xe8, (const void *)ListText, kText[i].was, 5);
    /* push colours: Patch makes the address relative, so it gets one that comes out right */
    ok &= Patch(push, 0x68, (const void *)((ULONG_PTR)g_boxColor + (ULONG_PTR)push + 5), "\x68\xb0\x93\x07\x59", 5);
    ok &= Patch(x + 0x3add2, 0xe8, (const void *)ListBoxes, "\xe8\xc3\xe4\x01\x00", 5);
    if (!ok) Log("the corner list does not show what is chosen");
    return 1;
}

/* The rest: controller thread. */
static BOOL g_listHeld;                 /* the button is down: the D-pad belongs to the list */
static BOOL g_listOpen;
static Entry g_wish;                    /* what was chosen, so that it is never another entry that gets the key */

static BOOL ListReady(void)
{
    for (int i = 0; i < LIST_SIZE; i++) if (OnList(i)) return TRUE;
    return FALSE;
}

static void ListCancel(void) { g_listHeld = g_listOpen = FALSE; InterlockedExchange(&g_pick, 0); }

static void ListChoose(int i) { g_wish.key = g_list[i].key; g_wish.item = g_list[i].item; InterlockedExchange(&g_pick, i + 1); }

static void ListOpen(void)
{
    g_listOpen = TRUE;
    g_wish.key = 0;
    for (int i = 0; i < LIST_SIZE; i++) if (OnList(i)) { ListChoose(i); return; }
}

/* The list can change or go away while you choose. */
static void ListFollow(void)
{
    int at = 0;
    for (int i = 0; i < LIST_SIZE && !at && g_wish.key; i++)
        if (OnList(i) && g_list[i].key == g_wish.key && g_list[i].item == g_wish.item) at = i + 1;
    if (at != g_pick) InterlockedExchange(&g_pick, at);
}

static void ListMove(float rx, WORD buttons, DWORD now)
{
    const int dir = BarDir(rx, buttons, now);
    ListFollow();
    if (!dir) return;
    int i = g_pick ? g_pick - 1 : dir > 0 ? LIST_SIZE - 1 : 0;
    for (int n = 0; n < LIST_SIZE; n++) {
        i = (i + dir + LIST_SIZE) % LIST_SIZE;
        if (OnList(i)) { ListChoose(i); return; }
    }
}

/* The key for the chosen entry, 0 = none. */
static int ListClose(void)
{
    int key = 0;
    if (g_listOpen) ListFollow();
    if (g_listOpen && g_pick) {
        key = g_keyF[g_wish.key - 1];
        Log("list in the corner: entry F%d, item %d, key %d", g_wish.key, g_wish.item, key);
    }
    ListCancel();
    return key;
}

#ifdef BPC_TEST
static Entry g_testList[LIST_SIZE];
__declspec(dllexport) void *TestList(DWORD flags) { TestTalk(flags, 0, 0); g_list = g_testList; return g_testList; }
__declspec(dllexport) void TestListOff(void) { g_list = NULL; TestTalk(0, 0, 0); }
__declspec(dllexport) int TestPick(void) { return g_pick; }
__declspec(dllexport) void TestSetPick(int n) { g_pick = n; }
__declspec(dllexport) void TestPrompts(int on) { g_cfg.enabled = 1; g_cfg.prompts = on; ZeroMemory(g_cfg.hold, sizeof g_cfg.hold); g_cfg.hold[B_RB].type = ACT_LIST; }
#endif
