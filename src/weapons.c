/* The quick select bar (bottom right corner). Included by dinput.c.
 *
 * The game only shows it for two seconds after a number key. Holding a button with WEAPONBAR
 * shows it for as long as you hold, the right stick or D-pad moves the highlight, and letting
 * go presses the number key of that slot. Showing and reading the bar is done by functions
 * that game.dll exports by name; nothing is patched.
 *
 * Slots: 1 to 9 as on the bar, 10 = the last one, put the weapon away (key 0). */

typedef void (__cdecl *GetFastItem_t)(int, int *, int *);       /* slot, item, amount */
typedef void (__cdecl *ShowBar_t)(BYTE);                        /* highlighted slot, 0 = the last one */
static GetFastItem_t g_getFastItem;
static ShowBar_t g_showBar;
#define BAR_HAND 11                     /* what GetFastItem calls the item in the hand */
#define ID_SLOT1 0x14                   /* the game's actions for key 1 to 9 and 0 */

static volatile LONG g_barFound;        /* game thread: the functions are there */
static volatile LONG g_barRead;         /* controller thread: read the slots, please */
static volatile LONG g_barFresh;        /* game thread: they were read */
static volatile LONG g_barItem[BAR_HAND + 1];
static volatile LONG g_barSlot;         /* highlighted slot, 0 = the bar is not open */
static volatile LONG g_keySlot[10] = { '1', '2', '3', '4', '5', '6', '7', '8', '9', '0' };

/* Game thread. The item in the hand, and its slot: 0 = not on the bar, 10 = weapon away. */
static int BarHand(int *slot)
{
    int hand = 0, item = 0, n = 0;
    g_getFastItem(BAR_HAND, &hand, &n);
    if (n <= 0) hand = 0;
    *slot = hand ? 0 : 10;
    for (int i = 1; i <= 10 && !*slot; i++) {
        item = n = 0;
        g_getFastItem(i, &item, &n);
        if (n > 0 && item == hand) *slot = i;
    }
    return hand;
}

/* Previous / next weapon: the game does not show the bar for that, so the mod does, once the
 * weapon has changed. Not before: while aiming the same step can change the zoom instead. */
static DWORD g_stepTime;
static int g_stepHand;
static BOOL g_stepOn;

/* Game thread, just before the engine gets the step. */
static void BarStep(void)
{
    int slot;
    if (!g_barFound) return;
    if (!g_stepOn) g_stepHand = BarHand(&slot);
    g_stepOn = TRUE;
    g_stepTime = GetTickCount();
}

static void BarStepUpdate(void)
{
    int slot, hand;
    if (!g_stepOn) return;
    if (!g_barFound || g_barSlot || GetTickCount() - g_stepTime > 1000) { g_stepOn = FALSE; return; }
    hand = BarHand(&slot);
    if (hand == g_stepHand) return;
    g_stepHand = hand;
    if (slot) g_showBar((BYTE)(slot % 10));
}

/* Game thread, every frame on foot. */
static void BarUpdate(BOOL onFoot)
{
    static LONG shown;
    static DWORD when;
    if (!g_getFastItem || !g_showBar) {
        HMODULE g = GetModuleHandleA("game.dll");
        static BOOL looked;
        InterlockedExchange(&g_barFound, 0);
        if (!g || looked) return;
        looked = TRUE;
        g_getFastItem = (GetFastItem_t)(void *)GetProcAddress(g, "haxGetFastItem");
        g_showBar = (ShowBar_t)(void *)GetProcAddress(g, "?msgWeaponKeyPressed@@YAXE@Z");
        Log(g_getFastItem && g_showBar ? "quick select bar found" : "quick select bar not found, WEAPONBAR does nothing");
    }
    InterlockedExchange(&g_barFound, onFoot && g_getFastItem && g_showBar);
    BarStepUpdate();
    if (!g_barFound || !g_barRead) { shown = 0; InterlockedExchange(&g_barFresh, 0); return; }
    for (int i = 1; i <= BAR_HAND; i++) {
        int item = 0, amount = 0;
        g_getFastItem(i, &item, &amount);
        g_barItem[i] = amount > 0 ? item : 0;
    }
    InterlockedExchange(&g_barFresh, 1);
    const LONG slot = g_barSlot;
    const DWORD now = GetTickCount();
    if (slot && (slot != shown || now - when >= 500)) { g_showBar((BYTE)(slot % 10)); when = now; }
    shown = slot;
}

/* The rest: controller thread. */
static int g_barStart;                  /* the slot of the item in the hand, 0 = it is not on the bar */
static BOOL g_barMoved;                 /* letting go without choosing changes nothing */
static int g_barDir;
static DWORD g_barNext;

static void BarCancel(void) { g_barRead = 0; g_barSlot = 0; g_barDir = 0; }

/* Only when g_barFresh is set. */
static void BarOpen(void)
{
    const LONG hand = g_barItem[BAR_HAND];
    g_barStart = hand ? 0 : 10;
    for (int i = 1; i <= 9 && !g_barStart; i++) if (g_barItem[i] == hand) g_barStart = i;
    g_barDir = 0;
    g_barMoved = FALSE;
    InterlockedExchange(&g_barSlot, g_barStart ? g_barStart : 10);
}

/* One step to the left (-1) or right (1), repeating while held. Also for the list in actions.c. */
static int BarDir(float rx, WORD buttons, DWORD now)
{
    const float edge = g_barDir ? 0.3f : 0.5f;
    const int dir = buttons & XINPUT_GAMEPAD_DPAD_LEFT ? -1 : buttons & XINPUT_GAMEPAD_DPAD_RIGHT ? 1 : rx < -edge ? -1 : rx > edge ? 1 : 0;
    if (!dir) { g_barDir = 0; return 0; }
    if (dir == g_barDir && (LONG)(now - g_barNext) < 0) return 0;
    g_barNext = now + (dir == g_barDir ? 150 : 350);
    g_barDir = dir;
    return dir;
}

static void BarMove(float rx, WORD buttons, DWORD now)
{
    const int dir = BarDir(rx, buttons, now);
    if (!dir) return;
    g_barMoved = TRUE;
    int s = g_barSlot;
    do s = (s + dir + 9) % 10 + 1; while (s != 10 && !g_barItem[s]);    /* skip empty slots */
    InterlockedExchange(&g_barSlot, s);
}

/* The key for the chosen slot, or 0 if it is what the player already has in the hand. */
static int BarClose(void)
{
    const int s = g_barSlot;
    const int key = s && g_barMoved && s != g_barStart && (s == 10 || g_barItem[s]) ? g_keySlot[s - 1] : 0;
    if (key) Log("quick select: slot %d, key %d", s, key);
    BarCancel();
    return key;
}

#ifdef BPC_TEST
volatile LONG g_testWheel;              /* steps given to the engine */
__declspec(dllexport) int TestWheel(void) { return InterlockedExchange(&g_testWheel, 0); }
__declspec(dllexport) void TestBar(void *get, void *show) { g_getFastItem = (GetFastItem_t)get; g_showBar = (ShowBar_t)show; }
__declspec(dllexport) int TestBarSlot(void) { return g_barSlot; }
__declspec(dllexport) int TestBarItem(int i) { g_barRead = 1; BarUpdate(TRUE); g_barRead = 0; return g_barItem[i]; }
#endif
