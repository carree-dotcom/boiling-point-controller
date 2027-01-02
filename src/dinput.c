/*
 * Boiling Point: Road to Hell - Xbox controller mod
 *
 * A proxy DINPUT.dll. The engine (vital.dll) imports exactly one function from
 * DINPUT.dll, DirectInputCreateA, so a DLL with that name in the game folder is
 * loaded instead of the Windows one. It forwards to the real DLL and adds:
 *
 *   - right stick, triggers, bumpers -> merged into the DirectInput mouse state
 *   - left stick                     -> a virtual DirectInput joystick, read by
 *                                       the engine's own (dormant) joystick code
 *   - all other buttons              -> key presses through SendInput
 *
 * What the controller does depends on what the engine is doing (see "game mode"):
 * on foot, in a vehicle (triggers are throttle and brake) or in a menu (stick and
 * D-pad move the Windows cursor, which is what the game's menus use).
 *
 * No game file is modified.
 *
 * Two builds: DINPUT.dll, as above and with HUD scaling, and controller.asi (BPC_ASI), a plugin
 * for an ASI loader without HUD scaling (that is hudscale.asi, see hudscale.c).
 */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define DIRECTINPUT_VERSION 0x0700
#include <windows.h>
#include <dinput.h>
#include <xinput.h>
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>

/* ---- configuration ----------------------------------------------------- */

/* ACT_STANCE: code 1 = crouch on / off, 2 = prone on / off.
 * ACT_LOOT: an entry of the list in the bottom right corner, only while it is there. Code 0 =
 * take everything, or the second entry at a vehicle (the trunk); 3, 4 = that entry at a vehicle.
 * ACT_BAR: choose from the quick select bar while held, only in [Hold].
 * ACT_LIST: choose from the list in the bottom right corner while held, only in [Hold]. */
enum { ACT_NONE, ACT_KEY, ACT_MOUSE, ACT_WHEEL, ACT_STANCE, ACT_LOOT, ACT_BAR, ACT_LIST };
typedef struct { int type, code; } Action;

enum { B_A, B_B, B_X, B_Y, B_LB, B_RB, B_LT, B_RT, B_BACK, B_START, B_L3, B_R3,
       B_UP, B_DOWN, B_LEFT, B_RIGHT, B_COUNT };

enum { MODE_FOOT, MODE_VEHICLE, MODE_MENU, MODE_TALK, MODE_COUNT };
static const char *const kModeName[MODE_COUNT] = { "on foot", "vehicle", "menu", "conversation" };
static const char *const kSection[MODE_COUNT] = { "Buttons", "Vehicle", "Menu", "Conversation" };

/* Defaults per mode. NULL = same as [Buttons]. */
static const struct { const char *name, *def[MODE_COUNT]; WORD mask; } kButtons[B_COUNT] = {
    { "A", { "SPACE", "Q", "MOUSE1", "ENTER" }, XINPUT_GAMEPAD_A },
    { "B", { "CROUCH", "Z", "ESC", "ESC" }, XINPUT_GAMEPAD_B },
    { "X", { "R", "SPACE", "MOUSE2", "NONE" }, XINPUT_GAMEPAD_X },
    { "Y", { "ENTER", NULL, "ENTER", "ENTER" }, XINPUT_GAMEPAD_Y },
    { "LB", { "WHEELDOWN", "MOUSE2", "WHEELDOWN", "NONE" }, XINPUT_GAMEPAD_LEFT_SHOULDER },
    { "RB", { "WHEELUP", "MOUSE1", "WHEELUP", "NONE" }, XINPUT_GAMEPAD_RIGHT_SHOULDER },
    { "LT", { "MOUSE2", "NONE", "NONE", "NONE" }, 0 },
    { "RT", { "MOUSE1", "NONE", "NONE", "NONE" }, 0 },
    { "Back", { "O", NULL, "O", "NONE" }, XINPUT_GAMEPAD_BACK },
    { "Start", { "ESC", NULL, "ESC", "ESC" }, XINPUT_GAMEPAD_START },
    { "L3", { "SHIFT", "R", "NONE", "NONE" }, XINPUT_GAMEPAD_LEFT_THUMB },
    { "R3", { "F", NULL, "NONE", "NONE" }, XINPUT_GAMEPAD_RIGHT_THUMB },
    { "DpadUp", { "I", NULL, "NONE", "NONE" }, XINPUT_GAMEPAD_DPAD_UP },
    { "DpadDown", { "M", NULL, "NONE", "NONE" }, XINPUT_GAMEPAD_DPAD_DOWN },
    { "DpadLeft", { "F7", NULL, "NONE", "NONE" }, XINPUT_GAMEPAD_DPAD_LEFT },
    { "DpadRight", { "F8", NULL, "NONE", "NONE" }, XINPUT_GAMEPAD_DPAD_RIGHT },
};

/* On foot: what a button does when held for HoldTime. NULL = nothing special. */
static const char *const kHold[B_COUNT] = { [B_LB] = "WEAPONBAR", [B_RB] = "ACTIONS", [B_X] = "0", [B_B] = "PRONE", [B_Y] = "TAKEALL",
    [B_UP] = "VEHICLE3", [B_DOWN] = "VEHICLE4" };
/* While Back is held, on foot and in vehicles. NULL = the button's normal action. */
static const char *const kLayer[B_COUNT] = {
    [B_A] = "K", [B_B] = "B", [B_X] = "V", [B_Y] = "L", [B_LB] = "F9", [B_RB] = "F10", [B_R3] = "F11",
    [B_UP] = "P", [B_DOWN] = "TAB", [B_LEFT] = "J", [B_RIGHT] = "H" };
/* While the quest log is open. NULL = as in other menus. */
static const char *const kQuest[B_COUNT] = { [B_X] = "DELETE" };

typedef struct {
    int enabled, analogMove, invertY, log, menuCursor, vehicleTriggers, prompts, backLayer, popupButtons, saveName, holdAim, walkAim;
    float lookX, lookY, lookCurve, dzLeft, dzRight, trigger, moveCurve, strafeScale;
    float carLook, carLookBack;
    float cursorSpeed, dpadSpeed, mapSpeed, dzTrigger, holdTime;
    Action map[MODE_COUNT][B_COUNT], hold[B_COUNT], layer[B_COUNT], quest[B_COUNT];
} Config;

static Config g_cfg;                    /* guarded by g_lock */
static CRITICAL_SECTION g_lock;
static char g_iniPath[MAX_PATH], g_logPath[MAX_PATH];
static FILETIME g_iniTime;

static void Log(const char *fmt, ...)
{
    if (!g_cfg.log) return;
    FILE *f = fopen(g_logPath, "a");
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a);
    fputc('\n', f);
    fclose(f);
}

static Action ParseAction(const char *s)
{
    static const struct { const char *n; int type, code; } names[] = {
        { "NONE", ACT_NONE, 0 },
        { "MOUSE1", ACT_MOUSE, 0 }, { "MOUSE2", ACT_MOUSE, 1 }, { "MOUSE3", ACT_MOUSE, 2 },
        { "WHEELUP", ACT_WHEEL, 1 }, { "WHEELDOWN", ACT_WHEEL, -1 },
        { "SPACE", ACT_KEY, VK_SPACE }, { "ENTER", ACT_KEY, VK_RETURN },
        { "ESC", ACT_KEY, VK_ESCAPE }, { "TAB", ACT_KEY, VK_TAB },
        { "SHIFT", ACT_KEY, VK_SHIFT }, { "CTRL", ACT_KEY, VK_CONTROL },
        { "ALT", ACT_KEY, VK_MENU }, { "BACKSPACE", ACT_KEY, VK_BACK },
        { "UP", ACT_KEY, VK_UP }, { "DOWN", ACT_KEY, VK_DOWN },
        { "LEFT", ACT_KEY, VK_LEFT }, { "RIGHT", ACT_KEY, VK_RIGHT },
        { "PAGEUP", ACT_KEY, VK_PRIOR }, { "PAGEDOWN", ACT_KEY, VK_NEXT },
        { "HOME", ACT_KEY, VK_HOME }, { "END", ACT_KEY, VK_END },
        { "INSERT", ACT_KEY, VK_INSERT }, { "DELETE", ACT_KEY, VK_DELETE },
        { "PAUSE", ACT_KEY, VK_PAUSE }, { "CROUCH", ACT_STANCE, 1 }, { "PRONE", ACT_STANCE, 2 }, { "TAKEALL", ACT_LOOT, 0 },
        { "VEHICLE3", ACT_LOOT, 3 }, { "VEHICLE4", ACT_LOOT, 4 }, { "WEAPONBAR", ACT_BAR, 0 }, { "ACTIONS", ACT_LIST, 0 },
        { "NUMPLUS", ACT_KEY, VK_ADD }, { "NUMMINUS", ACT_KEY, VK_SUBTRACT },
    };
    Action a = { ACT_NONE, 0 };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++)
        if (!lstrcmpiA(s, names[i].n)) { a.type = names[i].type; a.code = names[i].code; return a; }
    if (s[0] && !s[1]) {
        char c = s[0];
        if (c >= 'a' && c <= 'z') c -= 32;
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) { a.type = ACT_KEY; a.code = c; }
    } else if ((s[0] == 'F' || s[0] == 'f') && atoi(s + 1) >= 1 && atoi(s + 1) <= 12) {
        a.type = ACT_KEY; a.code = VK_F1 + atoi(s + 1) - 1;
    }
    if (a.type == ACT_NONE && s[0]) Log("config: unknown action '%s' ignored", s);
    return a;
}

/* Reads "key=value ; comment". */
static void IniStr(const char *sec, const char *key, const char *def, char *out, int n)
{
    GetPrivateProfileStringA(sec, key, def, out, n, g_iniPath);
    char *c = strchr(out, ';');
    if (c) *c = 0;
    for (int i = lstrlenA(out) - 1; i >= 0 && (out[i] == ' ' || out[i] == '\t'); i--) out[i] = 0;
}

static float IniF(const char *key, float def, float lo, float hi)
{
    char b[64], d[32];
    snprintf(d, sizeof d, "%g", def);
    IniStr("Controller", key, d, b, sizeof b);
    char *end;
    float v = strtof(b, &end);
    if (end == b || !(v == v)) v = def;
    return v < lo ? lo : v > hi ? hi : v;
}

/* Read once: the HUD cannot change size while the game runs. */
#ifndef BPC_ASI
static float HudScale(void) { return IniF("HudScale", 1, 1, 4); }
#endif

