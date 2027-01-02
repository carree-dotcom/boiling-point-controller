/* Checks HudScale on the real game files, without starting the game: HUD objects are made
 * through Xenus.exe's own import table and read back from verender2.dll's object list.
 * Usage: hud.exe <folder with DINPUT.dll (test build) and the game's exe and DLLs> */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef int (__cdecl *Fn)();
static int g_fail, g_pass;
static void Check(int ok, const char *what) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); if (ok) g_pass++; else g_fail++; }
static int Near(float a, float b) { return fabsf(a - b) < 0.02f; }
static int __cdecl Dummy(void) { return 0; }

static BYTE *X;
static void Fill(void)                  /* what Windows does when it starts the exe */
{
    IMAGE_NT_HEADERS *nt = (void *)(X + ((IMAGE_DOS_HEADER *)X)->e_lfanew); DWORD old;
    IMAGE_IMPORT_DESCRIPTOR *i = (void *)(X + nt->OptionalHeader.DataDirectory[1].VirtualAddress);
    for (; i->Name; i++) {
        HMODULE m = GetModuleHandleA((char *)X + i->Name);
        DWORD *n = (void *)(X + (i->OriginalFirstThunk ? i->OriginalFirstThunk : i->FirstThunk));
        void **t = (void *)(X + i->FirstThunk);
        for (; *n; n++, t++) {
            void *f = m ? (void *)GetProcAddress(m, *n & 0x80000000 ? (char *)(*n & 0xffff) : (char *)X + *n + 2) : NULL;
            VirtualProtect(t, 4, PAGE_READWRITE, &old); *t = f ? f : (void *)Dummy;
        }
    }
}
static Fn Import(const char *dll, const char *name)     /* current value of the import */
{
    static void *was[2000]; static void **at[2000]; static int n;
    if (!n) { IMAGE_NT_HEADERS *nt = (void *)(X + ((IMAGE_DOS_HEADER *)X)->e_lfanew);
        for (IMAGE_IMPORT_DESCRIPTOR *i = (void *)(X + nt->OptionalHeader.DataDirectory[1].VirtualAddress); i->Name; i++)
            for (void **t = (void *)(X + i->FirstThunk); *t && n < 2000; t++) { at[n] = t; was[n++] = *t; } }
    if (!dll) return NULL;
    void *f = (void *)GetProcAddress(GetModuleHandleA(dll), name);
    for (int k = 0; k < n; k++) if (was[k] == f) return *(Fn *)at[k];
    printf("no import %s\n", name); return Dummy;
}
static BYTE *Object(int id) { return ((BYTE **)0x691ed968)[id]; }
#define F(o, off) (*(float *)((o) + (off)))

static float g_v[700]; static int g_n, g_size; static float g_t[4]; static LPARAM g_lp;
static int __cdecl RecTri(int n, const WORD *t, const float *v, int f) { int top = 0; (void)f; for (int i = 0; i < n; i++) for (int k = 0; k < 3; k++) if (t[i*4+k] > top) top = t[i*4+k]; g_n = top + 1; memcpy(g_v, v, g_n * 28); return 0; }
static int __cdecl RecLines(int n, const float *v, int m) { (void)m; g_n = n * 2; memcpy(g_v, v, g_n * 28); return 0; }
static int __cdecl RecIdx(int n, const WORD *t, const float *v, int m, int f) { (void)m; (void)f; g_n = 0; for (int i = 0; i < n * 2; i++) if (t[i] >= g_n) g_n = t[i] + 1; memcpy(g_v, v, g_n * 28); return 0; }
static int __cdecl RecText(int f, float x, float y, float sx, float sy, const char *s) { (void)f; (void)s; g_t[0] = x; g_t[1] = y; g_t[2] = sx; g_t[3] = sy; return 0; }
static int __cdecl RecFont(int *h, const char *n, int size, int w) { static int next = 100; (void)n; (void)w; g_size = size; *h = next++; return 0; }
static int __cdecl RecExt(int f, const char *s, int *z) { (void)f; (void)s; z[0] = 201; z[1] = 38; return 0; }
static int __cdecl RecMsg(HWND w, UINT m, WPARAM p, LPARAM l) { (void)w; (void)m; (void)p; g_lp = l; return 1; }

/* Runs the game's own scrolling code from its cursor check up to where the step is known. */
static int g_ebp, g_edi;
static void Scroll(void)
{
    static BYTE keep[13], land[13] = { 0x89, 0x2d, 0,0,0,0, 0x89, 0x3d, 0,0,0,0, 0xc3 };
    BYTE *at = X + 0x40b00; void *from = X + 0x4095b; DWORD old;
    *(int **)(land + 2) = &g_ebp; *(int **)(land + 8) = &g_edi;
    VirtualProtect(at, 13, PAGE_EXECUTE_READWRITE, &old); memcpy(keep, at, 13); memcpy(at, land, 13);
    __asm__ volatile("pushal\n movl %0, %%eax\n xorl %%ebx, %%ebx\n xorl %%ecx, %%ecx\n xorl %%edi, %%edi\n xorl %%ebp, %%ebp\n call *%%eax\n popal" : : "m"(from) : "memory", "cc");
    memcpy(at, keep, 13);
}
static void Cursor(float x, float y) { *(float *)0x5b58bb98 = x; *(float *)0x5b58bb9c = y; }

static float g_l[4]; static int g_lf, g_lw;
static int __cdecl LabelAdd(int id, int layer, const float *p, const char *t, int font, int c, int z, const float *s) { (void)id; (void)layer; (void)t; (void)c; (void)z; g_l[0] = p[0]; g_l[1] = p[1]; g_l[2] = s[0]; g_l[3] = s[1]; g_lf = font; return 0; }
static int __cdecl LabelExt(int f, const char *t, int *z) { (void)t; z[0] = f == 7 ? g_lw : 999; z[1] = 20; return 0; }

