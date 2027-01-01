/* Choosing from the list in the bottom right corner. Included by dinput.c, after weapons.c.
 *
 * Whatever you can do with the thing in front of you is in that list: what is in a container or
 * on a body, what you can do with a vehicle, and fraud and graft with someone who does not trust
 * you. game.dll sends all of them to the HUD in the same form, and every entry has the number of
 * its function key. While a button with ACTIONS is down, the right stick or D-pad chooses an
 * entry, and letting go presses its key.
 *
 * The HUD draws the list in one function: for each entry a few texts, and then all boxes at once
 * with an array of colours. Those calls are redirected so that the chosen entry stands out. */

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

static BOOL OnList(int i)
{
    return g_list && i >= 0 && i < LIST_SIZE && (*g_hudFlags & HUD_LIST) && g_list[i].used && g_list[i].key >= 1 && g_list[i].key <= LIST_SIZE;
}

/* Game thread, instead of the game's calls of HUD_AddObject_Text. Each kind of text has 12
 * numbers, one for each place. The name is always drawn, and before the boxes. */
static void __cdecl ListText(int id, int layer, const float *at, const char *text, int font, DWORD color, int flags, const float *scale)
{
    void (__cdecl *const real)(int, int, const float *, const char *, int, DWORD, int, const float *) = (void *)0x59059294;
    const int place = (id - 0x868) % LIST_SIZE;
    const LONG pick = g_pick;
    if (id < 0x868 + LIST_SIZE) {
        int box = 0;
        for (int i = 0; i < place; i++) if (g_list[i].used) box++;
        if (!box) for (int i = 0; i < LIST_SIZE + 4; i++) g_boxColor[i] = ~0u;
        if (pick && pick != place + 1) g_boxColor[box] = DIMMED;
    }
    real(id, layer, at, text, font, !pick ? color : pick == place + 1 ? CHOSEN : DIMMED, flags, scale);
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
        || memcmp(x + 0x3a8a0, "\xbd\xe8\x45\x56\x5b", 5) || memcmp(push, "\x68\xb0\x93\x07\x59", 5)) return 0;
    for (int i = 0; i < n; i++) if (memcmp(x + kText[i].at, kText[i].was, 5)) return 0;
    for (int i = 0; i < LIST_SIZE + 4; i++) g_boxColor[i] = ~0u;
    g_list = (const volatile Entry *)0x5b5645e4;
    int ok = 1;
    for (int i = 0; i < n; i++) ok &= Patch(x + kText[i].at, 0xe8, (const void *)ListText, kText[i].was, 5);
    /* push colours: Patch makes the address relative, so it gets one that comes out right */
    ok &= Patch(push, 0x68, (const void *)((ULONG_PTR)g_boxColor + (ULONG_PTR)push + 5), "\x68\xb0\x93\x07\x59", 5);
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
#endif