static void LoadConfig(void)
{
    Config c;
    c.enabled     = IniF("Enabled", 1, 0, 1) != 0;
    c.log         = (int)IniF("Log", 1, 0, 2);
    c.analogMove  = IniF("AnalogMovement", 1, 0, 1) != 0;
    c.lookX       = IniF("LookSpeedX", 900, 0, 20000);
    c.lookY       = IniF("LookSpeedY", 600, 0, 20000);
    c.lookCurve   = IniF("LookCurve", 1.8f, 0.5f, 5);
    c.moveCurve   = IniF("MoveCurve", 1.0f, 0.5f, 5);
    c.strafeScale = IniF("StrafeScale", 0.7f, 0, 2);
    c.invertY     = IniF("InvertLookY", 0, 0, 1) != 0;
    c.dzLeft      = IniF("LeftDeadzone", 0.24f, 0, 0.9f);
    c.dzRight     = IniF("RightDeadzone", 0.20f, 0, 0.9f);
    c.trigger     = IniF("TriggerThreshold", 0.25f, 0.02f, 1);
    c.menuCursor  = IniF("MenuCursor", 1, 0, 1) != 0;
    c.cursorSpeed = IniF("CursorSpeed", 1.0f, 0, 10);
    c.dpadSpeed   = IniF("CursorSpeedDpad", 0.35f, 0, 10);
    c.mapSpeed    = IniF("MapSpeed", 700, 0, 5000);
    c.vehicleTriggers = IniF("VehicleTriggers", 1, 0, 1) != 0;
    c.carLook     = IniF("CarLookSpeed", 150, 0, 1000);
    c.carLookBack = IniF("CarLookReturn", 1, 0, 60);
    c.prompts     = IniF("ButtonPrompts", 1, 0, 1) != 0;
    c.backLayer   = IniF("BackLayer", 1, 0, 1) != 0;
    c.popupButtons = IniF("PopupButtons", 1, 0, 1) != 0;
    c.saveName = IniF("SaveName", 1, 0, 1) != 0;
    c.holdAim     = IniF("HoldToAim", 1, 0, 1) != 0;
    c.walkAim     = IniF("AimWhileWalking", 1, 0, 1) != 0;
    c.holdTime    = IniF("HoldTime", 0.35f, 0.1f, 2);
    c.dzTrigger   = IniF("ThrottleDeadzone", 0.12f, 0, 0.9f);
    g_cfg.log = c.log;
    for (int i = 0; i < B_COUNT; i++)
        for (int m = 0; m < MODE_COUNT; m++) {
            char b[64];
            const char *def = kButtons[i].def[m];
            IniStr(kSection[m], kButtons[i].name, def ? def : "", b, sizeof b);
            if (!def && !b[0]) c.map[m][i] = c.map[MODE_FOOT][i];
            else c.map[m][i] = ParseAction(b);
        }
    for (int i = 0; i < B_COUNT; i++) {
        char b[64];
        IniStr("Hold", kButtons[i].name, kHold[i] ? kHold[i] : "NONE", b, sizeof b);
        c.hold[i] = ParseAction(b);
        IniStr("BackLayer", kButtons[i].name, kLayer[i] ? kLayer[i] : "NONE", b, sizeof b);
        c.layer[i] = ParseAction(b);
        IniStr("QuestLog", kButtons[i].name, kQuest[i] ? kQuest[i] : "NONE", b, sizeof b);
        c.quest[i] = ParseAction(b);
    }
    EnterCriticalSection(&g_lock);
    g_cfg = c;
    LeaveCriticalSection(&g_lock);
}

static BOOL IniChanged(void)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExA(g_iniPath, GetFileExInfoStandard, &d)) return FALSE;
    if (!CompareFileTime(&d.ftLastWriteTime, &g_iniTime)) return FALSE;
    g_iniTime = d.ftLastWriteTime;
    return TRUE;
}

#ifndef BPC_ASI
#include "hud.c"
#endif

/* ---- game mode ----------------------------------------------------------- */

typedef void (__cdecl *kmEnable_t)(DWORD);
typedef int  (__cdecl *kmGetFlag_t)(DWORD);
typedef int  (__cdecl *clGetFocus_t)(int);
static kmEnable_t g_kmEnable;
static kmGetFlag_t g_kmGetFlag;
static clGetFocus_t g_clGetFocus;
typedef int *(__cdecl *kmConvertKey_t)(int);
static kmConvertKey_t g_kmConvertKey;   /* action number -> its key bindings */
static BYTE **g_clEnt;                  /* cl_ent[id], the engine's entity table */
static BYTE **g_svEnt;                  /* sv_ent[id], the same entities as the simulation has them */
#define KM_INPUT       0x01             /* game input on; every menu switches it off */
#define KM_INVERTMOUSE 0x04
#define KM_JOYSTICK    0x80
#define KM_JOY_X_STRAFE 0x100           /* X axis strafes instead of turning */
#define KM_JOY_Y_MOVE  0x200            /* Y axis walks instead of looking   */
#define FOCUS_INPUT 4                   /* clGetFocus slot: entity that gets the input */
#define ENT_TYPE 8                      /* offset of the four-letter entity type */
#define TAG(a, b, c, d) ((DWORD)(a) << 24 | (DWORD)(b) << 16 | (DWORD)(c) << 8 | (DWORD)(d))

static volatile LONG g_inVehicle;
static DWORD g_focusType;               /* game thread only: what the player controls */

static void HookKeyNames(HMODULE vital);
#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
int FixTextFit(void);

#include "talk.c"
#include "map.c"
#include "popup.c"
#include "questlog.c"
#include "savename.c"
#include "carlook.c"
#include "weapons.c"
#include "actions.c"
static volatile LONG g_polls;           /* counts the engine's input polls */
#include "aim.c"

static void FindEngine(void)
{
    HMODULE v = GetModuleHandleA("vital.dll");
    if (!v) { Log("vital.dll not found"); return; }
    g_kmEnable   = (kmEnable_t)(void *)GetProcAddress(v, "kmEnable");
    g_clGetFocus = (clGetFocus_t)(void *)GetProcAddress(v, "clGetFocus");
    g_clEnt      = (BYTE **)(void *)GetProcAddress(v, "?cl_ent@@3PAPAVt_entity@@A");
    g_svEnt      = (BYTE **)(void *)GetProcAddress(v, "?sv_ent@@3PAPAVt_entity@@A");
    if (!g_svEnt) Log("sv_ent not found, crouch and prone are counted");
    g_kmConvertKey = (kmConvertKey_t)(void *)GetProcAddress(v, "?kmConvertKey@@YAPAUt_KeyItem@@H@Z");
    g_kmGetFlag  = (kmGetFlag_t)(void *)GetProcAddress(v, "kmGetFlag");
    if (!FixTextFit()) Log("text fitting code not recognised, no button names on the controls screen");
    HookKeyNames(v);
    if (!FindTalk()) Log("answer list not recognised, no conversation mode");
    if (FixScreens() != 3) Log("map or answer labels not recognised (%d)", g_labelFixed | g_mapFixed << 1);
    if (!FindPopup()) Log("popups not recognised, A and B click and press Esc there");
    if (!FindSaveName()) Log("save screen not recognised, new saves need a keyboard");
    if (!FindQuestLog()) Log("quest log not recognised, no button to delete a quest");
    if (!FindList()) Log("corner list not recognised, ACTIONS does nothing");
    if (!g_kmGetFlag) Log("kmGetFlag not found, no menu mode");
    if (!g_clGetFocus || !g_clEnt) Log("clGetFocus or cl_ent not found, no vehicle mode");
}

static BOOL IsVehicle(DWORD type)
{
    switch (type) {
        case TAG('e','c','a','r'): case TAG('e','t','n','k'): case TAG('n','t','n','k'):
        case TAG('e','s','h','p'): case TAG('e','h','e','l'): case TAG('e','p','l','n'):
        case TAG('e','s','a','m'): return TRUE;
    }
    return FALSE;
}

/* The game keeps the player's stance as a number: 0 standing, 1 crouched, 2 prone. "Prone"
 * (Page Down) goes one down, "Upright" (Page Up) one up. "Crouch" (C) only works while it
 * is held. The offset is the same in the clean game and the Unofficial Patch. */
#define ENT_STANCE 0x1a1d5
#define ID_CROUCH  0x0b
#define ID_PRONE   0x2e
#define ID_UPRIGHT 0x2f
static volatile LONG g_stanceRead = -1; /* -1 = the player is not on foot */
static volatile LONG g_keyCrouch = 'C', g_keyProne = VK_NEXT, g_keyUpright = VK_PRIOR;

/* Looking at a container or a body, the game shows what is inside. F1 to F12 take one thing;
 * the last entry, always F12, takes everything. game.dll keeps the container's number (0 = no
 * list) and 12 entries of 12 bytes: key number, amount, item, in use. Their addresses come
 * from the function that handles the keys, which is the same in the clean and patched game.
 *
 * At a vehicle the same corner shows what you can do with it: F1 get in, F2 the trunk, and F3
 * and F4 when you carry something useful. Same kind of entries, 10 of them, and the vehicle's
 * number as a DWORD.
 *
 * Someone who does not trust you can be talked round there too: F1 fraud, F2 graft. The game
 * then uses the keys only for that, so TAKEALL and VEHICLE must not press them: F2 is the trunk
 * and graft. The button with ACTIONS chooses from all these lists, see actions.c. */
#define ID_F2      0x94
#define ID_TAKEALL 0x9e
static volatile LONG g_loot;            /* bit 0 = take all is there, bits 2 to 4 = that entry of a vehicle */
static volatile LONG g_keyLoot = VK_F12, g_keyVeh[3] = { VK_F2, VK_F3, VK_F4 };