static void TestScreens(HMODULE px)
{
    int (*Fix)(void) = (void *)GetProcAddress(px, "FixScreens");
    void (*Map)(float, float, int) = (void *)GetProcAddress(px, "TestMap");
    void (*PadOn)(int) = (void *)GetProcAddress(px, "TestPadOn");
    char s[32];
    Cursor(400, 300); Scroll(); int a = g_ebp, b = g_edi; Cursor(700, 500); Scroll(); int c = g_ebp, d = g_edi;
    Check(!a && !b && c == 17 && d == 17, "original map: scrolls 17 pixels near the corner");
    Check(Fix() == 3 && Fix() == 3, "map and answer labels recognised, patched once");
    Map(0, 0, 0); Cursor(400, 300); Scroll(); a = g_ebp; Cursor(700, 500); Scroll();
    Check(!a && g_ebp == 17 && g_edi == 17, "with the mouse the map still scrolls at the edge");
    Map(0, 0, 1); Scroll(); Check(!g_ebp && !g_edi, "with the controller the edge does nothing");
    int x = 0, y = 0; Cursor(400, 300); Scroll();
    LARGE_INTEGER t0, t1, f; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    for (int i = 0; i < 50; i++) { Sleep(10); Map(700, -350, 1); Scroll(); x += g_ebp; y += g_edi; }
    QueryPerformanceCounter(&t1); float sec = (float)(t1.QuadPart - t0.QuadPart) / f.QuadPart;
    Check(fabs(x - 700 * sec) < 15 && fabs(y + 350 * sec) < 10, "left stick scrolls at the set speed");
    Check(*(int *)0x5b59432c == 1 && *(int *)0x5907aa8c == 0, "the game is told to scroll now");
    *(DWORD *)0x5907aaa8 = 1234; BYTE *m = X + 0x40c88; DWORD (*Sound)(void) = (void *)(m + 5 + *(LONG *)(m + 1));
    Check(m[0] == 0xe8 && Sound() == 0 && *(int *)0x5b59432c == 0, "no click sound and no arrow cursor with the controller");
    Map(0, 0, 0); Check(Sound() == 1234, "click sound stays with the mouse"); *(DWORD *)0x5907aaa8 = 0;
    Map(700, 0, 1); Sleep(300); Scroll(); Check(!g_ebp, "scrolling stops when the controller goes silent");

    BYTE *l = X + 0x2d430; int (*Label)(char *, const char *, int) = (void *)(l + 5 + *(LONG *)(l + 1));
    *(int *)0x5b565410 = 1;
    PadOn(0); Label(s, "F%d", 2); Check(!strcmp(s, "F2"), "no controller: answers show F1, F2");
    PadOn(1); Label(s, "F%d", 2); Check(!strcmp(s, "A"), "controller: the highlighted answer shows A");
    Label(s, "F%d", 1); Check(!s[0], "and the others show nothing");

    /* where the label goes; the answer is at 121,600 in font 7, the game puts F1 at 105,603 */
    void **add = *(void ***)(X + 0x59296), **ext = *(void ***)(X + 0x59059330 - 0x59000000 + 2), *add0 = *add, *ext0 = *ext; DWORD old;
    VirtualProtect(add, 4, PAGE_READWRITE, &old); VirtualProtect(ext, 4, PAGE_READWRITE, &old); *add = (void *)LabelAdd; *ext = (void *)LabelExt;
    BYTE *dr = X + 0x2d461; int (*Draw)(int, int, const float *, const char *, int, int, int, const float *) = (void *)(dr + 5 + *(LONG *)(dr + 1));
    const float at[2] = { 105, 603 }, one[2] = { 1, 1 }; int font0 = *(int *)0x5b561114; *(int *)0x5b561114 = 7; g_lw = 15;
    Label(s, "F%d", 2); Draw(0x7f1, 2, at, s, 3, -1, 0, one);
    Check(g_lf == 7 && Near(g_l[2], 0.7333f) && Near(g_l[1], 600), "A has the font, size and line of the answer");
    Check(Near(g_l[0] + 15 * g_l[2], 118) && g_l[0] >= 104, "A ends just before the answer, inside the bar");
    g_lw = 60; Draw(0x7f1, 2, at, s, 3, -1, 0, one); Check(g_lf == 3 && Near(g_l[0], 105) && Near(g_l[1], 603), "a long button name stays small");
    g_lw = 15; PadOn(0); Label(s, "F%d", 2); Draw(0x7f1, 2, at, s, 3, -1, 0, one); Check(g_lf == 3 && Near(g_l[0], 105) && Near(g_l[1], 603), "F2 is drawn as before");
    *(int *)0x5b561114 = font0; *add = add0; *ext = ext0;
}

/* Answers the popups through the game's own message function. Only the last step, where the
 * game would buy or cancel, is replaced by code that notes which of the two it was. */
