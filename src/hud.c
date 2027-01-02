/*
 * HUD scale. Included by dinput.c (DINPUT.dll) and hudscale.c (hudscale.asi).
 *
 * Xenus.exe lays out the HUD, menus and texts in pixels and draws them through functions it
 * imports from DX8RENDER.dll and verender2.dll. With HudScale above 1 it gets to see a
 * smaller, "virtual" screen (2560x1440 at scale 2 looks like 1280x720), and everything it
 * draws is enlarged by the same factor on its way out. The 3D world is drawn by verender2
 * itself and stays at full resolution.
 *
 * Only pointers in memory change, and only when every one of them is what we expect.
 */
#define HUD_IAT      0x6b000            /* import address table of Xenus.exe */
#define HUD_IAT_END  0x6b840
#define HUD_VERTEX   28                 /* x, y, z, 1/w, colour, u, v */
#define PUB_SIZE     0x3000             /* the renderer's public data block */
#define PUB_W        0x0c
#define PUB_H        0x10
#define PUB_VIEW_W   0x28
#define PUB_VIEW_H   0x2c
#define PUB_MATRIX   0xb0
#define MSG_CALLBACK 9                  /* window messages, from verender2 to Xenus.exe */

static BYTE *g_pub;                     /* the real block */
static __attribute__((aligned(16))) BYTE g_view[PUB_SIZE]; /* what Xenus.exe reads */
static float g_hudWant = 1, g_hsx = 1, g_hsy = 1;
static const char *g_hudState = "HUD scale off";
static int g_hudOn, g_oldFonts;

/* Fonts are made larger instead of stretched, so texts stay sharp. */
static struct { int font; float f; } g_fonts[32];

typedef int (__cdecl *Fn)();
static Fn o_GetPublicData, o_CreateFont, o_DestroyFont, o_GetTextExtent, o_DrawText, o_DrawTextScaled,
          o_Triangles, o_Lines, o_IndexedLines, o_AddText, o_AddQuads, o_AddLines, o_AddModel, o_SetCallBack,
          o_BeginFrame;
static int (__cdecl *g_onMessage)(HWND, UINT, WPARAM, LPARAM);

static void HudRefresh(void)
{
    if (!g_pub) return;
    memcpy(g_view, g_pub, PUB_MATRIX);
    int w = *(int *)(void *)(g_pub + PUB_W), h = *(int *)(void *)(g_pub + PUB_H);
    if (w <= 0 || h <= 0) { g_hsx = g_hsy = 1; return; }
    float s = g_hudWant;                /* the game needs at least 800x600 */
    if (s > w / 800.0f) s = w / 800.0f;
    if (s > h / 600.0f) s = h / 600.0f;
    if (s < 1) s = 1;
    int vw = (int)(w / s + 0.5f), vh = (int)(h / s + 0.5f);
    float sx = (float)w / vw, sy = (float)h / vh;
    if (sx != g_hsx || sy != g_hsy) Log("HUD: screen %dx%d, drawn as %dx%d, %d older fonts", w, h, vw, vh, g_oldFonts);
    g_hsx = sx; g_hsy = sy;
    *(int *)(void *)(g_view + PUB_W) = vw;
    *(int *)(void *)(g_view + PUB_H) = vh;
    *(int *)(void *)(g_view + PUB_VIEW_W) = (int)(*(int *)(void *)(g_pub + PUB_VIEW_W) / sx + 0.5f);
    *(int *)(void *)(g_view + PUB_VIEW_H) = (int)(*(int *)(void *)(g_pub + PUB_VIEW_H) / sy + 0.5f);
}

static int __cdecl H_BeginFrame(int a, int b, int c, int d)
{
    int r = o_BeginFrame(a, b, c, d);
    if (g_pub) memcpy(g_view + PUB_MATRIX, g_pub + PUB_MATRIX, PUB_SIZE - PUB_MATRIX);
    HudRefresh();
    return r;
}

static void *__cdecl H_GetPublicData(int size)
{
    g_pub = (BYTE *)o_GetPublicData(size);
    if (!g_pub) return NULL;
    memcpy(g_view, g_pub, PUB_SIZE);
    HudRefresh();
    return g_view;
}

/* ---- fonts and texts ---- */

static float FontFactor(int font)
{
    for (int i = 0; i < 32; i++) if (g_fonts[i].font == font && font) return g_fonts[i].f;
    return 1;
}