/* Game thread only: game.dll can be replaced while a level loads. */
static void UpdateLoot(void)
{
    static int found = -1;
    const BYTE *g = (const BYTE *)(void *)GetModuleHandleA("game.dll");
    LONG loot = 0;
    if (g) {
        const BYTE *f = g + 0xbfe20;    /* cmp word [list],0; jne; xor eax,eax; ret; push edi; xor edi,edi; mov eax,entries */
        const IMAGE_NT_HEADERS *nt = (const void *)(g + ((const IMAGE_DOS_HEADER *)(const void *)g)->e_lfanew);
        const DWORD size = nt->OptionalHeader.SizeOfImage;
        int ok = size > 0xbfe20 + 21 && !memcmp(f, "\x66\x83\x3d", 3) && !memcmp(f + 7, "\x00\x75\x03\x33\xc0\xc3\x57\x33\xff\xb8", 10);
        if (ok) {
            const BYTE *list = *(const BYTE *const *)(const void *)(f + 3), *e = *(const BYTE *const *)(const void *)(f + 17);
            ok = list > g && list + 2 <= g + size && e > g && e + 12 * 12 <= g + size;
            if (ok && *(const WORD *)(const void *)list)
                for (int i = 0; i < 12; i++, e += 12)
                    if (*(const WORD *)(const void *)e == 12 && *(const DWORD *)(const void *)(e + 8)) loot |= 1;
        }
        const BYTE *v = g + 0xcd3c0;    /* sub esp,0x14; mov ecx,[vehicle]; ... mov edi,entries */
        if (ok) ok = size > 0xcd3c0 + 0x40 && !memcmp(v, "\x83\xec\x14\x8b\x0d", 5) && !memcmp(v + 0x37, "\xb9\x1e\x00\x00\x00\xbf", 6);
        if (ok) {
            const BYTE *veh = *(const BYTE *const *)(const void *)(v + 5), *e = *(const BYTE *const *)(const void *)(v + 0x3d);
            ok = veh > g && veh + 4 <= g + size && e > g && e + 10 * 12 <= g + size;
            if (ok && *(const DWORD *)(const void *)veh)
                for (int i = 0; i < 10; i++, e += 12) {
                    const WORD n = *(const WORD *)(const void *)e;
                    if (n >= 2 && n <= 4 && *(const DWORD *)(const void *)(e + 8)) loot |= 1 << n;
                }
        }
        const BYTE *open = (const BYTE *)(void *)GetProcAddress((HMODULE)(void *)g, "?auIsOpened@@YAHXZ");
        if (open && *open == 0xa1 && open[5] == 0xc3 && **(const int *const *)(const void *)(open + 1)) loot = 0;
        if (ok != found) { found = ok; Log(ok ? "loot list found" : "loot list not recognised, TAKEALL and VEHICLE do nothing"); }
    }
    g_loot = loot;
}

/* The key for an ACT_LOOT action, 0 if its entry is not on the screen. */
static int LootKey(int code)
{
    const LONG loot = g_loot;
    if (!code && (loot & 1)) return g_keyLoot;
    if (!code) code = 2;
    return loot >> code & 1 ? g_keyVeh[code - 2] : 0;
}

static void ReadBinding(int id, volatile LONG *key)
{
    const int *k = g_kmConvertKey(id);
    if (!k) return;
    if (k[2] > 0 && k[2] < 256) *key = k[2];
    else if (k[3] > 0 && k[3] < 256) *key = k[3];
}

/* Game thread only: entities can disappear while another thread looks at them.
 * The mounted gun ('evul') is left out, it has nothing to drive. */
static void UpdateVehicle(void)
{
    UpdateSpeech();
    UpdateLoot();
    LONG in = 0, stance = -1;
    const BYTE *player = NULL;
    if (g_clGetFocus && g_clEnt) {
        int id = g_clGetFocus(FOCUS_INPUT);
        const BYTE *e = id > 0 ? g_clEnt[id] : NULL;
        g_focusType = e ? *(const DWORD *)(e + ENT_TYPE) : 0;
        in = IsVehicle(g_focusType);
        /* The stance changes on the simulation's player; the one that is drawn never gets it. */
        const BYTE *s = g_svEnt && id > 0 && id < 0x1000 ? g_svEnt[id] : NULL;
        if (s && *(const DWORD *)(s + ENT_TYPE) == TAG('p','l','a','y')) player = s;
        if (!s) s = e;
        if (s && *(const DWORD *)(s + ENT_TYPE) == TAG('p','l','a','y') && s[ENT_STANCE] <= 2) stance = s[ENT_STANCE];
    }
    g_inVehicle = in;
    g_stanceRead = stance;
    AimUpdate(player);
}

static int GameMode(const Config *c)
{
    if (TalkState()) return MODE_TALK;
    if (c->menuCursor && g_kmGetFlag && !g_kmGetFlag(KM_INPUT)) return MODE_MENU;
    return c->vehicleTriggers && g_inVehicle ? MODE_VEHICLE : MODE_FOOT;
}

/* ---- button names in the game's texts -------------------------------------- */

/* kmGetHardkeyName turns a key code into the text the player sees, both on the
 * controls screen (Xenus.exe) and in help texts such as "Drive forwards: {1}"
 * (game.dll). Add the controller button there: "Space" becomes "Space or A". */
typedef int (__cdecl *KeyName_t)(int, char *);
static KeyName_t g_keyName;             /* the original function */
static BYTE *g_keyList;                 /* the engine's actions, 0x40 bytes each */
#define NAME_MAX 64                     /* text field on the controls screen */

/* Writes the button for a key: "A", "hold X" or "Back+A". Empty if there is none. */
static void PadName(int code, int mode, char *out, int size)
{
    static const char *const names[B_COUNT] = {
        "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "Back", "Start", "L3", "R3",
        "D-pad Up", "D-pad Down", "D-pad Left", "D-pad Right" };
    const char *found = NULL, *how = "";
    Action a = { ACT_KEY, code };
    int move = 0;                       /* 1 forward, 2 back, 0x28 left, 0x29 right */
    int stance = code == g_keyCrouch ? 1 : code == g_keyProne ? 2 : 0;

    out[0] = 0;
    if (code == -1 || code == 0) return;
    if (code <= -2 && code >= -4) { a.type = ACT_MOUSE; a.code = -2 - code; }
    else if (code == -6 || code == -7) { a.type = ACT_WHEEL; a.code = code == -6 ? 1 : -1; }
    else if (code < 0) return;

    EnterCriticalSection(&g_lock);
    if (g_cfg.enabled && g_cfg.prompts) {
        if (!g_cfg.analogMove) move = code == 'W' ? 1 : code == 'S' ? 2 : code == 'A' ? 0x28 : code == 'D' ? 0x29 : 0;
        else for (const int *k = (const int *)g_keyList; k && k[0]; k += 0x10)
            if (k[2] == code && (k[0] == 1 || k[0] == 2 || k[0] == 0x28 || k[0] == 0x29)) move = k[0];
        if (move) found = mode == MODE_VEHICLE && move <= 2 ? (move == 1 ? "RT" : "LT") : "LS";
        const Action *maps[] = { g_cfg.map[mode], mode == MODE_FOOT ? g_cfg.hold : NULL, g_cfg.backLayer ? g_cfg.layer : NULL };
        static const char *const prefix[] = { "", "hold ", "Back+" };
        for (int m = 0; m < 3 && !found; m++)
            for (int i = 0; i < B_COUNT && maps[m] && !found; i++) {
                const Action b = maps[m][i];
                if (m == 2 && i == B_BACK) continue;
                if ((b.type == a.type && b.code == a.code) || (stance && b.type == ACT_STANCE && b.code == stance)
                    || (b.type == ACT_LOOT && !b.code && code == g_keyLoot)) { found = names[i]; how = prefix[m]; }
            }
    }
    LeaveCriticalSection(&g_lock);
    if (found) snprintf(out, size, "%s%s", how, found);
}

/* The help text for a vehicle is made while the player is still getting in. Its caller,
 * tutorialShow(type), knows which vehicle it is about. */
static int (__cdecl *g_tutorialShow)(DWORD);
static DWORD g_tutorial;
static int __cdecl TutorialHook(DWORD type)
{
    g_tutorial = type;
    int r = g_tutorialShow(type);
    g_tutorial = 0;
    return r;
}
/* The controls screen shrinks a key name until it fits its column: scale *= sqrt(fit),
 * until fit >= 1. Rounding can leave fit just below 1 for good, and the game hangs.
 * The game's own names seldom need shrinking, "Left Mouse Button or RT" does. Let the
 * loop compare with 0.999 instead: every step then shrinks the text noticeably, and the
 * loop's own lower limit (scale 0.1) ends it in any case. */
static int g_fitFixed;
#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
int FixTextFit(void)
{
    static const float enough = 0.999f;
    BYTE *x = (BYTE *)(void *)GetModuleHandleA("Xenus.exe");
    MEMORY_BASIC_INFORMATION mi;
    DWORD old;
    if (g_fitFixed || !x) return g_fitFixed;
    BYTE *f = x + 0xfea0;               /* fcom [1.0f]; fnstsw ax; test ah,1; jne loop */
    const float *one = (const float *)(void *)(x + 0x6ca5c);
    if (!VirtualQuery(f, &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))
        || !VirtualQuery(one, &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    if (memcmp(f, "\xd8\x15", 2) || *(const float **)(void *)(f + 2) != one || *one != 1.0f
        || memcmp(f + 6, "\xdf\xe0\xf6\xc4\x01\x0f\x85\x36\xff\xff\xff", 11)) return 0;
    if (!VirtualProtect(f, 6, PAGE_EXECUTE_READWRITE, &old)) return 0;
    *(const float **)(void *)(f + 2) = &enough;
    VirtualProtect(f, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), f, 6);
    return g_fitFixed = 1;
}

static int __cdecl KeyNameHook(int code, char *out)
{
    int r = g_keyName(code, out);
    const void *from = __builtin_return_address(0);
    if (!r || !out[0] || !g_padOn) return r;
    /* The controls screen lists the buttons on foot; help texts follow the player. */
    int mode = MODE_FOOT;
    HMODULE m = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, from, &m);
    if (m == GetModuleHandleA("Xenus.exe")) {
        if (!g_fitFixed) return r;      /* a longer name could hang the game */
    } else {
        UpdateVehicle();
        if (g_cfg.vehicleTriggers && (g_inVehicle || IsVehicle(g_tutorial))) mode = MODE_VEHICLE;
    }
    char pad[32];
    PadName(code, mode, pad, sizeof pad);
    int n = lstrlenA(out);
    if (pad[0] && n + 4 + lstrlenA(pad) < NAME_MAX) {
        lstrcpyA(out + n, " or ");
        lstrcpyA(out + n + 4, pad);
    }
    if (g_cfg.log > 1) Log("name %d (%s): %s", code, kModeName[mode], out);
    return r;
}

/* Redirects a function in memory. Its first instructions must be exactly the five bytes
 * a jump needs; if they differ, this is another engine version: leave it alone.
 * Returns a way to call the original. */
static void *Redirect(BYTE *f, const char *expect, void *to)
{
    DWORD old;
    if (!f || memcmp(f, expect, 5)) return NULL;
    BYTE *t = VirtualAlloc(NULL, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!t) return NULL;
    memcpy(t, f, 5);
    t[5] = 0xe9;
    *(LONG *)(t + 6) = (LONG)((f + 5) - (t + 10));
    if (!VirtualProtect(f, 5, PAGE_EXECUTE_READWRITE, &old)) { VirtualFree(t, 0, MEM_RELEASE); return NULL; }
    f[0] = 0xe9;
    *(LONG *)(f + 1) = (LONG)((BYTE *)to - (f + 5));
    VirtualProtect(f, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), f, 5);
    return t;
}