static int g_said;
static void Note(DWORD at, int what, DWORD back)
{
    BYTE c[15] = { 0xc7, 0x05, 0,0,0,0, 0,0,0,0, 0xc3 }; DWORD old; BYTE *p = X + at;
    *(int **)(c + 2) = &g_said; c[6] = (BYTE)what;
    if (back) { c[10] = 0xe9; *(LONG *)(c + 11) = (LONG)(back - at - 15); }
    VirtualProtect(p, 15, PAGE_EXECUTE_READWRITE, &old); memcpy(p, c, 15);
}
static int g_wide;
static int __cdecl PopExt(int f, const char *s, int *z) { (void)f; g_wide = (int)strlen(s); z[0] = 15 * g_wide; z[1] = 20; return 0; }
static void TestPopupAnswers(HMODULE px)
{
    int (*Find)(void) = (void *)GetProcAddress(px, "FindPopup"); void (*Answer)(HWND, int) = (void *)GetProcAddress(px, "Answer");
    static BYTE pub[0x3000]; void **ext = *(void ***)(X + 0x59332), *ext0 = *ext; BYTE **scr = (BYTE **)0x5b5d6474, *scr0 = *scr; DWORD old;
    Check(Find() == 1, "the popups of this game version are recognised"); if (!Find()) return;
    VirtualProtect(ext, 4, PAGE_READWRITE, &old); *ext = (void *)PopExt; *(int *)(pub + 0x28) = 1280; *(int *)(pub + 0x2c) = 720; *scr = pub;
    *(const char **)0x5b58c9d8 = "Confirm"; *(const char **)0x5b58c9dc = "Combine these"; *(const char **)0x5b58c9e0 = "Repair";
    Note(0x51eb0, 1, 0); Note(0x52080, 2, 0); Note(0x4bf20, 3, 0); Note(0x4c050, 4, 0); Note(0x53f36, 5, 0x54032); Note(0x54055, 6, 0x54084);
    volatile DWORD *flags = (volatile DWORD *)0x5b561104; volatile LONG *buy = (volatile LONG *)0x5b583658, *up = (volatile LONG *)0x5b583704;
    volatile float *at = (volatile float *)0x5b58bb98;
    static const struct { DWORD f; int buy, up, yes, want; const char *n; } k[] = {
        { 0x20, 1, -1, 1, 1, "trade: accept reaches the game's buy function" }, { 0x20, 1, -1, 0, 2, "trade: decline reaches its cancel function" },
        { 0x20, 0, -1, 1, 0, "trade without popup: nothing happens" },
        { 0x2000020, 0, -1, 1, 3, "how many: accept" }, { 0x2000020, 0, -1, 0, 4, "how many: decline" },
        { 0x100000, 0, 0, 1, 5, "upgrade: accept hits the check mark" }, { 0x100000, 0, 0, 0, 6, "upgrade: decline hits the cross" },
        { 0x100000, 0, 1, 1, 5, "upgrade, longer text: accept" }, { 0x100000, 0, 1, 0, 6, "upgrade, longer text: decline" },
        { 0x100000, 0, -1, 1, 0, "upgrade without popup: nothing happens" } };
    for (int i = 0; i < (int)(sizeof k / sizeof *k); i++) {
        *flags = k[i].f; *buy = k[i].buy; *up = k[i].up; at[0] = 700; at[1] = 300; g_said = 0;
        Answer(NULL, k[i].yes); Check(g_said == k[i].want && at[0] == 700 && at[1] == 300, k[i].n);
        if (g_said != k[i].want) printf("      got %d, want %d, cursor %.0f,%.0f\n", g_said, k[i].want, at[0], at[1]);
    }
    /* the amount is the same number that the game's own digit keys change */
    void (*Change)(int) = (void *)GetProcAddress(px, "ChangeAmount"); volatile LONG *n = (volatile LONG *)0x5b594408; int (__cdecl *key)(HWND, UINT, WPARAM, LPARAM) = (void *)(X + 0x57b30);
    *flags = 0x2000020; n[0] = 1; n[1] = 66; n[2] = 66; *(volatile BYTE *)0x5b594414 = 1;
    key(NULL, WM_KEYDOWN, '2', 1); Check(n[2] == 2, "how many: the game's own key 2 gives 2"); Change(10); Check(n[2] == 12, "10 more gives 12");
    key(NULL, WM_KEYDOWN, VK_BACK, 1); Check(n[2] == 1, "the game's own backspace then gives 1"); Change(-1); Check(n[2] == 1, "not below 1"); Change(100); Check(n[2] == 66, "not above the stack");
    *flags = 0x20; Change(-5); Check(n[2] == 66, "no window: amount left alone"); n[0] = n[1] = n[2] = 0;
    *flags = 0; *buy = 0; *up = 0; at[0] = at[1] = 0; *ext = ext0; *scr = scr0;
}

/* The quick select bar: the real functions of game.dll, with a made up inventory. Runs after
 * TestCarLook, which loads game.dll and fills in its imports. */
static int __cdecl FakeFocus(int s);
static int g_msg[3];
static int __cdecl FakeOwn(int who, int sid) { (void)who; return sid == 77 ? 3 : sid == 88; }
static int __cdecl FakeParam(int a, int b) { return a == 1 && b == 7 ? 99 : 0; }
static int __cdecl FakeSend(int ch, int id, int a, int b) { (void)b; g_msg[0] = ch; g_msg[1] = id; g_msg[2] = a; return 0; }
static void TestBarReal(HMODULE px)
{
    int (*Item)(int) = (void *)GetProcAddress(px, "TestBarItem");
    static BYTE player[0x1b000]; static BYTE *ents[16]; DWORD *slot = (DWORD *)0x6211f720;
    *(DWORD *)(player + 8) = 0x706c6179; ents[7] = player;      /* FakeFocus says 7 */
    *(void **)0x620e92fc = (void *)FakeFocus; *(void **)0x620e9aa4 = ents; *(void **)0x620e9320 = (void *)FakeOwn;
    *(void **)0x620e9680 = (void *)FakeParam; *(void **)0x620e9234 = (void *)FakeSend;
    slot[1] = 77; slot[2] = 66; slot[3] = 88; slot[11] = 88;
    Check(Item(1) == 77 && Item(3) == 88, "quick select: filled slots are read");
    Check(Item(2) == 0 && Item(4) == 0, "sold item and empty slot count as empty");
    Check(Item(10) == 99 && Item(11) == 88, "last slot and the item in the hand");
    void (*Show)(BYTE) = (void *)GetProcAddress((HMODULE)0x62000000, "?msgWeaponKeyPressed@@YAXE@Z");
    Check(Show != NULL, "function that shows the bar is there"); if (!Show) return;
    Show(3); Check(g_msg[0] == 3 && g_msg[1] == 0x8001 && g_msg[2] == 3, "it sends slot 3 to the HUD");

    /* the HUD's own code for that message, from the highlight up to where it shows the bar */
    DWORD *hud = (DWORD *)0x5b5611a8, keep = hud[3]; BYTE *at = X + 0x55cc0, was[1]; DWORD old;
    VirtualProtect(at, 1, PAGE_EXECUTE_READWRITE, &old); was[0] = *at;
    static BYTE code[32] = { 0x60, 0xb8, 3, 0, 0, 0, 0x31, 0xdb, 0xbf, 0, 0, 0, 0, 0xff, 0xd7, 0x61, 0xc3 };
    *(void **)(code + 9) = X + 0x55c9d; VirtualProtect(code, 32, PAGE_EXECUTE_READWRITE, &old); *at = 0xc3;
    hud[3] = 1; ((void (*)(void))(void *)code)(); int lit = *(BYTE *)0x5b561110;
    hud[3] = 0; ((void (*)(void))(void *)code)(); int dark = *(BYTE *)0x5b561110;
    *at = was[0]; hud[3] = keep; *(BYTE *)0x5b561110 = 0;
    Check(lit == 3 && dark == 0, "the HUD highlights slot 3 if it is filled");
}

