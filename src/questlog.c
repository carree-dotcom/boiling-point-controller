/* The quest log. Included by dinput.c, after popup.c.
 *
 * Xenus.exe takes the Delete key as a window message while the log is open: the chosen quest moves
 * to the deleted ones, and pressing it there brings the quest back. The main story cannot be
 * deleted. All of that stays with the game, the mod only has to know that the log is open.
 * The right mouse button does nothing in the log, so the button for it is free. */

#define HUD_QUESTLOG 0x8000

static BOOL g_questLog;                 /* the code is as expected */

#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
int FindQuestLog(void)
{
    const BYTE *x = (const BYTE *)0x59000000;
    if (!g_hudFlags) return 0;          /* FindTalk checks that this is the known Xenus.exe */
    /* the flags, is the log open, is it Delete, the chosen quest */
    if (memcmp(x + 0x52dcc, "\xa1\x04\x11\x56\x5b\x84\xe4\x0f\x89", 9) || memcmp(x + 0x52dd9, "\x83\xfb\x2e\x0f\x85", 5)
        || memcmp(x + 0x52de2, "\xa1\x8c\xbb\x58\x5b", 5)) return 0;
    return g_questLog = TRUE;
}

static BOOL QuestLogOpen(void)
{
    return g_questLog && !*g_mainMenu && (*g_hudFlags & (HUD_QUESTLOG | HUD_AMOUNT | HUD_COVERS)) == HUD_QUESTLOG;
}

#ifdef BPC_TEST
__declspec(dllexport) void TestQuestLog(int on) { g_questLog = on; }
#endif