static void HookKeyNames(HMODULE vital)
{
    HMODULE game = GetModuleHandleA("game.dll");
    if (g_keyName) return;
    g_keyList = (BYTE *)(void *)GetProcAddress(vital, "?KeyList@@3PAUt_KeyItem@@A");
    /* mov ecx,[esp+4]; push esi */
    g_keyName = (KeyName_t)Redirect((BYTE *)(void *)GetProcAddress(vital, "?kmGetHardkeyName@@YAHHPAD@Z"), "\x8b\x4c\x24\x04\x56", (void *)KeyNameHook);
    Log(g_keyName ? "button names active" : "key name function not recognised, no button names");
    /* mov eax,0x1000 */
    if (game) g_tutorialShow = (int (__cdecl *)(DWORD))Redirect((BYTE *)(void *)GetProcAddress(game, "tutorialShow"), "\xb8\x00\x10\x00\x00", (void *)TutorialHook);
    if (!g_tutorialShow) Log("help text function not recognised, vehicle help may show the buttons on foot");
}
/* ---- controller thread ------------------------------------------------- */

typedef DWORD (WINAPI *XInputGetState_t)(DWORD, XINPUT_STATE *);
static XInputGetState_t g_xinput;

/* Results the game thread consumes; guarded by g_lock. */
static struct { float mx, my, lx, ly, rx, ry, carLook, carLookBack; int mouse; int wheel; } g_pad;

static BYTE g_keyDown[256];

static void SendKey(int vk, BOOL down)
{
    INPUT in;
    ZeroMemory(&in, sizeof in);
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = (WORD)vk;
    in.ki.wScan = (WORD)MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
    if (!down) in.ki.dwFlags |= KEYEVENTF_KEYUP;
    if ((vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE)
        in.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    SendInput(1, &in, sizeof in);
}

static void ApplyKeys(const BYTE *want)
{
    for (int vk = 1; vk < 256; vk++)
        if (want[vk] != g_keyDown[vk]) {
            g_keyDown[vk] = want[vk];
            SendKey(vk, want[vk]);
        }
}

static int g_click;                     /* mouse buttons held through Windows */
static int g_stuck;                     /* released, but perhaps not seen by Windows */

static void SendMouse(DWORD flags, int data)
{
    INPUT in;
    ZeroMemory(&in, sizeof in);
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = flags;
    in.mi.mouseData = (DWORD)data;
    SendInput(1, &in, sizeof in);
}

static void ApplyClicks(int want)
{
    static const DWORD down[] = { MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_MIDDLEDOWN };
    static const DWORD up[] = { MOUSEEVENTF_LEFTUP, MOUSEEVENTF_RIGHTUP, MOUSEEVENTF_MIDDLEUP };
    for (int i = 0; i < 3; i++)
        if ((want ^ g_click) & (1 << i)) SendMouse(want & (1 << i) ? down[i] : up[i], 0);
    g_stuck = (g_stuck | g_click) & ~want;
    g_click = want;
}

/* When a click closes a menu, the game takes the mouse exclusively at once and
 * DirectInput swallows our button release: Windows keeps thinking the button is
 * down. Repeat the release when the mouse is free again. */
static void FreeStuck(void)
{
    static const int vk[] = { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON };
    static const DWORD up[] = { MOUSEEVENTF_LEFTUP, MOUSEEVENTF_RIGHTUP, MOUSEEVENTF_MIDDLEUP };
    for (int i = 0; i < 3; i++) {
        if (!(g_stuck & (1 << i))) continue;
        if (GetAsyncKeyState(vk[i]) & 0x8000) SendMouse(up[i], 0);
        else g_stuck &= ~(1 << i);
    }
}

/* Moves the Windows cursor; vx, vy in window heights per second. Stays inside the
 * game window, so A can never click another program. */
static BOOL MoveCursor(float vx, float vy, float dt)
{
    static float fx, fy;
    RECT r;
    POINT p, o = { 0, 0 };
    HWND w = GetForegroundWindow();
    if (!w || !GetClientRect(w, &r) || !ClientToScreen(w, &o) || !GetCursorPos(&p)) return FALSE;
    if (r.right <= 0 || r.bottom <= 0) return FALSE;
    fx += vx * r.bottom * dt;
    fy += vy * r.bottom * dt;
    LONG ix = (LONG)fx, iy = (LONG)fy;  /* keep the fraction */
    fx -= ix; fy -= iy;
    LONG x = p.x + ix, y = p.y + iy;
    if (x < o.x) x = o.x;
    if (y < o.y) y = o.y;
    if (x > o.x + r.right - 1) x = o.x + r.right - 1;
    if (y > o.y + r.bottom - 1) y = o.y + r.bottom - 1;
    if (x != p.x || y != p.y) SetCursorPos(x, y);
    return TRUE;
}

static BOOL GameHasFocus(void)
{
    DWORD pid = 0;
    HWND w = GetForegroundWindow();
    if (w) GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId();
}

/* Radial deadzone, rescaled to 0..1, then a response curve. */
static void Stick(SHORT sx, SHORT sy, float dz, float curve, float *ox, float *oy)
{
    float x = sx / 32767.0f, y = sy / 32767.0f, m = sqrtf(x * x + y * y);
    *ox = *oy = 0;
    if (m <= dz || m <= 0) return;
    float r = (m - dz) / (0.97f - dz);     /* most pads do not reach 1.0 */
    if (r > 1) r = 1;
    r = powf(r, curve);
    *ox = x / m * r;
    *oy = y / m * r;
}

/* ---- taps, holds and the Back layer ---- */

/* Short key presses the mod makes by itself, one after another. The engine must see
 * each press and each release, so every phase lasts at least two of its polls. */
static Action g_queue[8];
static int g_queued, g_phase;           /* phase: 0 = start next, 1 = down, 2 = gap */
static DWORD g_phaseTime;
static LONG g_phasePoll;

static void Tap(Action a)
{
    if (a.type != ACT_NONE && g_queued < (int)(sizeof g_queue / sizeof *g_queue)) g_queue[g_queued++] = a;
}

static void RunQueue(BYTE *want, int *mouse, int *wheel)
{
    DWORD now = GetTickCount(), t = now - g_phaseTime;
    BOOL seen = (g_polls - g_phasePoll >= 2 && t >= 30) || t >= 250;
    if (!g_queued) return;
    if (g_phase == 0 || seen) {
        if (g_phase == 2) {
            memmove(g_queue, g_queue + 1, --g_queued * sizeof *g_queue);
            g_phase = 0;
            if (!g_queued) return;
        }
        g_phase++;
        g_phaseTime = now; g_phasePoll = g_polls;
        if (g_phase == 1 && g_queue[0].type == ACT_WHEEL) *wheel += g_queue[0].code;
    }
    if (g_phase != 1) return;
    if (g_queue[0].type == ACT_KEY) want[g_queue[0].code & 255] = 1;
    if (g_queue[0].type == ACT_MOUSE) *mouse |= 1 << g_queue[0].code;
}

static int g_stance;                    /* where the last change should have led */
static int g_blind, g_misses;           /* the stance read from the game never follows */
static struct { int on, before; DWORD t; } g_check;

/* Did the game do what the key presses asked for? If the number we read twice does not
 * move at all, stop trusting it and count ourselves. */
static void CheckStance(void)
{
    LONG read = g_stanceRead;
    if (g_blind && read > 0) { g_blind = g_misses = 0; Log("stance readable again"); }
    if (g_queued) g_check.t = GetTickCount();
    if (!g_check.on || g_queued || GetTickCount() - g_check.t < 400) return;
    g_check.on = 0;
    if (read < 0 || g_blind) return;
    if (read == g_stance) g_misses = 0;
    else if (read == g_check.before && ++g_misses >= 2) { g_blind = 1; Log("stance cannot be read, counting instead"); }
}

static void ChangeStance(int kind)
{
    const Action down = { ACT_KEY, g_keyProne }, up = { ACT_KEY, g_keyUpright };
    LONG read = g_stanceRead;
    BOOL sure = !g_blind && read >= 0;
    if (g_queued) return;               /* still busy with the previous one */
    int from = sure ? (int)read : g_stance;
    int to = kind == 2 ? (from == 2 ? 0 : 2) : (from == 1 ? 0 : 1);
    int steps = to - from;
    if (!sure && to != 1) steps = to ? 2 : -2;  /* the game stops at the ends */
    Log("stance %d -> %d%s", from, to, sure ? "" : " (counted)");
    for (; steps > 0; steps--) Tap(down);
    for (; steps < 0; steps++) Tap(up);
    g_stance = to;
    g_check.on = 1; g_check.before = (int)read; g_check.t = GetTickCount();
}

static void TakeEntry(int code)
{
    const Action key = { ACT_KEY, LootKey(code) };
    if (!key.code) return;
    Log("list in the corner: key %d", key.code);
    Tap(key);
}

enum { S_NONE, S_WAIT, S_ACT };         /* S_WAIT: tap or hold, not known yet */
static struct { int state; Action act, hold; DWORD t; BOOL accept; } g_btn[B_COUNT];
static BOOL g_layerUsed;

static void Start(int i, Action a, int *wheel)
{
    g_btn[i].act = a;
    g_btn[i].state = S_ACT;
    if (a.type == ACT_WHEEL) *wheel += a.code;
    if (a.type == ACT_STANCE) ChangeStance(a.code);
    if (a.type == ACT_LOOT) TakeEntry(a.code);
    if (a.type == ACT_BAR) BarOpen();
    if (a.type == ACT_LIST) ListOpen();
}

static void ForgetButtons(void)
{
    ZeroMemory(g_btn, sizeof g_btn);
    g_queued = g_phase = 0;
    g_check.on = 0;
    BarCancel();
    ListCancel();
}

static void Neutral(void)
{
    MapSpeed(0, 0);
    g_mapPad = g_mapWas = 0;
    ForgetButtons();
    AimStop();
    BYTE none[256] = { 0 };
    ApplyKeys(none);
    ApplyClicks(0);
    EnterCriticalSection(&g_lock);
    ZeroMemory(&g_pad, sizeof g_pad);
    LeaveCriticalSection(&g_lock);
}

static volatile LONG g_joyActive;       /* engine accepted the virtual joystick */

static volatile LONG g_rawLX, g_rawLY;  /* for the log */

static float Elapsed(LARGE_INTEGER *last)
{
    LARGE_INTEGER now, f;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&f);
    float dt = last->QuadPart ? (float)(now.QuadPart - last->QuadPart) / f.QuadPart : 0;
    *last = now;
    return dt > 0.1f ? 0.1f : dt;       /* no jump after a loading screen */
}

static float Throttle(BYTE v, float dz)
{
    float t = v / 255.0f;
    return t <= dz ? 0 : (t - dz) / (1 - dz);
}

/* held[i]: 0 = up, 1 = down, 2 = down since before the last mode change. A button
 * in state 2 does nothing until released, so the A that closes a menu does not
 * also make you jump. */