static int __cdecl H_CreateFont(int *font, const char *name, int size, int weight)
{
    HudRefresh();
    /* The letters must fit a 256x2048 texture or the game stops with an error. Verdana bold
     * does up to 48 pixels; a larger text is stretched for the rest. */
    HDC dc = GetDC(NULL);
    int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
    if (dc) ReleaseDC(NULL, dc);
    int big = (int)(size * g_hsy + 0.5f), most = 44 * 72 / (dpi > 0 ? dpi : 96);
    if (big > most) big = most > size ? most : size;
    int r = o_CreateFont(font, name, big, weight);
    int at = -1;
    for (int i = 31; i >= 0; i--) if (!g_fonts[i].font) at = i;
    for (int i = 0; i < 32; i++) if (g_fonts[i].font == *font) at = i;
    if (at >= 0 && size > 0) { g_fonts[at].font = *font; g_fonts[at].f = (float)big / size; }
    Log("HUD: font %s, size %d made as %d", name, size, big);
    return r;
}

static int __cdecl H_DestroyFont(int font)
{
    for (int i = 0; i < 32; i++) if (g_fonts[i].font == font) g_fonts[i].font = 0;
    return o_DestroyFont(font);
}

static int __cdecl H_GetTextExtent(int font, const char *text, int *size)
{
    int r = o_GetTextExtent(font, text, size);
    float f = FontFactor(font);
    if (f != 1 && size) { size[0] = (int)ceilf(size[0] / f - 0.01f); size[1] = (int)ceilf(size[1] / f - 0.01f); }
    return r;
}

static int __cdecl H_DrawTextScaled(int font, float x, float y, float sx, float sy, const char *text)
{
    HudRefresh();
    float f = FontFactor(font);
    return ((int (__cdecl *)(int, float, float, float, float, const char *))o_DrawTextScaled)
        (font, x * g_hsx, y * g_hsy, sx * g_hsx / f, sy * g_hsy / f, text);
}

static int __cdecl H_DrawText(int font, float x, float y, const char *text)
{
    return H_DrawTextScaled(font, x, y, 1, 1, text);
}

static int __cdecl H_AddText(int id, int layer, const float *pos, const char *text, int font, int color, int align, const float *scale)
{
    HudRefresh();
    float f = FontFactor(font), p[2] = { pos[0] * g_hsx, pos[1] * g_hsy };
    float s[2] = { scale[0] * g_hsx / f, scale[1] * g_hsy / f };
    return o_AddText(id, layer, p, text, font, color, align, s);
}

/* ---- images and lines ---- */

/* A scaled copy of the vertices; the caller's array may be constant or used again. */
static float *Enlarge(const float *v, int n)
{
    float *c = malloc((size_t)n * HUD_VERTEX);
    if (!c) return NULL;
    memcpy(c, v, (size_t)n * HUD_VERTEX);
    for (int i = 0; i < n; i++) { c[i * 7] *= g_hsx; c[i * 7 + 1] *= g_hsy; }
    return c;
}

/* tri: three vertex numbers and a material per triangle */
static int __cdecl H_Triangles(int n, const WORD *tri, const float *v, int flag)
{
    int top = -1;
    HudRefresh();
    for (int i = 0; i < n; i++) for (int k = 0; k < 3; k++) if (tri[i * 4 + k] > top) top = tri[i * 4 + k];
    float *c = top >= 0 ? Enlarge(v, top + 1) : NULL;
    int r = o_Triangles(n, tri, c ? c : v, flag);
    free(c);
    return r;
}

static int __cdecl H_Lines(int n, const float *v, int mat)
{
    HudRefresh();
    float *c = n > 0 ? Enlarge(v, n * 2) : NULL;
    int r = o_Lines(n, c ? c : v, mat);
    free(c);
    return r;
}

static int __cdecl H_IndexedLines(int n, const WORD *index, const float *v, int mat, int flag)
{
    int top = -1;
    HudRefresh();
    for (int i = 0; i < n * 2; i++) if (index[i] > top) top = index[i];
    float *c = top >= 0 ? Enlarge(v, top + 1) : NULL;
    int r = o_IndexedLines(n, index, c ? c : v, mat, flag);
    free(c);
    return r;
}

static int __cdecl H_AddLines(int id, int layer, const float *pos, int lines, int n, const WORD *index, const float *v, int mat)
{
    HudRefresh();
    float p[2] = { pos[0] * g_hsx, pos[1] * g_hsy };
    float *c = n > 0 ? Enlarge(v, n) : NULL;
    int r = o_AddLines(id, layer, p, lines, n, index, c ? c : v, mat);
    free(c);
    return r;
}