/* The save screen, by the game's own code for keys. Only the sounds, the width of text and
 * rand() are fake: they need a running game. */
static int __cdecl FakeExtent(int font, const char *s, int *wh) { (void)font; wh[0] = 10 * (int)strlen(s); wh[1] = 20; return 1; }
static struct { DWORD at; BYTE was[4]; } g_kept[32]; static int g_keeps;     /* everything faked is put back: other tests use it */
static void Put(DWORD at, const void *what) { DWORD old; BYTE *p = (BYTE *)(ULONG_PTR)at; VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old); g_kept[g_keeps].at = at; memcpy(g_kept[g_keeps++].was, p, 4); memcpy(p, what, 4); }
static void PutBack(void) { while (g_keeps) { g_keeps--; memcpy((void *)(ULONG_PTR)g_kept[g_keeps].at, g_kept[g_keeps].was, 4); } }
static void PutP(DWORD at, void *f) { Put(at, &f); }
static void Stub(DWORD at) { Put(at, "\x31\xc0\xc3\xc3"); }
static void TestSaveName(HMODULE px)
{
    int (*Find)(void) = (void *)GetProcAddress(px, "FindSaveName"); void (*Name)(HWND) = (void *)GetProcAddress(px, "FillSaveName");
    void (*At)(float, float) = (void *)GetProcAddress(px, "TestClickAt");
    Check(Find && Find() == 1, "the save screen of this game version is recognised"); if (!Find || !Find()) return;
    float unit = 1; PutP(0x5906b018, (void *)FakeExtent); PutP(0x5906b29c, (void *)GetAsyncKeyState); Put(0x5b492edc, &unit); Put(0x5b492ee0, &unit);
    Stub(0x5905911a); Stub(0x59059120); Stub(0x5905b6fe);
    *(BYTE *)0x5b5d5de4 = 1;
    BYTE *page = (BYTE *)0x59de39b0 + 3 * 0x19ecf0, *box = page + 0x34 + 6 * 0x84bc;
    int *place = (int *)(page + 0x59f8269c - 0x59de39b0), *caret = (int *)(box + 0x45c);
    float *r = (float *)(box + 0x424); r[0] = 310; r[1] = 190; r[2] = 477; r[3] = 316;
    strcpy((char *)box, "MAPBOX"); *(float *)(box + 0x448) = 10; *(int *)0x59de39a8 = 3;
    *(BYTE *)0x59de3989 = 1; *(BYTE *)0x59de392a = 1; *(BYTE *)0x59de3988 = 0; *(BYTE *)0x5b5941d0 = 0; *(int *)0x5b5947d8 = 0;
    #define TEXT_OF(n) ((char *)box + 0x498 + (n) * 0x200)
    #define TRY(n) (*place = (n), *caret = 0, TEXT_OF(n)[0] = 0, Name(NULL), TEXT_OF(n))
    At(400, 300);
    const char *s = TRY(3); printf("      \"%s\"\n", s); Check(!strcmp(s, "SAVE 4") && *caret == 6, "empty place 4 gets the name SAVE 4, by the game's own typing");
    s = TRY(15); Check(!strcmp(s, "SAVE 16"), "the last place gets SAVE 16");
    strcpy(TEXT_OF(4), "MINE"); *place = 4; *caret = 4; Name(NULL); Check(!strcmp(TEXT_OF(4), "MINE"), "a place with a name keeps it");
    int none = 1; for (int i = 0; i < 3; i++) none &= !*TRY(i); Check(none, "quick save places get no name");
    none = !*TRY(-1); *place = 16; Name(NULL); Check(none, "nothing selected: nothing happens");
    At(100, 260); Check(!*TRY(5), "a click on a button next to the list gives no name"); At(400, 300);
    *(int *)0x5b5947d8 = 2; Check(!*TRY(5), "a question on top: no name"); *(int *)0x5b5947d8 = 0;
    *(BYTE *)0x59de392a = 0; Check(!*TRY(5), "no game running: no name"); *(BYTE *)0x59de392a = 1;
    *(int *)0x59de39a8 = 4; Check(!*TRY(5), "another menu page: no name"); *(int *)0x59de39a8 = 3;
    Check(!strcmp(TRY(5), "SAVE 6"), "and place 6 still works after that");
    *(int *)0x59de39a8 = 0; *(BYTE *)0x59de3989 = 0; *(BYTE *)0x59de392a = 0; *(BYTE *)0x5b5d5de4 = 0; memset(box, 0, 0x84bc); PutBack();
}

/* Delete in the quest log, by the game's own function for key messages. */
static void TestQuestKey(HMODULE px)
{
    int (*Find)(void) = (void *)GetProcAddress(px, "FindQuestLog");
    int (__cdecl *const message)(HWND, UINT, WPARAM, LPARAM) = (void *)0x59057b30;
    static int quest[0x41d0 / 4]; int *const p = quest; DWORD *const flags = (DWORD *)0x5b561104; const DWORD was = *flags;
    Check(Find && Find() == 1, "the quest log of this game version is recognised"); if (!Find || !Find()) return;
    Stub(0x5905911a); Stub(0x59059120); PutP(0x5b58bb8c, p); int tab = 1; Put(0x5b58bb90, &tab);
    #define DEL(t, f, log) (*(int *)0x5b58bb90 = (t), quest[3] = (f), *flags = (log), message(NULL, WM_KEYDOWN, VK_DELETE, 1), quest[3])
    Check(DEL(1, 0, 0x8002) == 2, "Delete moves a side quest to the deleted ones");
    Check(DEL(2, 2, 0x8002) == 0, "Delete on a deleted quest brings it back");
    Check(DEL(0, 1, 0x8002) == 1, "the main story cannot be deleted");
    Check(DEL(1, 0, 2) == 0, "without the quest log Delete does nothing");
    *flags = was; PutBack();
}