static void Process(const XINPUT_GAMEPAD *p, BYTE *held)
{
    static int last = -1;
    static LARGE_INTEGER clock;
    BYTE want[256] = { 0 };
    int mouse = 0, wheel = 0;
    float lx, ly, rx, ry;
    const Config c = g_cfg;             /* only this thread writes g_cfg */
    const int mode = GameMode(&c);
    const float dt = Elapsed(&clock);
    g_rawLX = p->sThumbLX; g_rawLY = p->sThumbLY;

    if (mode != last) {
        Log("mode: %s", kModeName[mode]);
        for (int i = 0; i < B_COUNT; i++) held[i] = 2;
        ForgetButtons();
        if (mode == MODE_TALK) TalkStart();
        g_mapWas = FALSE;
        last = mode;
    }
    Stick(p->sThumbLX, p->sThumbLY, c.dzLeft, mode == MODE_MENU ? c.lookCurve : c.moveCurve, &lx, &ly);
    Stick(p->sThumbRX, p->sThumbRY, c.dzRight, c.lookCurve, &rx, &ry);

    const DWORD now = GetTickCount();
    const int talk = mode == MODE_TALK ? TalkState() : 0;
    const BOOL useLayer = c.backLayer && mode != MODE_MENU && mode != MODE_TALK;
    const BOOL layer = useLayer && (p->wButtons & XINPUT_GAMEPAD_BACK) && held[B_BACK] != 2;
    /* A popup with a check mark and a cross: a tap of the click button accepts. Holding it or
     * moving the cursor is still a drag, so more things can be moved while the popup is there. */
    static int popupWas;
    static DWORD popupSince;
    const int popup = mode == MODE_MENU && c.popupButtons ? PopupState() : POP_NONE;
    if (popup == POP_AMOUNT) AmountInput(p->wButtons, popup != popupWas, now);
    if (popup != popupWas) { popupWas = popup; popupSince = now; }
    const WORD arrows = popup == POP_AMOUNT ? 0 : p->wButtons;      /* what moves the cursor */
    const BOOL moving = lx || ly || (arrows & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT));
    BOOL waiting = FALSE, aim = FALSE;
    const WORD sideways = p->wButtons & (XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT);
    for (int i = 0; i < B_COUNT; i++) {
        BOOL on = i == B_LT ? p->bLeftTrigger >= c.trigger * 255
                : i == B_RT ? p->bRightTrigger >= c.trigger * 255
                : (p->wButtons & kButtons[i].mask) != 0;
        /* The D-pad belongs to the quick select bar while its button is down. What is still down
         * afterwards must not do anything: left is quick save. */
        if ((g_barRead || g_listHeld) && i >= B_UP && i <= B_RIGHT && g_btn[i].hold.type != ACT_BAR && g_btn[i].hold.type != ACT_LIST) {
            held[i] = on ? 2 : 0;
            g_btn[i].state = S_NONE;
            continue;
        }
        if (i == B_B && on && !held[i] && g_listOpen) {     /* never mind */
            ListCancel();
            g_listHeld = TRUE;
            held[i] = 2;
            g_btn[i].state = S_NONE;
            continue;
        }
        if (on && !held[i]) {           /* just pressed: this decides what it does until released */
            g_btn[i].t = now;
            g_btn[i].act = c.map[mode][i];
            g_btn[i].hold.type = ACT_NONE;
            g_btn[i].accept = FALSE;
            const Action a = c.map[mode][i];
            if (popup && a.type == ACT_MOUSE && a.code == 0 && !OnControl(popup)) {
                g_btn[i].accept = now - popupSince >= 250;  /* not the click that opened it */
                g_btn[i].state = S_WAIT;
            } else if (popup && a.type == ACT_KEY && a.code == VK_ESCAPE && i != B_START) {
                g_btn[i].state = S_NONE;
                SendAnswer(0, 0);
            } else if (mode == MODE_TALK) {
                g_btn[i].state = S_NONE;
                if (talk) TalkButton(c.map[mode][i], talk, now);
            } else if (mode == MODE_MENU && c.quest[i].type != ACT_NONE && QuestLogOpen()) {
                Start(i, c.quest[i], &wheel);
            } else if (useLayer && i == B_BACK) {
                g_btn[i].state = S_WAIT;
                g_layerUsed = FALSE;
            } else {
                BOOL special = layer && c.layer[i].type != ACT_NONE;
                if (layer) g_layerUsed = TRUE;
                /* A list can also come up in a car: fraud and graft at a road block. */
                if (!special && (mode == MODE_FOOT || (mode == MODE_VEHICLE && c.hold[i].type == ACT_LIST))) g_btn[i].hold = c.hold[i];
                if (g_btn[i].hold.type == ACT_LIST) {
                    if (ListReady()) g_listHeld = TRUE;
                    else g_btn[i].hold.type = ACT_NONE;
                }
                /* Nothing to take: a normal button, also when held (placing TNT needs that). */
                if (g_btn[i].hold.type == ACT_LOOT && !LootKey(g_btn[i].hold.code)) g_btn[i].hold.type = ACT_NONE;
                if (g_btn[i].hold.type == ACT_BAR) {
                    if (g_barFound) g_barRead = 1;
                    else g_btn[i].hold.type = ACT_NONE;
                }
                if (g_btn[i].hold.type != ACT_NONE) g_btn[i].state = S_WAIT;
                else Start(i, special ? c.layer[i] : c.map[mode][i], &wheel);
            }
        }
        if (on && held[i] != 2) {
            if (g_btn[i].state == S_WAIT && g_btn[i].hold.type != ACT_NONE &&
                (now - g_btn[i].t >= c.holdTime * 1000 || ((g_btn[i].hold.type == ACT_BAR || g_btn[i].hold.type == ACT_LIST) && sideways)) &&
                (g_btn[i].hold.type != ACT_BAR || g_barFresh))
                Start(i, g_btn[i].hold, &wheel);
            if (g_btn[i].state == S_WAIT && mode == MODE_MENU) {
                if (now - g_btn[i].t >= (moving ? 120 : c.holdTime * 1000)) Start(i, g_btn[i].act, &wheel);
                else waiting = TRUE;
            }
            if (g_btn[i].state == S_ACT && g_btn[i].act.type == ACT_KEY) want[g_btn[i].act.code & 255] = 1;
            if (g_btn[i].state == S_ACT && g_btn[i].act.type == ACT_MOUSE) {
                if (mode == MODE_FOOT && g_btn[i].act.code == 1) aim = TRUE;
                else mouse |= 1 << g_btn[i].act.code;
            }
        }
        /* Held since before a menu: still aiming. */
        if (on && held[i] == 2 && g_aimOwned && mode == MODE_FOOT && c.map[mode][i].type == ACT_MOUSE && c.map[mode][i].code == 1) aim = TRUE;
        if (!on) {
            if (g_btn[i].state == S_ACT && g_btn[i].act.type == ACT_BAR) {
                const Action key = { ACT_KEY, BarClose() };
                if (key.code) Tap(key);
            } else if (g_btn[i].state == S_ACT && g_btn[i].act.type == ACT_LIST) {
                const Action key = { ACT_KEY, ListClose() };
                if (key.code) Tap(key);
            } else if (held[i] == 1 && g_btn[i].state == S_WAIT) {      /* it was a tap */
                if (g_btn[i].hold.type == ACT_BAR) BarCancel();
                if (g_btn[i].hold.type == ACT_LIST) ListCancel();
                if (mode == MODE_MENU) { if (g_btn[i].accept) SendAnswer(1, 0); }
                else if (i == B_BACK && (g_layerUsed || now - g_btn[i].t >= 500)) ;
                else if (g_btn[i].act.type == ACT_STANCE) ChangeStance(g_btn[i].act.code);
                else if (g_btn[i].act.type == ACT_LOOT) TakeEntry(g_btn[i].act.code);
                else Tap(g_btn[i].act);
            }
            g_btn[i].state = S_NONE;
        }
        held[i] = !on ? 0 : held[i] == 2 ? 2 : 1;
    }
    static BOOL barStick;               /* do not look around with what is left of the last step */
    if (g_listOpen) { ListMove(rx, p->wButtons, now); barStick = TRUE; }
    else if (g_barSlot) { BarMove(rx, p->wButtons, now); barStick = TRUE; }
    if (!rx && !ry) barStick = FALSE;
    if (barStick) rx = ry = 0;
    if (mode == MODE_FOOT && AimStep(aim, c.holdAim, c.walkAim, now)) mouse |= 2;
    RunQueue(want, &mouse, &wheel);
    CheckStance();
    if (mode == MODE_MENU) {
        FreeStuck();
        const BOOL map = MapOpen();
        float x = lx * c.cursorSpeed, y = -ly * c.cursorSpeed;
        if (arrows & XINPUT_GAMEPAD_DPAD_LEFT)  x -= c.dpadSpeed;
        if (arrows & XINPUT_GAMEPAD_DPAD_RIGHT) x += c.dpadSpeed;
        if (arrows & XINPUT_GAMEPAD_DPAD_UP)    y -= c.dpadSpeed;
        if (arrows & XINPUT_GAMEPAD_DPAD_DOWN)  y += c.dpadSpeed;
        if (waiting) x = y = 0;         /* a drag must start where A was pressed */
        /* Before a click or wheel step, pull the cursor into the window too. */
        BOOL ok = TRUE;
        if (x || y || (mouse & ~g_click) || wheel) ok = MoveCursor(x, y, dt);
        if (map) MapInput(rx, ry, c.mapSpeed, x || y || mouse, !g_mapWas);
        g_mapWas = map;
        ApplyKeys(want);
        ApplyClicks(ok ? mouse : 0);
        if (c.saveName) SaveClick(ok && (mouse & 1), now);
        if (wheel && ok) SendMouse(MOUSEEVENTF_WHEEL, wheel * WHEEL_DELTA);
        EnterCriticalSection(&g_lock);
        ZeroMemory(&g_pad, sizeof g_pad);
        LeaveCriticalSection(&g_lock);
        return;
    }
    ApplyClicks(0);

    if (mode == MODE_TALK) {
        const WORD b = p->wButtons;
        const float edge = g_navDir ? 0.3f : 0.5f;
        TalkMove((b & XINPUT_GAMEPAD_DPAD_UP) || ly > edge ? -1 : (b & XINPUT_GAMEPAD_DPAD_DOWN) || ly < -edge ? 1 : 0, talk, now);
        lx = ly = 0;
    }
    /* In a vehicle the triggers take over forward / backward from the stick. */
    if (mode == MODE_VEHICLE)
        ly = Throttle(p->bRightTrigger, c.dzTrigger) - Throttle(p->bLeftTrigger, c.dzTrigger);
    if (!c.analogMove || !g_joyActive) {
        if (ly >  0.35f) want['W'] = 1;
        if (ly < -0.35f) want['S'] = 1;
        if (lx < -0.35f) want['A'] = 1;
        if (lx >  0.35f) want['D'] = 1;
        lx = ly = 0;
    }
    ApplyKeys(want);
    EnterCriticalSection(&g_lock);
    g_pad.mx = rx * c.lookX;
    g_pad.my = (c.invertY ? ry : -ry) * c.lookY;
    g_pad.rx = rx;
    g_pad.ry = c.invertY ? -ry : ry;
    g_pad.carLook = c.carLook;
    g_pad.carLookBack = c.carLookBack;
    g_pad.lx = lx * c.strafeScale;
    g_pad.ly = ly;
    g_pad.mouse = mouse;
    g_pad.wheel += wheel;
    LeaveCriticalSection(&g_lock);
}
static volatile LONG g_newFocus;
static DWORD WINAPI PadThread(LPVOID unused)
{
    (void)unused;
    int pad = -1;
    BOOL active = FALSE;
    BYTE held[B_COUNT] = { 0 };
    DWORD nextScan = 0, nextIni = 0;
    for (;; Sleep(4)) {
        DWORD now = GetTickCount();
        XINPUT_STATE st;
        if (!GameHasFocus()) InterlockedExchange(&g_newFocus, 1);
        if ((LONG)(now - nextIni) >= 0) {
            nextIni = now + 1000;
            if (IniChanged()) { LoadConfig(); Log("config loaded"); }
        }
        if (pad >= 0 && g_xinput(pad, &st) != ERROR_SUCCESS) {
            Log("controller %d disconnected", pad);
            pad = -1;
        }
        if (pad < 0 && (LONG)(now - nextScan) >= 0) {
            nextScan = now + 2000;      /* polling empty slots is slow */
            for (int i = 0; i < 4 && pad < 0; i++)
                if (g_xinput(i, &st) == ERROR_SUCCESS) { pad = i; Log("controller %d connected", i); }
        }
        g_padOn = pad >= 0;
        if (pad < 0 || !g_cfg.enabled || !GameHasFocus()) {
            if (active) { Neutral(); active = FALSE; }
            FreeStuck();
            continue;
        }
        if (!active) {
            /* Buttons already held when focus arrives must not do anything. */
            for (int i = 0; i < B_COUNT; i++) held[i] = 2;
            active = TRUE;
        }
        Process(&st.Gamepad, held);
    }
    return 0;
}

