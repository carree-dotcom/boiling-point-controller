/* Conversations. Included by dinput.c.
 *
 * The answer list is part of Xenus.exe and already understands Up, Down, Enter and Esc as
 * window messages, as long as bit 0x200 of its HUD flags is set. While somebody speaks, the
 * game skips the line with its own action "Skip Movie" (Backspace). So the mod only has to
 * know which of the two is going on and press the right key. */

#define TALK_ANSWERS 1                  /* the player has to choose */
#define TALK_SPEECH  2                  /* somebody speaks and the player cannot walk away */
#define ID_SKIP 0x88
#define HUD_ANSWERS 0x200
#define HUD_SLEEP   0x10000000          /* the sleep window gets the keys first */

static const volatile DWORD *g_hudFlags;
static const volatile BYTE *g_mainMenu; /* 1 = main menu open; it covers a conversation */
static volatile LONG g_speech;
static volatile LONG g_keySkip = VK_BACK;

/* Finds the two variables. Compares the code that uses them first, so on another version of
 * the game the mod simply has no conversation mode. */
#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
int FindTalk(void)
{
    static const BYTE list[] = { 0xf6, 0xc4, 0x02, 0x0f, 0x84, 0xf7, 0, 0, 0, 0x8d, 0x43, 0xf3, 0x83, 0xf8, 0x1b, 0x0f, 0x87 };
    const BYTE *x = (const BYTE *)(void *)GetModuleHandleA("Xenus.exe");
    MEMORY_BASIC_INFORMATION mi;
    if (x != (const BYTE *)0x59000000) return 0;
    if (!VirtualQuery(x + 0x529c5, &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    if (memcmp(x + 0x5212e, "\xa0\x89\x39\xde\x59", 5) || memcmp(x + 0x529c5, "\xa1\x04\x11\x56\x5b", 5)
        || memcmp(x + 0x52a9a, list, sizeof list)) return 0;
    g_mainMenu = (const volatile BYTE *)0x59de3989;
    g_hudFlags = (const volatile DWORD *)0x5b561104;
    return 1;
}

/* Game thread only: game.dll can be replaced while a level loads. */
static void UpdateSpeech(void)
{
#ifndef BPC_TEST
    HMODULE g = GetModuleHandleA("game.dll");
    int (__cdecl *blocking)(void) = g ? (int (__cdecl *)(void))(void *)GetProcAddress(g, "?dlgIsBlocking@@YAHXZ") : NULL;
    g_speech = blocking && blocking();
#endif
}

static void Tap(Action a);
static void SendKey(int vk, BOOL down);

static int TalkState(void)
{
    if (!g_hudFlags || *g_mainMenu) return 0;
    if ((*g_hudFlags & (HUD_ANSWERS | HUD_SLEEP)) == HUD_ANSWERS) return TALK_ANSWERS;
    return g_speech && g_kmGetFlag && g_kmGetFlag(KM_INPUT) ? TALK_SPEECH : 0;
}

static int g_talkWas, g_navDir;
static DWORD g_talkSince, g_navNext;
static BOOL g_navWait;                  /* held since before the answers appeared */

static void TalkStart(void) { g_talkWas = g_navDir = 0; g_navWait = TRUE; }

/* A button was pressed. Every action is a short press, so nothing stays down when the
 * conversation ends. */
static void TalkButton(Action a, int state, DWORD now)
{
    if (a.type == ACT_KEY && a.code == VK_RETURN) {
        if (state == TALK_SPEECH) a.code = g_keySkip;
        else if (g_talkWas != state || now - g_talkSince < 300) return;   /* meant for the speech */
    } else if (a.type == ACT_KEY && a.code == VK_ESCAPE && state == TALK_SPEECH) return;
    Tap(a);
}

/* Up / down through the answers, repeating while held. */
static void TalkMove(int dir, int state, DWORD now)
{
    if (state != g_talkWas) { g_talkWas = state; g_talkSince = now; g_navWait = TRUE; }
    if (!dir) g_navWait = FALSE;
    if (!dir || g_navWait || state != TALK_ANSWERS) { g_navDir = 0; return; }
    if (dir == g_navDir && (LONG)(now - g_navNext) < 0) return;
    g_navNext = now + (dir == g_navDir ? 150 : 400);
    g_navDir = dir;
    SendKey(dir < 0 ? VK_UP : VK_DOWN, TRUE);
    SendKey(dir < 0 ? VK_UP : VK_DOWN, FALSE);
}

#ifdef BPC_TEST
static DWORD g_testFlags;
static BYTE g_testMenu;
__declspec(dllexport) void TestTalk(DWORD flags, int speech, int menu)
{
    g_hudFlags = &g_testFlags; g_mainMenu = &g_testMenu;
    g_testFlags = flags; g_testMenu = (BYTE)menu; g_speech = speech;
}
#endif
