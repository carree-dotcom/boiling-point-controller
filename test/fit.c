/* Runs the real text fitting code of Xenus.exe (0x5900fd20) on the names of the controls
 * screen, without starting the game, and counts how often it never finishes.
 * Usage: fit.exe <folder with DINPUT.dll (test build) and Xenus.exe>
 * Only the font is simulated: widths and heights are swept over a range. */
#include <windows.h>
#include <float.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static jmp_buf g_out;
static int g_calls;
static float g_cw, g_lh;                /* average letter width, line height */

static float Wide(unsigned char c)
{
    if (strchr("ilIjt'.,", c)) return 0.5f;
    if (c == ' ') return 0.6f;
    if (strchr("MWmw", c)) return 1.5f;
    return c >= 'A' && c <= 'Z' ? 1.2f : 1.0f;
}

static int __cdecl Measure(int font, const char *s, int *size)
{
    float w = 0, best = 0; int lines = 1;
    (void)font;
    if (++g_calls > 20000) longjmp(g_out, 1);
    for (; *s; s++) { if (*s == '\n') { lines++; w = 0; } else w += Wide((unsigned char)*s) * g_cw; if (w > best) best = w; }
    size[0] = (int)(best + 0.5f); size[1] = (int)(lines * g_lh + 0.5f);
    return size[0];
}
static int __cdecl Space(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static int __cdecl Alnum(int c) { return (c >= '0' && c <= '9') || (c | 32) >= 'a' && (c | 32) <= 'z' || c >= 0xc0; }
static void *__cdecl New(size_t n) { return malloc(n); }
static void __cdecl Del(void *q) { free(q); }

static BYTE *X;
static void Jump(DWORD rva, void *to)
{
    DWORD old; BYTE *f = X + rva;
    if (!VirtualProtect(f, 5, PAGE_EXECUTE_READWRITE, &old)) { puts("cannot patch"); exit(2); }
    f[0] = 0xe9; *(LONG *)(f + 1) = (LONG)((BYTE *)to - (f + 5));
}

typedef struct { int alloc; union { char buf[16]; char *p; } u; int len, cap; } Str;

/* 1 = finished; also checks that the result fits the column. */
static int Fit(const char *text, float sx, float sy, float *scale, int *fits)
{
    void *(__cdecl *fit)(const char *, int, int *, float *, Str *) = (void *)(X + 0xfd20);
    static Str s; static float sc[2]; static int box[2]; static char copy[64];
    memset(&s, 0, sizeof s); s.cap = 15; g_calls = 0;
    sc[0] = sx; sc[1] = sy; box[0] = (int)(102 * sx); box[1] = (int)(26 * sy); strcpy(copy, text);
    if (setjmp(g_out)) return 0;
    fit(copy, 1, box, sc, &s);
    int m[2]; Measure(1, s.cap >= 16 ? s.u.p : s.u.buf, m);
    *scale = sc[0] / sx; *fits = m[0] * sc[0] <= box[0] * 1.002f && m[1] * sc[1] <= box[1] * 1.002f;
    if (s.cap >= 16) free(s.u.p);
    return 1;
}

static const char *plain[] = { "W", "Up", "Left Mouse Button", "CTRL", "ENTER", "SPACE", "C", "SHIFT", "Right Mouse Button",
    "Page Down", "Mouse Wheel Up", "Mouse Wheel Down", "BACKSPACE", "F7", "I" };
static const char *mod[] = { "W or LS", "Left Mouse Button or RT", "ENTER or Y", "SPACE or A", "C or B", "SHIFT or L3",
    "Right Mouse Button or LT", "R or X", "Mouse Wheel Up or RB", "Mouse Wheel Down or LB", "O or Back", "I or D-pad Up",
    "M or D-pad Down", "F8 or D-pad Right", "F7 or D-pad Left", "F or R3" };

static int Sweep(const char *what, const char **n, int count, int print)
{
    static const float res[][2] = { { 3.2f, 2.4f }, { 1, 1 }, { 1.28f, 1.28f }, { 2.4f, 1.8f }, { 4.8f, 3.6f } };
    int hang = 0, total = 0, big = 0; float least = 9;
    for (int i = 0; i < count; i++) {
        int h = 0, k = 0;
        for (int r = 0; r < 5; r++) for (int pc = 0; pc < 2; pc++)
            for (g_cw = 4.5f; g_cw < 8; g_cw += 0.1f) for (g_lh = 10; g_lh < 20; g_lh += 1) {
                float s; int ok;
                _controlfp(pc ? _PC_53 : _PC_24, _MCW_PC);     /* Direct3D sets 24 bits */
                k++;
                if (!Fit(n[i], res[r][0], res[r][1], &s, &ok)) h++; else { big += !ok; if (s < least) least = s; }
                _controlfp(_PC_53, _MCW_PC);
            }
        if (print && h) printf("      hangs in %4d of %d font sizes: %s\n", h, k, n[i]);
        hang += h; total += k;
    }
    printf("%-38s hangs %d of %d, too big %d, smallest size %.2f\n", what, hang, total, big, least);
    return hang + big;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 2 || !SetCurrentDirectoryA(argv[1])) return 2;
    SetDllDirectoryA(argv[1]);
    char path[MAX_PATH]; GetFullPathNameA("Xenus.exe", MAX_PATH, path, NULL);
    X = (BYTE *)LoadLibraryExA(path, NULL, DONT_RESOLVE_DLL_REFERENCES);
    if (!X || memcmp(X + 0xfd20, "\x83\xec\x10\x53", 4)) { printf("Xenus.exe not loaded or another build (%lu)\n", GetLastError()); return 2; }
    printf("Xenus.exe at %p\n", (void *)X);
    Jump(0x59330, Measure); Jump(0x5aeda, Space); Jump(0x5af4e, Alnum); Jump(0x59564, New); Jump(0x59cb9, Del);
    Sweep("original code, the game's names", plain, sizeof plain / sizeof *plain, 1);
    int before = Sweep("original code, names with buttons", mod, sizeof mod / sizeof *mod, 1);
    HMODULE px = LoadLibraryA("DINPUT.dll");
    int (*Fix)(void) = px ? (void *)GetProcAddress(px, "FixTextFit") : NULL;
    if (!Fix || !Fix()) { puts("FAIL  fix not applied"); return 1; }
    int bad = Sweep("fixed code, the game's names", plain, sizeof plain / sizeof *plain, 1);
    bad += Sweep("fixed code, names with buttons", mod, sizeof mod / sizeof *mod, 1);
    printf("%s  freeze reproduced before the fix: %s, problems after: %d\n", bad ? "FAIL" : "PASS", before ? "yes" : "NO", bad);
    return bad != 0 || !before;
}