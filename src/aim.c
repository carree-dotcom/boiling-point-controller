/* Hold to aim. Included by dinput.c.
 *
 * In the game "Magnify" is a switch: a press of the right mouse button turns aiming on, the next
 * one turns it off, and letting go does nothing. The game also turns it off by itself: after half
 * a second of walking while standing, and for weapons without a scope when the view turns fast.
 *
 * With HoldToAim=1 the button aims as long as it is held. The mod reads whether the player aims
 * and presses the mouse button when that is not what the trigger says. Turning fast no longer ends
 * it, and with AimWhileWalking=1 walking does not either. Without that, aiming returns when the
 * player stands still. All limits are the game's own again as soon as the trigger is released. */

#define ENT_AIM    0x1a020              /* 0 = no, 4 = binoculars, other values = the kind of sight */
#define ENT_WALKS  0x1a2d4              /* since when the player walks (float), 0 = stands still */
#define ID_MAGNIFY 0x6f
#define AIM_BINOCULARS 4
#define TURN_LIMIT 0.1                  /* what the game uses */
#define WALK_LIMIT 0.5                  /* seconds */

static volatile LONG g_aimRead = -1;    /* ENT_AIM, and 0x100 while walking. -1 = not on foot */
static volatile LONG g_aimBound;        /* Magnify is still on the right mouse button */
static volatile double g_turnLimit __attribute__((aligned(8))) = TURN_LIMIT;
static volatile double g_walkLimit __attribute__((aligned(8))) = WALK_LIMIT;
static volatile BYTE g_walkAim;         /* 1 = a weapon without a scope may aim while walking */
static int g_aimFixed;                  /* 1 = game recognised, -1 = not */
static BOOL g_aimOwned;                 /* aiming was started by the trigger and must end with it */
static int g_aimPhase;                  /* our click: 0 = none, 1 = down, 2 = released */
static LONG g_aimPoll;
static DWORD g_aimTime;

/* Right after the press the game compares ENT_AIM with 2, a weapon without a scope, to end aiming
 * again for a player who walks. This does the same comparison, but says "no" while g_walkAim is 1. */
__asm__(".text\n_AimKind:\n"
        "  cmpb $2, 0x1a020(%ebp)\n"
        "  jne 1f\n"
        "  cmpb $0, _g_walkAim\n"
        "1: ret\n");
extern void AimKind(void) __asm__("_AimKind");

/* Lets an x87 instruction (two bytes and an address) use our number instead. */
static BOOL UseNumber(BYTE *at, const volatile double *to)
{
    DWORD old;
    if (!VirtualProtect(at, 6, PAGE_EXECUTE_READWRITE, &old)) return FALSE;
    *(const volatile void **)(void *)(at + 2) = to;
    VirtualProtect(at, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 6);
    return TRUE;
}

/* Game thread. */
#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
int FixAim(void)
{
    BYTE *g = (BYTE *)GetModuleHandleA("game.dll");
    if (g_aimFixed || !g) return g_aimFixed;
    g_aimFixed = -1;
    if (g != (BYTE *)0x62000000
        || memcmp(g + 0x6b04b, "\x80\xbd\x20\xa0\x01\x00\x02", 7)               /* turning fast */
        || memcmp(g + 0x6b0ec, "\xdc\x1d\x30\x79\x0f\x62\xdf\xe0\xf6\xc4\x41\x75\x16", 13)
        || memcmp(g + 0x72e39, "\x89\x8d\xd4\xa2\x01\x00", 6)                   /* walking */
        || memcmp(g + 0x75146, "\x8a\x85\x20\xa0\x01\x00\x84\xc0", 8)           /* the button */
        || memcmp(g + 0x72e66, "\xdc\x05\x38\x79\x0f\x62", 6) || memcmp(g + 0x75173, "\xdc\x05\x38\x79\x0f\x62", 6)
        || memcmp(g + 0x751c2, "\x80\xbd\x20\xa0\x01\x00\x02\x75\x15", 9)
        || memcmp(g + 0x6a48a, "\x53\x6a\x6f", 3)) return -1;
    /* the limits are numbers in game.dll; let it look at ours */
    if (!UseNumber(g + 0x6b0ec, &g_turnLimit) || !UseNumber(g + 0x72e66, &g_walkLimit) || !UseNumber(g + 0x75173, &g_walkLimit)
        || !Patch(g + 0x751c2, 0xe8, (const void *)AimKind, "\x80\xbd\x20\xa0\x01\x00\x02", 7)) return -1;
    return g_aimFixed = 1;
}