/* The list in the corner, drawn by the game's own code: which colours do texts and boxes get? */
static struct { int id, flags; DWORD color; char text[16]; } g_txt[64]; static int g_txts; static DWORD g_box[64]; static int g_boxes; static float g_quad[64][8];
static void __cdecl ListRec(int id, int l, const float *p, const char *t, int f, DWORD c, int fl, const float *s) { (void)l; (void)p; (void)f; (void)s; if (g_txts < 64) { g_txt[g_txts].id = id; g_txt[g_txts].flags = fl; g_txt[g_txts].color = c; lstrcpynA(g_txt[g_txts++].text, t, 16); } }
static void __cdecl RecBoxes(int id, int l, int n, void *p, void *o, void *s, void *uv, void *us, void *m, DWORD *c) { (void)id; (void)l; (void)m; g_boxes = n; memcpy(g_box, c, 4 * n);
    for (int i = 0; i < n; i++) for (int k = 0; k < 2; k++) { g_quad[i][k] = ((float *)p)[i*2+k] + ((float *)o)[i*2+k]; g_quad[i][2+k] = ((float *)s)[i*2+k]; g_quad[i][4+k] = 512 * ((float *)uv)[i*2+k]; g_quad[i][6+k] = 512 * ((float *)us)[i*2+k]; } }
static int Text(const char *t) { int n = 0; for (int i = 0; i < g_txts; i++) n += !strcmp(g_txt[i].text, t); return n; }
static int Colored(int place, DWORD c) { int n = 0; for (int i = 0; i < g_txts; i++) if ((g_txt[i].id - 0x868) % 12 == place) { if (g_txt[i].color != c) return 0; n++; } return n; }
static void TestCorner(HMODULE px)
{
    int (*Find)(void) = (void *)GetProcAddress(px, "FindList"); void (*Pick)(int) = (void *)GetProcAddress(px, "TestSetPick");
    void (*Draw)(int) = (void *)0x5903a7a0; static BYTE pub[0x3000]; *(int *)(pub + 0x28) = 1280; *(int *)(pub + 0x2c) = 720;
    PutP(0x5906b628, (void *)ListRec); PutP(*(DWORD *)0x5905929c, (void *)RecBoxes); PutP(0x5b5d6474, pub);
    Stub(0x5905919e); Stub(0x59059198); Stub(0x590592b2); Stub(0x590592a6); Stub(0x59018be0); Stub(0x5902b730);
    WORD *e = (WORD *)0x5b5645e4; memset(e, 0, 144); *(DWORD *)0x5b561104 |= 0x200000;
    static const int place[3] = { 0, 1, 11 }, key[3] = { 1, 2, 12 };
    for (int i = 0; i < 3; i++) { WORD *x = e + 6 * place[i]; x[0] = (WORD)key[i]; x[1] = (WORD)(i == 1 ? 5 : 1); *(DWORD *)(x + 4) = 1; }
    void (*Prompts)(int) = (void *)GetProcAddress(px, "TestPrompts"); Prompts(0);
    Draw(1); const int before = g_txts, boxes = g_boxes, fs = Text("F"); static float plain[64][8]; memcpy(plain, g_quad, sizeof plain);
    Check(Find && Find() == 1, "the corner list of this game version is recognised");
    g_txts = 0; Pick(0); Draw(1); int ok = 1; for (int i = 0; i < g_boxes; i++) ok &= g_box[i] == ~0u;
    Check(g_txts == before && g_boxes == boxes && boxes == 4 && Colored(0, ~0u) && Colored(1, ~0u) && Colored(11, ~0u) && ok, "nothing chosen: the list looks as it always did");
    g_txts = 0; Pick(2); Draw(1); printf("      %d texts, boxes %08lx %08lx %08lx %08lx\n", g_txts, g_box[0], g_box[1], g_box[2], g_box[3]);
    Check(g_txts == before && Colored(1, 0xff60ff60) >= 4 && Colored(0, 0xff707070) && Colored(11, 0xff707070), "second chosen: green text, the others grey");
    Check(g_box[0] == 0xff707070 && g_box[1] == ~0u && g_box[2] == 0xff707070 && g_box[3] == ~0u, "second chosen: only the other boxes are darker");
    g_txts = 0; Pick(12); Draw(1); Check(g_box[0] == 0xff707070 && g_box[1] == 0xff707070 && g_box[2] == ~0u && Colored(11, 0xff60ff60), "place 12 (take all) chosen: third box");
    g_txts = 0; Pick(0); Draw(1); Check(g_box[0] == ~0u && g_box[1] == ~0u && g_box[2] == ~0u && Colored(0, ~0u), "and back to normal");
    Check(fs == 3 && Text("F") == 3 && !memcmp(plain, g_quad, sizeof plain), "ButtonPrompts=0: F1, F2 and F12 as the game draws them");

    Prompts(1); g_txts = 0; Pick(0); Draw(1); int at = -1; for (int i = 0; i < g_txts; i++) if (!strcmp(g_txt[i].text, "Hold RB")) at = i;
    Check(Text("Hold RB") == 1 && !Text("F") && !Text("2") && at >= 0 && g_txt[at].color == ~0u && g_txt[at].flags == 0x22, "Hold RB once, no F and no numbers"); Check(Text("5") == 1, "the amount is still there");
    Check(g_boxes == 13 && !memcmp(g_quad[12], plain[3], 32), "three boxes in four pieces, the end of the frame as it was");
    ok = 1; for (int i = 0; i < 3; i++) { float area = 0; for (int j = 0; j < 4; j++) { float *q = g_quad[i*4+j], *w = plain[i]; area += q[2] * q[3]; ok &= q[0] >= w[0] && q[1] >= w[1] && q[0] + q[2] <= w[0] + w[2] + 0.01f && q[1] + q[3] <= w[1] + w[3] + 0.01f && Near(q[2], q[6]) && Near(q[3], q[7]);
        ok &= q[5] < 499 || (q[4] + q[6] - w[4] <= 34.1f) || q[4] - w[4] >= 52; } ok &= Near(area, plain[i][2] * plain[i][3]); }
    Check(ok, "the pieces cover each box exactly, and the tab with the number is not among them");
    g_txts = 0; Pick(2); Draw(1); ok = 1; for (int j = 0; j < 4; j++) ok &= g_box[j] == 0xff707070 && g_box[4+j] == ~0u && g_box[8+j] == 0xff707070;
    Check(ok && g_box[12] == ~0u && Colored(1, 0xff60ff60) >= 2 && Text("Hold RB") == 1, "second chosen: all its pieces stay bright"); Pick(0);
    if (getenv("QUADS")) for (int i = 0; i < g_boxes; i++) { float *q = g_quad[i]; printf("Q %g %g %g %g %g %g %g %g %08lx\n", q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], g_box[i]); }
    memset(e, 0, 144); *(DWORD *)0x5b561104 &= ~0x200000u; PutBack();
}