/* pos, offset and size: two numbers per image */
static int __cdecl H_AddQuads(int id, int layer, int n, const float *pos, const float *off, const float *size,
                              const float *uv, const float *uvSize, const WORD *mat, const DWORD *color)
{
    HudRefresh();
    float *c = n > 0 ? malloc((size_t)n * 6 * sizeof(float)) : NULL;
    if (!c) return o_AddQuads(id, layer, n, pos, off, size, uv, uvSize, mat, color);
    float *p = c, *o = c + n * 2, *z = c + n * 4;
    for (int i = 0; i < n * 2; i++) {
        float s = i & 1 ? g_hsy : g_hsx;
        p[i] = pos[i] * s; o[i] = off[i] * s; z[i] = size[i] * s;
    }
    int r = o_AddQuads(id, layer, n, p, o, z, uv, uvSize, mat, color);
    free(c);
    return r;
}

/* A 3D model on the HUD, sized in pixels: enlarge its matrix */
static int __cdecl H_AddModel(int id, int layer, const float *pos, const float *matrix, int model, int skin)
{
    HudRefresh();
    float p[2] = { pos[0] * g_hsx, pos[1] * g_hsy }, m[16];
    memcpy(m, matrix, sizeof m);
    for (int row = 0; row < 3; row++) for (int k = 0; k < 3; k++) m[row * 4 + k] *= g_hsy;
    return o_AddModel(id, layer, p, m, model, skin);
}

/* ---- mouse ---- */

static int __cdecl H_Message(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg >= WM_MOUSEMOVE && msg <= WM_MBUTTONDBLCLK) {
        HudRefresh();
        int x = (int)((short)LOWORD(lp) / g_hsx), y = (int)((short)HIWORD(lp) / g_hsy);
        lp = MAKELPARAM((WORD)(short)x, (WORD)(short)y);
    }
    return g_onMessage(w, msg, wp, lp);
}

static int __cdecl H_SetCallBack(int id, void *f)
{
    if (id == MSG_CALLBACK && f && f != (void *)H_Message) { *(void **)&g_onMessage = f; f = (void *)H_Message; }
    return o_SetCallBack(id, f);
}

/* ---- installing ---- */

static const struct { const char *dll, *name; void *to; Fn *real; } kHud[] = {
    { "DX8RENDER.dll", "Render_GetPublicData", (void *)H_GetPublicData, &o_GetPublicData },
    { "DX8RENDER.dll", "Render_CreateFont", (void *)H_CreateFont, &o_CreateFont },
    { "DX8RENDER.dll", "Render_DestroyFont", (void *)H_DestroyFont, &o_DestroyFont },
    { "DX8RENDER.dll", "Render_GetTextExtent", (void *)H_GetTextExtent, &o_GetTextExtent },
    { "DX8RENDER.dll", "Render_DrawText", (void *)H_DrawText, &o_DrawText },
    { "DX8RENDER.dll", "Render_DrawTextScaled", (void *)H_DrawTextScaled, &o_DrawTextScaled },
    { "DX8RENDER.dll", "Render_DrawIndexedTriangles_2D", (void *)H_Triangles, &o_Triangles },
    { "DX8RENDER.dll", "Render_DrawLines_2D", (void *)H_Lines, &o_Lines },
    { "DX8RENDER.dll", "Render_DrawIndexedLines_2D", (void *)H_IndexedLines, &o_IndexedLines },
    { "verender2.dll", "HUD_AddObject_Text", (void *)H_AddText, &o_AddText },
    { "verender2.dll", "HUD_AddObject_Quads", (void *)H_AddQuads, &o_AddQuads },
    { "verender2.dll", "HUD_AddObject_Lines", (void *)H_AddLines, &o_AddLines },
    { "verender2.dll", "HUD_AddObject_Model", (void *)H_AddModel, &o_AddModel },
    { "verender2.dll", "VE_SetCallBack", (void *)H_SetCallBack, &o_SetCallBack },
};
static const char kHudTaken[] = "HUD scale: something else already replaces the game's drawing, perhaps another copy of this mod. HUD left alone";
#define HUD_HOOKS (int)(sizeof kHud / sizeof *kHud)