/* Game thread, every frame. player: the simulation's player, or NULL. */
static void AimUpdate(const BYTE *player)
{
    if (player && !g_aimFixed && FixAim()) Log(g_aimFixed > 0 ? "hold to aim is possible" : "aiming not recognised, the trigger is a plain mouse button");
    g_aimRead = player && g_aimFixed > 0 ? player[ENT_AIM] | (*(const float *)(const void *)(player + ENT_WALKS) != 0 ? 0x100 : 0) : -1;
}

/* Game thread: the player can give Magnify another key, then the mouse button is just that. */
static void AimBinding(const int *keys) { g_aimBound = keys && (keys[2] == -3 || keys[3] == -3); }

static void AimLimits(BOOL turn, BOOL walk)
{
    g_turnLimit = turn ? 1e30 : TURN_LIMIT;
    g_walkLimit = walk ? 1e30 : WALK_LIMIT;
    g_walkAim = walk != 0;
}

static void AimStop(void) { g_aimPhase = 0; AimLimits(FALSE, FALSE); }

/* Controller thread, on foot. want: the trigger is held. Returns whether the mouse button is down. */
static BOOL AimStep(BOOL want, BOOL enabled, BOOL walking, DWORD now)
{
    static BOOL was, plain, first, walked;
    static int tries, expect = -1;      /* expect: 1 = our click turns it on, 0 = off */
    static DWORD settle;
    const LONG r = g_aimRead;
    const int aim = r & 0xff;
    const BOOL walks = r >= 0 && (r & 0x100);

    if (want && !was) {
        plain = !enabled || r < 0 || !g_aimBound || aim == AIM_BINOCULARS;
        first = TRUE; tries = 0;
        if (plain) g_aimOwned = FALSE;
        else g_aimOwned = TRUE;
    }
    was = want;
    if (g_aimPhase) {                   /* the engine must see the press and the release */
        const DWORD t = now - g_aimTime;
        if ((g_polls - g_aimPoll >= 2 && t >= 30) || t >= 250) {
            g_aimPhase = g_aimPhase == 1 ? 2 : 0;
            g_aimTime = now; g_aimPoll = g_polls;
            settle = now + 250;         /* time for the simulation to follow */
        }
    }
    if (r >= 0 && (walks != walked || aim)) { tries = 0; walked = walks; }
    if (g_aimOwned && r >= 0 && !g_aimPhase && ((LONG)(now - settle) >= 0 || expect == (aim != 0))) {
        BOOL click = FALSE;
        expect = -1;
        if (aim == AIM_BINOCULARS) g_aimOwned = FALSE;
        else if (want) click = !aim && (first || ((!walks || walking) && tries < 3));    /* some weapons cannot aim */
        else if (aim) click = TRUE;
        else g_aimOwned = FALSE;
        if (want) { first = FALSE; if (click) tries++; }
        if (click) { g_aimPhase = 1; g_aimTime = now; g_aimPoll = g_polls; expect = !aim; settle = now + 250; }
    }
    /* also until our last click has worked: if the game ended it first, the click would start it */
    AimLimits(g_aimOwned, g_aimOwned && walking);
    return (plain && want) || g_aimPhase == 1;
}

#ifdef BPC_TEST
__declspec(dllexport) double TestTurnLimit(void) { return g_turnLimit; }
__declspec(dllexport) void TestWalkAim(int on) { EnterCriticalSection(&g_lock); g_cfg.walkAim = on; LeaveCriticalSection(&g_lock); }
#endif