/* The camera at a car, by the real code of game.dll with the real sums of vital.dll. Only the
 * world is fake: no walls, and a car that is a block of memory. */
static BYTE g_cam; static float g_car[0x1300 / 4];
static BYTE __cdecl FakeCam(BYTE w) { return w == 1 ? g_cam : 0; }
static int __cdecl FakeFocus(int s) { return s == 4 ? 7 : 0; }
static int __cdecl FakeAnim(int e, float *a, float *b, void *c, int d, void *f) { (void)e; (void)c; (void)d; (void)f; memcpy(a, g_car + 8, 12); memcpy(b, g_car + 11, 12); return 1; }
static int __cdecl FakeTrace(float *a, float *d, float dist, void *t, short *i, int n, int *x, int y, int z) { (void)a; (void)d; (void)i; (void)n; (void)x; (void)y; (void)z; ((float *)t)[4] = dist; return 0; }
static void TestCarLook(HMODULE px)
{
    HMODULE v = GetModuleHandleA("vital.dll"); if (!v) v = LoadLibraryExA("vital.dll", NULL, DONT_RESOLVE_DLL_REFERENCES);
    BYTE *g = (BYTE *)LoadLibraryExA("game.dll", NULL, DONT_RESOLVE_DLL_REFERENCES);
    int (*Fix)(void) = (void *)GetProcAddress(px, "FixCarLook"); void (*Look)(float, float) = (void *)GetProcAddress(px, "TestLookAt");
    if (g != (BYTE *)0x62000000 || !v) { printf("game %p vital %p\n", (void *)g, (void *)v); Check(0, "game.dll and vital.dll loaded for the camera test"); return; }
    IMAGE_IMPORT_DESCRIPTOR *d = (void *)(g + ((IMAGE_NT_HEADERS *)(g + ((IMAGE_DOS_HEADER *)g)->e_lfanew))->OptionalHeader.DataDirectory[1].VirtualAddress);
    DWORD old;
    for (; d->Name; d++) if (!_stricmp((char *)g + d->Name, "vital.dll")) {
        DWORD *n = (DWORD *)(g + d->OriginalFirstThunk); void **t = (void **)(g + d->FirstThunk);
        for (; *n; n++, t++) { VirtualProtect(t, 4, PAGE_READWRITE, &old); *t = (void *)GetProcAddress(v, *n & 0x80000000 ? (char *)(ULONG_PTR)(*n & 0xffff) : (char *)g + *n + 2); }
    }
    *(void **)0x620e9314 = (void *)FakeCam; *(void **)0x620e92fc = (void *)FakeFocus; *(void **)0x620e95f8 = (void *)FakeAnim; *(void **)0x620e92c0 = (void *)FakeTrace;
    /* the mod asks vital.dll itself */
    BYTE *cg = (BYTE *)GetProcAddress(v, "?XCameraGet@@YAEE@Z"); VirtualProtect(cg, 16, PAGE_EXECUTE_READWRITE, &old); cg[0] = 0xe9; *(LONG *)(cg + 1) = (LONG)((BYTE *)FakeCam - cg - 5);
    void (*Focus)(void *) = (void *)GetProcAddress(px, "TestFocusFn"); Focus((void *)FakeFocus);
    *(float *)GetProcAddress(v, "?dFrameTime@@3MA") = 0.016f;
    float *car = g_car; BYTE *c = (BYTE *)car; *(short *)(c + 0x14) = 7;
    void (__attribute__((thiscall)) *view)(void *, float *, float *) = (void *)(g + 0x2bfe0);
    float p[3], a[3], b[3], q[3];
#define CAR(P, Y, R) (car[8] = 1000, car[9] = 50, car[10] = 2000, car[11] = P, car[12] = Y, car[13] = R)
    g_cam = 0; CAR(0.2f, 0.7f, 0.1f); view(car, p, a);
    Check(Near(a[0], -0.2f) && Near(a[1], -0.7f) && Near(a[2], -0.1f), "car, inside: the game's own view");
    Check(Fix() == 1, "the car camera of this game version is recognised");
    Look(0.5f, 0.3f); view(car, q, b); Check(!memcmp(a, b, 12) && !memcmp(p, q, 12), "car, inside: the view is never turned");

    /* chase: driving forward, the camera has come to rest behind the car */
    g_cam = 1; CAR(0, 0.7f, 0); car[0xc88 / 4] = 5; *(int *)(c + 0xc6c) = 1; car[0x1170 / 4] = 600; car[0xfc8 / 4] = 700; car[0x1174 / 4] = 1.5f; car[0x110c / 4] = 100;
    Look(0, 0); for (int i = 0; i < 600; i++) view(car, p, a);
    const float bx = p[0] - 1000, bz = p[2] - 2000; float dist = sqrtf(bx * bx + bz * bz);
    printf("      chase: camera %.0f,%.0f,%.0f from the car, view %.2f,%.2f\n", bx, p[1] - 50, bz, a[0], a[1]);
    Check(dist > 100 && fabsf(bx / dist + sinf(0.7f)) < 0.05f && fabsf(bz / dist + cosf(0.7f)) < 0.05f, "car, chase: the game puts the camera behind the car");
    Look(1, 0); view(car, q, b); float t = remainderf(a[1] - b[1], 6.2831853f);
    Check(fabsf(t - 1) < 0.02f, "car, chase: right looks right");
    const float cx = q[0] - 1000, cz = q[2] - 2000, d2 = sqrtf(cx * cx + cz * cz);
    Check(fabsf(d2 - dist) < dist * 0.02f && fabsf(cx / d2 + sinf(1.7f)) < 0.05f && fabsf(cz / d2 + cosf(1.7f)) < 0.05f, "car, chase: the camera goes round the car at the same distance");
    Look(0, -0.5f); view(car, q, b); Check(q[1] > p[1] + 50 && fabsf(remainderf(b[0] - a[0], 6.2831853f) + 0.5f) < 0.02f, "car, chase: down raises the camera and looks down");
    Look(0, 0); view(car, q, b); Check(fabsf(q[0] - p[0]) < 1 && fabsf(q[2] - p[2]) < 1 && fabsf(b[1] - a[1]) < 0.01f, "car, chase: and back where it was");
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 2 || !SetCurrentDirectoryA(argv[1])) return 2;
    SetDllDirectoryA(argv[1]);
    char path[MAX_PATH]; GetFullPathNameA("Xenus.exe", MAX_PATH, path, NULL);
    X = (BYTE *)LoadLibraryExA(path, NULL, DONT_RESOLVE_DLL_REFERENCES);
    HMODULE ve = LoadLibraryA("verender2.dll"), dx = LoadLibraryA("DX8RENDER.dll");
    HMODULE px = GetModuleHandleA("DINPUT.dll");
    if (!ve || !dx || !px || X != (BYTE *)0x59000000) { printf("not loaded: %p %p %p %p (%lu)\n", (void *)ve, (void *)dx, (void *)px, (void *)X, GetLastError()); return 2; }
    Fill(); Import(NULL, NULL);
    int (*Install)(float, int) = (void *)GetProcAddress(px, "HudInstall");
    void (*Real)(const char *, Fn) = (void *)GetProcAddress(px, "HudTestReal");
    void (*Screen)(BYTE *) = (void *)GetProcAddress(px, "HudTestScreen");
    BYTE *(*View)(void) = (void *)GetProcAddress(px, "HudTestView");
    int (*FindTalk)(void) = (void *)GetProcAddress(px, "FindTalk"); Check(FindTalk && FindTalk() == 1, "the answer list of this game version is recognised");
    TestScreens(px);
    TestPopupAnswers(px);
    TestCarLook(px); TestBarReal(px); TestSaveName(px); TestQuestKey(px); TestCorner(px);
    const char *(*State)(void) = (void *)GetProcAddress(px, "HudTestState");
    Fn real = (Fn)(void *)GetProcAddress(ve, "HUD_AddObject_Text");

    /* leave the game alone */
    Check(!Install(1, 0) && Import("verender2.dll", "HUD_AddObject_Text") == real, "scale 1 changes nothing");
    DWORD old; VirtualProtect(X + 0x5765b, 1, PAGE_EXECUTE_READWRITE, &old); X[0x5765b] ^= 1;
    Check(!Install(2, 0) && Import("verender2.dll", "HUD_AddObject_Text") == real, "another version of the game is left alone");
    X[0x5765b] ^= 1;

    /* the same objects without and with scale */
    float pos[2] = { 100, 50 }, one[2] = { 1, 0.5f }, id[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    float qp[4] = { 10, 20, 300, 400 }, qo[4] = { 1, 2, 3, 4 }, qs[4] = { 30, 40, 50, 60 }, uv[4] = { 0 }, us[4] = { 1, 1, 1, 1 };
    WORD mat[2] = { 0, 0 }, li[4] = { 0, 1, 1, 2 }; DWORD col[2] = { ~0u, 0xff112233 }; float lv[21] = { 5, 6, 0, 1, 0, 0, 0, 7, 8, 0, 1, 0, 0, 0, 9, 10 };
    for (int s = 0; s < 2; s++) {
        int b = 2000 + s * 10;
        if (s) {
            Check(Install(2, 1), "installs on these game files"); printf("      %s\n", State());
            static BYTE pub[0x3000]; *(int *)(pub + 0xc) = *(int *)(pub + 0x28) = 2560; *(int *)(pub + 0x10) = *(int *)(pub + 0x2c) = 1440; Screen(pub);
            BYTE *v = View();
            Check(*(int *)(v + 0xc) == 1280 && *(int *)(v + 0x10) == 720 && *(int *)(v + 0x28) == 1280 && *(int *)(v + 0x2c) == 720, "2560x1440 at scale 2 looks like 1280x720");
        }
        Import("verender2.dll", "HUD_AddObject_Text")(b, 2, pos, "Press K to talk", 1, -1, 0x21, one);
        Import("verender2.dll", "HUD_AddObject_Quads")(b + 1, 2, 2, qp, qo, qs, uv, us, mat, col);
        Import("verender2.dll", "HUD_AddObject_Lines")(b + 2, 2, pos, 2, 3, li, lv, 0);
        Import("verender2.dll", "HUD_AddObject_Model")(b + 3, 2, pos, id, 5, -1);
    }
    BYTE *a = Object(2000), *c = Object(2010);
    Check(Near(F(a, 8), 100) && Near(F(c, 8), 200) && Near(F(c, 0xc), 100), "text position doubles");
    Check(Near(F(a, 0x50), 1) && Near(F(c, 0x50), 2) && Near(F(c, 0x54), 1), "text size doubles");
    Check(!strcmp(*(char **)(c + 0x44), "Press K to talk") && *(int *)(c + 0x10) == -1 && *(int *)(c + 0x48) == 0x21, "text, colour and alignment kept");
    float *q = *(float **)(Object(2001) + 0x54), *r = *(float **)(Object(2011) + 0x54); int ok = 1, same = 1;
    for (int i = 0; i < 8; i++) { ok &= Near(r[i*7], 2 * q[i*7]) && Near(r[i*7+1], 2 * q[i*7+1]); same &= !memcmp(r + i*7 + 2, q + i*7 + 2, 20); }
    Check(ok && Near(q[0], 11) && Near(q[1], 22), "images: position and size double"); Check(same, "images: colour and texture kept");
    q = *(float **)(Object(2002) + 0x4c); r = *(float **)(Object(2012) + 0x4c); ok = 1;
    for (int i = 0; i < 3; i++) ok &= Near(r[i*7], 2 * q[i*7]) && Near(r[i*7+1], 2 * q[i*7+1]);
    Check(ok && Near(q[0], 105), "lines double");
    a = Object(2003); c = Object(2013);
    Check(Near(F(c, 8), 200) && Near(F(c, 0xc), 100) && Near(F(a, 0x40), 1) && Near(F(c, 0x40), 2) && Near(F(c, 0x54), 2) && Near(F(c, 0x68), 2) && Near(F(c, 0x7c), 1) && *(int *)(c + 0x80) == 5, "3D models double");
    Check(pos[0] == 100 && qp[0] == 10 && qs[1] == 40 && lv[0] == 5 && id[0] == 1, "the game's own numbers are not changed");

    /* direct drawing, by the game's own code for a filled rectangle */
    Real("Render_DrawIndexedTriangles_2D", (Fn)RecTri); Real("Render_DrawLines_2D", (Fn)RecLines); Real("Render_DrawIndexedLines_2D", (Fn)RecIdx);
    Real("Render_DrawTextScaled", (Fn)RecText); Real("Render_CreateFont", (Fn)RecFont); Real("Render_GetTextExtent", (Fn)RecExt);
    WORD tri[8] = { 0, 1, 2, 0, 0, 2, 3, 0 }; float sq[28] = { 0 }; sq[14] = 640; sq[15] = 360; sq[21] = 7;
    Import("DX8RENDER.dll", "Render_DrawIndexedTriangles_2D")(2, tri, sq, 1);
    Check(g_n == 4 && Near(g_v[14], 1280) && Near(g_v[15], 720) && Near(g_v[21], 14) && sq[14] == 640, "direct images double");
    Import("DX8RENDER.dll", "Render_DrawLines_2D")(1, lv, 0); Check(g_n == 2 && Near(g_v[7], 14) && Near(g_v[8], 16), "direct lines double");
    Import("DX8RENDER.dll", "Render_DrawIndexedLines_2D")(2, li, lv, 0, 0); Check(g_n == 3 && Near(g_v[14], 18), "direct indexed lines double");

    /* fonts: made twice as large, so drawn at scale 1 */
    int font = 0, z[2]; Import("DX8RENDER.dll", "Render_CreateFont")(&font, "Verdana", 7, 700);
    Check(g_size == 14, "font made at double size");
    ((void (__cdecl *)(int, float, float, const char *))Import("DX8RENDER.dll", "Render_DrawText"))(font, 30, 40, "x");
    Check(Near(g_t[0], 60) && Near(g_t[1], 80) && Near(g_t[2], 1) && Near(g_t[3], 1), "text drawn sharp at double size");
    Import("DX8RENDER.dll", "Render_GetTextExtent")(font, "x", z); Check(z[0] == 101 && z[1] == 19, "text measured in the game's own pixels");
    int large = 0; Import("DX8RENDER.dll", "Render_CreateFont")(&large, "Verdana", 25, 700); Check(g_size >= 25 && g_size < 50, "a large font stays within its texture");
    ((void (__cdecl *)(int, float, float, const char *))Import("DX8RENDER.dll", "Render_DrawText"))(large, 0, 0, "x"); Check(Near(g_t[2] * g_size, 50), "and is stretched to the right size");
    ((void (__cdecl *)(int, float, float, const char *))Import("DX8RENDER.dll", "Render_DrawText"))(77, 30, 40, "x");
    Check(Near(g_t[2], 2), "a font made earlier is stretched instead");

    /* mouse: verender2 gets our function, which passes the game's coordinates on */
    Import("verender2.dll", "VE_SetCallBack")(9, RecMsg);
    int (__cdecl *msg)(HWND, UINT, WPARAM, LPARAM) = *(void **)0x69073a24;
    msg(0, WM_LBUTTONDOWN, 1, MAKELPARAM(2000, 1000)); Check(LOWORD(g_lp) == 1000 && HIWORD(g_lp) == 500, "mouse position halved");
    msg(0, WM_KEYDOWN, 'K', 0x250001); Check(g_lp == 0x250001, "key presses not touched");

    static const int res[][4] = { { 1280, 720, 1067, 600 }, { 1920, 1080, 1067, 600 }, { 800, 600, 800, 600 }, { 3840, 2160, 1920, 1080 }, { 0, 0, 0, 0 } };
    for (int i = 0; i < 5; i++) {
        static BYTE p[0x3000]; *(int *)(p + 0xc) = *(int *)(p + 0x28) = res[i][0]; *(int *)(p + 0x10) = *(int *)(p + 0x2c) = res[i][1]; Screen(p);
        char t[80]; int w = *(int *)(View() + 0xc), h = *(int *)(View() + 0x10);
        snprintf(t, sizeof t, "screen %dx%d looks like %dx%d", res[i][0], res[i][1], w, h); Check(w == res[i][2] && h == res[i][3], t);
    }
    printf("%d passed, %d failed\n", g_pass, g_fail);
    ExitProcess(g_fail != 0);
}