static BOOL Poke(void *at, void *value)
{
    DWORD old;
    if (!VirtualProtect(at, sizeof value, PAGE_EXECUTE_READWRITE, &old)) return FALSE;
    memcpy(at, &value, sizeof value);
    VirtualProtect(at, sizeof value, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, sizeof value);
    return TRUE;
}

/* The place where a DLL keeps the address of a function it imports. Found by value, so a
 * function that something else has replaced is not found either. */
static void **FindImport(HMODULE m, const void *value)
{
    BYTE *b = (BYTE *)(void *)m;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(void *)(b + ((IMAGE_DOS_HEADER *)(void *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!d.VirtualAddress || !value) return NULL;
    for (IMAGE_IMPORT_DESCRIPTOR *i = (void *)(b + d.VirtualAddress); i->Name; i++)
        for (void **t = (void **)(void *)(b + i->FirstThunk); *t; t++) if (*t == value) return t;
    return NULL;
}

/* Called while the DLLs load and once more when the game starts its input; the first time
 * that everything is in place counts. */
#ifdef BPC_TEST
__declspec(dllexport)
#endif
int HudInstall(float scale, int late)
{
    static BYTE *real;                  /* read by the one place that needs live 3D data */
    BYTE *x = (BYTE *)(void *)GetModuleHandleA("Xenus.exe");
    HMODULE ve = GetModuleHandleA("verender2.dll"), dx = GetModuleHandleA("DX8RENDER.dll");
    void **slot[HUD_HOOKS], **frame;
    MEMORY_BASIC_INFORMATION mi;
    if (g_hudOn || scale <= 1) return g_hudOn;
    g_hudState = "HUD scale: this version of the game is not recognised, HUD left alone";
    if (x != (BYTE *)0x59000000 || !ve || !dx) return 0;
    if (!VirtualQuery(x + 0x5765b, &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
    /* the one instruction that an installed copy has changed: same opcode, other address */
    if (x[0x4edd5] == 0xa1 && memcmp(x + 0x4edd6, "\x74\x64\x5d\x5b", 4)) { g_hudState = kHudTaken; return 0; }
    if (memcmp(x + 0x5765b, "\xa3\x74\x64\x5d\x5b", 5) || memcmp(x + 0x4edd5, "\xa1\x74\x64\x5d\x5b\x8d\xb0\xb0", 8)
        || memcmp(x + 0x57b30, "\x8b\x44\x24\x08\x3d\x00\x02\x00", 8)) return 0;
    for (int i = 0; i < HUD_HOOKS; i++) {
        void *f = (void *)GetProcAddress(kHud[i].dll[0] == 'D' ? dx : ve, kHud[i].name);
        slot[i] = FindImport((HMODULE)(void *)x, f);
        if (!slot[i]) { g_hudState = kHudTaken; return 0; }
        *(void **)kHud[i].real = f;
    }
    *(void **)&o_BeginFrame = (void *)GetProcAddress(dx, "Render_BeginFrame");
    frame = FindImport(ve, *(void **)&o_BeginFrame);
    if (!frame) return 0;

    g_hudWant = scale;
    g_pub = real = (BYTE *)o_GetPublicData(PUB_SIZE - 4);
    if (!g_pub) return 0;
    memcpy(g_view, g_pub, PUB_SIZE);
    if (!Poke(x + 0x4edd6, &real)) return 0;
    Poke(frame, (void *)H_BeginFrame);
    for (int i = 0; i < HUD_HOOKS; i++) Poke(slot[i], kHud[i].to);
    BYTE **seen = (BYTE **)0x5b5d6474;  /* Xenus.exe's pointer to the block */
    if (late) {
        H_SetCallBack(MSG_CALLBACK, x + 0x57b30);
        if (*seen == g_pub) { *seen = g_view; g_oldFonts = 1; }
    }
    g_hudState = late ? "HUD scale active (late)" : "HUD scale active";
    return g_hudOn = 1;
}
#ifdef BPC_TEST
/* Lets the test record what would be drawn. */
__declspec(dllexport) void HudTestReal(const char *name, Fn f)
{
    for (int i = 0; i < HUD_HOOKS; i++) if (!lstrcmpA(name, kHud[i].name)) *kHud[i].real = f;
}
__declspec(dllexport) void HudTestScreen(BYTE *pub) { g_pub = pub; HudRefresh(); }
__declspec(dllexport) BYTE *HudTestView(void) { return g_view; }
__declspec(dllexport) const char *HudTestState(void) { return g_hudState; }
#endif