/* ---- stale keys ----------------------------------------------------------- */

/* The engine reads GetKeyboardState, which only learns of a key release through the
 * game's message queue. Miss that message (loading screen, focus change) and the key
 * stays down for good: the player walks or the camera spins by itself. Compare with
 * the real state and let go of keys that have been up for a while. Runs on the game
 * thread just before the engine reads the keyboard. The delay leaves quick taps
 * alone. Mouse buttons (below 7) are FreeStuck's job. */
#define STALE_MS 250

/* Windows itself can also believe that a key is down: a program or keyboard that pressed it
 * and never let go. The game copies that when it gets the focus and the player walks by
 * himself. So keys that were down before the game had the focus are dropped once. A key that
 * is really held repeats, and that puts it back at once. */
static volatile LONG g_newFocus = 1;
static void DropOldKeys(BYTE *ks)
{
    BOOL changed = FALSE;
    for (int vk = 7; vk < 256; vk++) {
        if (!(ks[vk] & 0x80) || g_keyDown[vk]) continue;
        ks[vk] &= 0x7f;
        changed = TRUE;
        Log("key %d was already down before the game had the focus, dropped", vk);
    }
    if (changed) SetKeyboardState(ks);
}

static void FreeStaleKeys(void)
{
    static DWORD since[256];
    BYTE ks[256];
    BOOL changed = FALSE;
    if (!g_cfg.enabled || !g_kmGetFlag || !g_kmGetFlag(KM_INPUT) || !GameHasFocus() || !GetKeyboardState(ks)) {
        ZeroMemory(since, sizeof since);
        return;
    }
    if (InterlockedExchange(&g_newFocus, 0)) DropOldKeys(ks);
    DWORD now = GetTickCount() | 1;     /* 0 means "not stale" */
    for (int vk = 7; vk < 256; vk++) {
        if (!(ks[vk] & 0x80) || (GetAsyncKeyState(vk) & 0x8000)) { since[vk] = 0; continue; }
        if (!since[vk]) { since[vk] = now; continue; }
        if (now - since[vk] < STALE_MS) continue;
        ks[vk] &= 0x7f;                 /* keep the toggle bit (Caps Lock) */
        since[vk] = 0;
        changed = TRUE;
        Log("key %d was stuck in the game, released", vk);
    }
    if (changed) SetKeyboardState(ks);
}

/* ---- diagnostics ---------------------------------------------------------- */

/* With Log=2: once a second during play, log what the engine sees: enough to tell a stuck key
 * from a stick value from something inside the game. Changes nothing. The offsets
 * fit only the vital.dll of 2005-07-29, so check a known export first. */

static void Diagnose(void)
{
    static LARGE_INTEGER clock;
    static float secs;
    static int frames, lines;
    static BYTE *v;
    if (lines > 300 || g_cfg.log < 2 || !g_kmGetFlag || !g_kmGetFlag(KM_INPUT)) return;
    frames++;
    secs += Elapsed(&clock);
    if (secs < 1) return;
    float fps = frames / secs;
    secs = 0; frames = 0; lines++;
    if (!v) {
        v = (BYTE *)GetModuleHandleA("vital.dll");
        if (!v || (BYTE *)(void *)GetProcAddress((HMODULE)v, "?KeyList@@3PAUt_KeyItem@@A") != v + 0xad358) { lines = 999; return; }
    }
    char keys[128] = "";
    int n = 0;
    const BYTE *ks = v + 0x3ff1d30;     /* the engine's copy of the keyboard state */
    for (int i = 1; i < 256 && n < 110; i++) if (ks[i] & 0x80) n += snprintf(keys + n, sizeof keys - n, " %d%s", i, GetAsyncKeyState(i) & 0x8000 ? "" : "(up)");
    float left[3] = { 0 }, right[3] = { 0 };
    int bind = 0, axis = 0;
    for (const BYTE *k = v + 0xad358; *(const DWORD *)k; k += 0x40) {
        if (*(const DWORD *)k == 0x28) { memcpy(left, k + 0x28, 12); bind = *(const int *)(k + 8); axis = *(const int *)(k + 0x10); }
        if (*(const DWORD *)k == 0x29) memcpy(right, k + 0x28, 12);
    }
    int id = g_clGetFocus ? g_clGetFocus(FOCUS_INPUT) : 0;
    const BYTE *e = id > 0 && g_clEnt ? g_clEnt[id] : NULL;
    EnterCriticalSection(&g_lock);
    float px = g_pad.lx, py = g_pad.ly, mx = g_pad.mx;
    LeaveCriticalSection(&g_lock);
    Log("diag fps=%.0f raw=%ld,%ld pad=%.3f,%.3f look=%.1f filter=%.1f,%.1f left=%.5f/%.5f/%.5f right=%.5f/%.5f/%.5f bind=%d axis=%x joy=%ld ent=%d:%08lx keys:%s",
        fps, g_rawLX, g_rawLY, px, py, mx, *(float *)(v + 0x440dad8), *(float *)(v + 0x440dadc),
        left[0], left[1], left[2], right[0], right[1], right[2], bind, axis, g_joyActive,
        id, e ? *(const DWORD *)(e + ENT_TYPE) : 0ul, keys);
}

/* ---- mouse device wrapper ---------------------------------------------- */

typedef struct {
    const IDirectInputDeviceAVtbl *lpVtbl;
    LONG ref;
    IDirectInputDeviceA *real;
    LARGE_INTEGER last;
    float fx, fy;
} Mouse;
#define M(p) ((Mouse *)(p))
#define R(p) (M(p)->real)

static HRESULT WINAPI M_QI(IDirectInputDeviceA *t, REFIID iid, void **o)
{
    if (IsEqualGUID(iid, &IID_IUnknown) || IsEqualGUID(iid, &IID_IDirectInputDeviceA)) {
        *o = t; InterlockedIncrement(&M(t)->ref); return S_OK;
    }
    return IDirectInputDevice_QueryInterface(R(t), iid, o);
}
static ULONG WINAPI M_AddRef(IDirectInputDeviceA *t) { return InterlockedIncrement(&M(t)->ref); }
static ULONG WINAPI M_Release(IDirectInputDeviceA *t)
{
    LONG n = InterlockedDecrement(&M(t)->ref);
    if (!n) { IDirectInputDevice_Release(R(t)); HeapFree(GetProcessHeap(), 0, t); }
    return n;
}
static HRESULT WINAPI M_GetCaps(IDirectInputDeviceA *t, LPDIDEVCAPS c) { return R(t)->lpVtbl->GetCapabilities(R(t), c); }
static HRESULT WINAPI M_EnumObj(IDirectInputDeviceA *t, LPDIENUMDEVICEOBJECTSCALLBACKA cb, LPVOID r, DWORD f) { return R(t)->lpVtbl->EnumObjects(R(t), cb, r, f); }
static HRESULT WINAPI M_GetProp(IDirectInputDeviceA *t, REFGUID g, LPDIPROPHEADER h) { return R(t)->lpVtbl->GetProperty(R(t), g, h); }
static HRESULT WINAPI M_SetProp(IDirectInputDeviceA *t, REFGUID g, LPCDIPROPHEADER h) { return R(t)->lpVtbl->SetProperty(R(t), g, h); }
static HRESULT WINAPI M_Acquire(IDirectInputDeviceA *t) { return R(t)->lpVtbl->Acquire(R(t)); }
static HRESULT WINAPI M_Unacquire(IDirectInputDeviceA *t) { return R(t)->lpVtbl->Unacquire(R(t)); }
static HRESULT WINAPI M_GetState(IDirectInputDeviceA *t, DWORD cb, LPVOID out)
{
    HRESULT hr = R(t)->lpVtbl->GetDeviceState(R(t), cb, out);
    if (cb < sizeof(DIMOUSESTATE)) return hr;
    UpdateVehicle();                    /* the engine polls the mouse every frame */
    if (!(InterlockedIncrement(&g_polls) & 63) && g_kmConvertKey) {     /* the player can rebind keys */
        ReadBinding(ID_CROUCH, &g_keyCrouch);
        ReadBinding(ID_PRONE, &g_keyProne);
        ReadBinding(ID_UPRIGHT, &g_keyUpright);
        AimBinding(g_kmConvertKey(ID_MAGNIFY));
        ReadBinding(ID_SKIP, &g_keySkip);
        ReadBinding(ID_TAKEALL, &g_keyLoot);
        for (int i = 0; i < LIST_SIZE; i++) ReadBinding(ID_F1 + i, &g_keyF[i]);
        for (int i = 0; i < 3; i++) ReadBinding(ID_F2 + i, &g_keyVeh[i]);
        for (int i = 0; i < 10; i++) ReadBinding(ID_SLOT1 + i, &g_keySlot[i]);
    }
    BarUpdate(g_focusType == TAG('p', 'l', 'a', 'y'));
    FreeStaleKeys();
    Diagnose();
    /* The engine ignores hr and would use uninitialised stack on failure. */
    if (FAILED(hr)) ZeroMemory(out, cb);
    DIMOUSESTATE *ms = out;
#ifdef BPC_TEST
    extern volatile LONG g_realMouse;   /* lets the test tell your hand from the mod */
    g_realMouse += labs(ms->lX) + labs(ms->lY);
#endif
    float dt = Elapsed(&M(t)->last);
    EnterCriticalSection(&g_lock);
    if (!CarLook(g_focusType, g_pad.rx, g_pad.ry, dt, g_pad.carLook, g_pad.carLookBack)) {
        M(t)->fx += g_pad.mx * dt;
        M(t)->fy += g_pad.my * dt;
    }
    int buttons = g_pad.mouse, wheel = g_pad.wheel;
    g_pad.wheel = 0;
    LeaveCriticalSection(&g_lock);
    LONG ix = (LONG)M(t)->fx, iy = (LONG)M(t)->fy;  /* keep the fraction */
    M(t)->fx -= ix; M(t)->fy -= iy;
    ms->lX += ix;
    ms->lY += iy;
    if (wheel) BarStep();
    ms->lZ += wheel * WHEEL_DELTA;
#ifdef BPC_TEST
    extern volatile LONG g_testWheel;
    g_testWheel += wheel;
#endif
    for (int i = 0; i < 3; i++)
        if (buttons & (1 << i)) ms->rgbButtons[i] |= 0x80;
    return hr;
}
static HRESULT WINAPI M_GetData(IDirectInputDeviceA *t, DWORD a, LPDIDEVICEOBJECTDATA b, LPDWORD c, DWORD d) { return R(t)->lpVtbl->GetDeviceData(R(t), a, b, c, d); }
static HRESULT WINAPI M_SetFmt(IDirectInputDeviceA *t, LPCDIDATAFORMAT f) { return R(t)->lpVtbl->SetDataFormat(R(t), f); }
static HRESULT WINAPI M_SetEvt(IDirectInputDeviceA *t, HANDLE h) { return R(t)->lpVtbl->SetEventNotification(R(t), h); }
static HRESULT WINAPI M_SetCoop(IDirectInputDeviceA *t, HWND w, DWORD f) { return R(t)->lpVtbl->SetCooperativeLevel(R(t), w, f); }
static HRESULT WINAPI M_ObjInfo(IDirectInputDeviceA *t, LPDIDEVICEOBJECTINSTANCEA o, DWORD a, DWORD b) { return R(t)->lpVtbl->GetObjectInfo(R(t), o, a, b); }
static HRESULT WINAPI M_DevInfo(IDirectInputDeviceA *t, LPDIDEVICEINSTANCEA i) { return R(t)->lpVtbl->GetDeviceInfo(R(t), i); }
static HRESULT WINAPI M_Panel(IDirectInputDeviceA *t, HWND w, DWORD f) { return R(t)->lpVtbl->RunControlPanel(R(t), w, f); }
static HRESULT WINAPI M_Init(IDirectInputDeviceA *t, HINSTANCE h, DWORD v, REFGUID g) { return R(t)->lpVtbl->Initialize(R(t), h, v, g); }

static const IDirectInputDeviceAVtbl kMouseVtbl = {
    M_QI, M_AddRef, M_Release, M_GetCaps, M_EnumObj, M_GetProp, M_SetProp, M_Acquire,
    M_Unacquire, M_GetState, M_GetData, M_SetFmt, M_SetEvt, M_SetCoop, M_ObjInfo,
    M_DevInfo, M_Panel, M_Init
};

/* ---- virtual joystick (left stick) ------------------------------------- */

/* {6B1E2F0A-3C57-4E0B-9A55-B01100C0DE01} */
static const GUID kJoyGuid = { 0x6b1e2f0a, 0x3c57, 0x4e0b, { 0x9a, 0x55, 0xb0, 0x11, 0x00, 0xc0, 0xde, 0x01 } };
static LARGE_INTEGER g_joyLast;
static LONG g_joyRef;

/*
 * Every frame the engine adds (|axis| - 1000) * 4e-6 to the same accumulator to
 * which a held key adds the frame time in seconds. It never scales the axis by
 * frame time, so plain axis values would make speed depend on frame rate.
 * Solving for "strength * dt" gives the value below.
 */
static LONG JoyAxis(float strength, float dt)
{
    if (strength == 0 || dt <= 0) return 0;
    float v = 1000.0f + fabsf(strength) * dt / 4e-6f;
    return (LONG)(strength < 0 ? -v : v);
}

static HRESULT WINAPI J_QI(IDirectInputDevice2A *t, REFIID iid, void **o)
{
    if (IsEqualGUID(iid, &IID_IUnknown) || IsEqualGUID(iid, &IID_IDirectInputDeviceA) ||
        IsEqualGUID(iid, &IID_IDirectInputDevice2A)) {
        *o = t; InterlockedIncrement(&g_joyRef); return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI J_AddRef(IDirectInputDevice2A *t) { (void)t; return InterlockedIncrement(&g_joyRef); }
static ULONG WINAPI J_Release(IDirectInputDevice2A *t)
{
    (void)t;
    LONG n = InterlockedDecrement(&g_joyRef);
    if (!n) g_joyActive = 0;
    return n;
}
static HRESULT WINAPI J_GetCaps(IDirectInputDevice2A *t, LPDIDEVCAPS c) { (void)t; (void)c; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI J_EnumObj(IDirectInputDevice2A *t, LPDIENUMDEVICEOBJECTSCALLBACKA cb, LPVOID r, DWORD f) { (void)t; (void)cb; (void)r; (void)f; return DI_OK; }
static HRESULT WINAPI J_GetProp(IDirectInputDevice2A *t, REFGUID g, LPDIPROPHEADER h) { (void)t; (void)g; (void)h; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI J_SetProp(IDirectInputDevice2A *t, REFGUID g, LPCDIPROPHEADER h) { (void)t; (void)g; (void)h; return DI_OK; }
static HRESULT WINAPI J_Ok(IDirectInputDevice2A *t) { (void)t; return DI_OK; }
static HRESULT WINAPI J_GetState(IDirectInputDevice2A *t, DWORD cb, LPVOID out)
{
    (void)t;
    ZeroMemory(out, cb);
    if (cb < sizeof(DIJOYSTATE)) return DIERR_INVALIDPARAM;
    DIJOYSTATE *js = out;
    for (int i = 0; i < 4; i++) js->rgdwPOV[i] = (DWORD)-1;
    float dt = Elapsed(&g_joyLast);
    EnterCriticalSection(&g_lock);
    float x = g_pad.lx, y = g_pad.ly;
    LeaveCriticalSection(&g_lock);
    js->lX = JoyAxis(x, dt);
    js->lY = JoyAxis(-y, dt);
    /* "Invert mouse" also flips this axis in the engine, after a 0.7/0.3 filter
     * whose steady state then becomes 0.7/1.3. Undo both. */
    if (g_kmGetFlag && g_kmGetFlag(KM_INVERTMOUSE)) js->lY = (LONG)(-js->lY * (1.3f / 0.7f));
    return DI_OK;
}
static HRESULT WINAPI J_GetData(IDirectInputDevice2A *t, DWORD a, LPDIDEVICEOBJECTDATA b, LPDWORD c, DWORD d) { (void)t; (void)a; (void)b; (void)d; if (c) *c = 0; return DI_OK; }
static HRESULT WINAPI J_SetFmt(IDirectInputDevice2A *t, LPCDIDATAFORMAT f) { (void)t; return f && f->dwDataSize == sizeof(DIJOYSTATE) ? DI_OK : DIERR_INVALIDPARAM; }
static HRESULT WINAPI J_SetEvt(IDirectInputDevice2A *t, HANDLE h) { (void)t; (void)h; return DI_OK; }
static HRESULT WINAPI J_SetCoop(IDirectInputDevice2A *t, HWND w, DWORD f) { (void)t; (void)w; (void)f; g_joyActive = 1; Log("analog movement active"); return DI_OK; }
static HRESULT WINAPI J_ObjInfo(IDirectInputDevice2A *t, LPDIDEVICEOBJECTINSTANCEA o, DWORD a, DWORD b) { (void)t; (void)o; (void)a; (void)b; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI J_DevInfo(IDirectInputDevice2A *t, LPDIDEVICEINSTANCEA i) { (void)t; (void)i; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI J_Panel(IDirectInputDevice2A *t, HWND w, DWORD f) { (void)t; (void)w; (void)f; return DI_OK; }
static HRESULT WINAPI J_Init(IDirectInputDevice2A *t, HINSTANCE h, DWORD v, REFGUID g) { (void)t; (void)h; (void)v; (void)g; return DI_OK; }
static HRESULT WINAPI J_CreateEffect(IDirectInputDevice2A *t, REFGUID g, LPCDIEFFECT e, LPDIRECTINPUTEFFECT *o, LPUNKNOWN u) { (void)t; (void)g; (void)e; (void)u; *o = NULL; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI J_EnumEffects(IDirectInputDevice2A *t, LPDIENUMEFFECTSCALLBACKA c, LPVOID r, DWORD f) { (void)t; (void)c; (void)r; (void)f; return DI_OK; }
static HRESULT WINAPI J_EffectInfo(IDirectInputDevice2A *t, LPDIEFFECTINFOA i, REFGUID g) { (void)t; (void)i; (void)g; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI J_FFState(IDirectInputDevice2A *t, LPDWORD o) { (void)t; *o = 0; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI J_FFCommand(IDirectInputDevice2A *t, DWORD f) { (void)t; (void)f; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI J_EnumCreated(IDirectInputDevice2A *t, LPDIENUMCREATEDEFFECTOBJECTSCALLBACK c, LPVOID r, DWORD f) { (void)t; (void)c; (void)r; (void)f; return DI_OK; }
static HRESULT WINAPI J_Escape(IDirectInputDevice2A *t, LPDIEFFESCAPE e) { (void)t; (void)e; return DIERR_UNSUPPORTED; }
static HRESULT WINAPI J_SendData(IDirectInputDevice2A *t, DWORD a, LPCDIDEVICEOBJECTDATA b, LPDWORD c, DWORD d) { (void)t; (void)a; (void)b; (void)c; (void)d; return DIERR_UNSUPPORTED; }

static const IDirectInputDevice2AVtbl kJoyVtbl = {
    J_QI, J_AddRef, J_Release, J_GetCaps, J_EnumObj, J_GetProp, J_SetProp, J_Ok, J_Ok,
    J_GetState, J_GetData, J_SetFmt, J_SetEvt, J_SetCoop, J_ObjInfo, J_DevInfo, J_Panel,
    J_Init, J_CreateEffect, J_EnumEffects, J_EffectInfo, J_FFState, J_FFCommand,
    J_EnumCreated, J_Escape, J_Ok, J_SendData
};
static struct { const IDirectInputDevice2AVtbl *lpVtbl; } g_joy = { &kJoyVtbl };

/* ---- IDirectInput wrapper ---------------------------------------------- */

typedef struct { const IDirectInputAVtbl *lpVtbl; LONG ref; IDirectInputA *real; } DInput;
#define D(p) ((DInput *)(p))

static HRESULT WINAPI D_QI(IDirectInputA *t, REFIID iid, void **o)
{
    if (IsEqualGUID(iid, &IID_IUnknown) || IsEqualGUID(iid, &IID_IDirectInputA)) {
        *o = t; InterlockedIncrement(&D(t)->ref); return S_OK;
    }
    return D(t)->real->lpVtbl->QueryInterface(D(t)->real, iid, o);
}
static ULONG WINAPI D_AddRef(IDirectInputA *t) { return InterlockedIncrement(&D(t)->ref); }
static ULONG WINAPI D_Release(IDirectInputA *t)
{
    LONG n = InterlockedDecrement(&D(t)->ref);
    if (!n) { D(t)->real->lpVtbl->Release(D(t)->real); HeapFree(GetProcessHeap(), 0, t); }
    return n;
}
static HRESULT WINAPI D_CreateDevice(IDirectInputA *t, REFGUID g, LPDIRECTINPUTDEVICEA *out, LPUNKNOWN u)
{
    if (IsEqualGUID(g, &kJoyGuid)) {
        InterlockedIncrement(&g_joyRef);
        *out = (LPDIRECTINPUTDEVICEA)&g_joy;
        return DI_OK;
    }
    HRESULT hr = D(t)->real->lpVtbl->CreateDevice(D(t)->real, g, out, u);
    if (FAILED(hr) || !IsEqualGUID(g, &GUID_SysMouse)) return hr;

    Mouse *m = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *m);
    if (!m) return hr;
    m->lpVtbl = &kMouseVtbl;
    m->ref = 1;
    m->real = *out;
    *out = (LPDIRECTINPUTDEVICEA)m;
    Log("mouse device wrapped");
    FindEngine();

    /* The engine tests its joystick flag after creating the mouse, so this is
     * the moment to switch its joystick code on. */
    if (g_cfg.enabled && g_cfg.analogMove) {
        if (g_kmEnable) g_kmEnable(KM_JOYSTICK | KM_JOY_X_STRAFE | KM_JOY_Y_MOVE);
        else Log("kmEnable not found, left stick falls back to WASD");
    }
    return hr;
}
static HRESULT WINAPI D_EnumDevices(IDirectInputA *t, DWORD type, LPDIENUMDEVICESCALLBACKA cb, LPVOID ref, DWORD f)
{
    if ((type & 0xff) == DIDEVTYPE_JOYSTICK && g_cfg.enabled && g_cfg.analogMove) {
        /* Offer only the virtual stick: the physical pad would double up. */
        DIDEVICEINSTANCEA i;
        ZeroMemory(&i, sizeof i);
        i.dwSize = sizeof i;
        i.guidInstance = i.guidProduct = kJoyGuid;
        i.dwDevType = DIDEVTYPE_JOYSTICK;
        lstrcpyA(i.tszInstanceName, "Controller mod");
        lstrcpyA(i.tszProductName, "Controller mod");
        cb(&i, ref);
        return DI_OK;
    }
    return D(t)->real->lpVtbl->EnumDevices(D(t)->real, type, cb, ref, f);
}
static HRESULT WINAPI D_Status(IDirectInputA *t, REFGUID g) { return D(t)->real->lpVtbl->GetDeviceStatus(D(t)->real, g); }
static HRESULT WINAPI D_Panel(IDirectInputA *t, HWND w, DWORD f) { return D(t)->real->lpVtbl->RunControlPanel(D(t)->real, w, f); }
static HRESULT WINAPI D_Init(IDirectInputA *t, HINSTANCE h, DWORD v) { return D(t)->real->lpVtbl->Initialize(D(t)->real, h, v); }

static const IDirectInputAVtbl kDInputVtbl = {
    D_QI, D_AddRef, D_Release, D_CreateDevice, D_EnumDevices, D_Status, D_Panel, D_Init
};

/* ---- exports ------------------------------------------------------------ */

static HMODULE LoadSystem(const char *name)
{
    char p[MAX_PATH + 32];
    UINT n = GetSystemDirectoryA(p, MAX_PATH);
    snprintf(p + n, sizeof p - n, "\\%s", name);
    return LoadLibraryA(p);
}

static const char kName[] = "Boiling Point controller mod";   /* also how AsiStart recognises another copy */

static void StartOnce(void)
{
    static LONG started;
    if (InterlockedExchange(&started, 1)) return;
    DeleteFileA(g_logPath);
    IniChanged();
    LoadConfig();
#ifdef BPC_ASI
    Log("%s 1.11 test 1, ASI plugin", kName);
    if (IniF("HudScale", 1, 1, 4) > 1) Log("HudScale in controller.ini does nothing here, use hudscale.asi and hudscale.ini");
#else
    Log("%s 1.11 test 1", kName);
    HudInstall(HudScale(), 1);
    Log("%s", g_hudState);
#endif
#ifdef BPC_TEST
    extern DWORD WINAPI TestXInput(DWORD, XINPUT_STATE *);
    g_xinput = TestXInput;
#else
    static const char *const dlls[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
    for (int i = 0; i < 3 && !g_xinput; i++) {
        HMODULE x = LoadSystem(dlls[i]);
        if (x) g_xinput = (XInputGetState_t)(void *)GetProcAddress(x, "XInputGetState");
        if (g_xinput) Log("using %s", dlls[i]);
    }
#endif
    if (!g_xinput) { Log("no XInput DLL found, controller disabled"); return; }
    HANDLE t = CreateThread(NULL, 0, PadThread, NULL, 0, NULL);
    if (t) CloseHandle(t);
}

typedef HRESULT (WINAPI *Create_t)(HINSTANCE, DWORD, LPDIRECTINPUTA *, LPUNKNOWN);
static Create_t g_next;                 /* ASI plugin: what the game would have called without this mod */

HRESULT WINAPI Proxy_DirectInputCreateA(HINSTANCE inst, DWORD ver, LPDIRECTINPUTA *out, LPUNKNOWN outer)
{
    static Create_t real;
    if (!real) real = g_next;
    if (!real) {
        HMODULE h = LoadSystem("dinput.dll");
        if (h) real = (Create_t)(void *)GetProcAddress(h, "DirectInputCreateA");
        if (!real) return DIERR_GENERIC;
    }
    StartOnce();
    HRESULT hr = real(inst, ver, out, outer);
    if (FAILED(hr)) { Log("DirectInputCreateA failed %08lx", (unsigned long)hr); return hr; }
    DInput *d = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *d);
    if (!d) return hr;
    d->lpVtbl = &kDInputVtbl;
    d->ref = 1;
    d->real = *out;
    *out = (LPDIRECTINPUTA)d;
    return hr;
}

#ifdef BPC_ASI
/* Is this function part of another copy of this mod, such as an (older) DINPUT.dll? */
static BOOL IsThisMod(const void *f)
{
    MEMORY_BASIC_INFORMATION mi;
    BYTE *p;
    if (!VirtualQuery(f, &mi, sizeof mi) || mi.Type != MEM_IMAGE) return FALSE;
    BYTE *base = mi.AllocationBase;
    for (p = base; VirtualQuery(p, &mi, sizeof mi) && mi.AllocationBase == base; p += mi.RegionSize) {
        p = mi.BaseAddress;
        if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) continue;
        for (SIZE_T i = 0; i + sizeof kName <= mi.RegionSize; i++)
            if (p[i] == kName[0] && !memcmp(p + i, kName, sizeof kName - 1)) return TRUE;
    }
    return FALSE;
}

/* Puts the mod where vital.dll keeps the address of DirectInputCreateA. Called while the plugin
 * loads and by the ASI loader afterwards; the first time that vital.dll is there counts. */
static void AsiStart(void)
{
    static int done;
    BYTE *v = (BYTE *)(void *)GetModuleHandleA("vital.dll");
    if (done || !v) return;
    IMAGE_NT_HEADERS *nt = (void *)(v + ((IMAGE_DOS_HEADER *)(void *)v)->e_lfanew);
    DWORD at = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress, old;
    if (!at) return;
    for (IMAGE_IMPORT_DESCRIPTOR *i = (void *)(v + at); i->Name; i++) {
        if (lstrcmpiA((char *)v + i->Name, "DINPUT.dll") || !i->OriginalFirstThunk) continue;
        DWORD *n = (void *)(v + i->OriginalFirstThunk);
        void **t = (void *)(v + i->FirstThunk);
        for (; *n; n++, t++) {
            if ((*n & 0x80000000) || strcmp((char *)v + *n + 2, "DirectInputCreateA")) continue;
            done = 1;
            if (IsThisMod(*t)) {
                DeleteFileA(g_logPath);
                LoadConfig();
                Log("the controller mod is already loaded from another file (DINPUT.dll?), this copy does nothing");
                return;
            }
            g_next = (Create_t)*t;
            if (!VirtualProtect(t, sizeof *t, PAGE_EXECUTE_READWRITE, &old)) return;
            *t = (void *)Proxy_DirectInputCreateA;
            VirtualProtect(t, sizeof *t, old, &old);
            return;
        }
    }
}

void __cdecl InitializeASI(void) { AsiStart(); }
#endif

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    (void)r;
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        InitializeCriticalSection(&g_lock);
        GetModuleFileNameA(h, g_iniPath, MAX_PATH - 24);
        char *s = strrchr(g_iniPath, '\\');
        s = s ? s + 1 : g_iniPath;
        *s = 0;
        lstrcpyA(g_logPath, g_iniPath);
        lstrcatA(g_iniPath, "controller.ini");
        lstrcatA(g_logPath, "controller.log");
#ifdef BPC_ASI
        AsiStart();
#else
        HudInstall(HudScale(), 0);      /* before the game makes its fonts */
#endif
    } else if (why == DLL_PROCESS_DETACH) {
        /* Never leave a key stuck in Windows when the game closes. */
        for (int vk = 1; vk < 256; vk++) if (g_keyDown[vk]) SendKey(vk, FALSE);
        ApplyClicks(0);
        FreeStuck();
    }
    return TRUE;
}
