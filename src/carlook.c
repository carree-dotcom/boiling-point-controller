/* Looking around in a car. Included by dinput.c.
 *
 * In a car the game steers with the mouse, except in the "alternative" camera where the mouse
 * looks around. So in the other two cameras the right stick is kept away from the mouse.
 * In the chase camera it turns the view: our angles are added to the direction the game puts
 * the camera in; it then looks for walls and aims at the car itself. Inside, the stick does
 * nothing: the game has no car interior, so looking around there shows an empty space.
 * Boats, tanks and aircraft use the mouse to aim or fly and are left alone. */

typedef BYTE (__cdecl *XCameraGet_t)(BYTE);
static XCameraGet_t g_xCamera;
static int g_lookFixed;                 /* 1 = camera patched, -1 = unknown game.dll */
static float g_lookYaw, g_lookUp;       /* game thread only, right and up are positive */
static float g_lookIdle;                /* seconds since the stick was released */
#define CAM_CAR 1                       /* XCameraGet slot; 0 = inside, 1 = chase, 2 = alternative */

/* Instead of AnglesToQuat, called for the direction from the car to the chase camera. */
__attribute__((force_align_arg_pointer)) static void __cdecl CarChase(const float *dir, float *quat)
{
    const float a[3] = { dir[0] + g_lookUp, dir[1] + g_lookYaw, dir[2] };
    (*(void (__cdecl **)(const float *, float *))0x620e9474)(a, quat);
}

/* Game thread. */
#ifdef BPC_TEST
__declspec(dllexport)
#else
static
#endif
int FixCarLook(void)
{
    BYTE *g = (BYTE *)GetModuleHandleA("game.dll");
    HMODULE v = GetModuleHandleA("vital.dll");
    if (g_lookFixed || !g || !v) return g_lookFixed;
    g_lookFixed = -1;
    g_xCamera = (XCameraGet_t)(void *)GetProcAddress(v, "?XCameraGet@@YAEE@Z");
    if (g != (BYTE *)0x62000000 || !g_xCamera || !g_clGetFocus) return -1;
    static const char kChase[] = "\xff\x15\x74\x94\x0e\x62";
    if (memcmp(g + 0x30c89, "\x8d\x87\xcc\x0f\x00\x00\x50", 7) || memcmp(g + 0x30c95, kChase, 6)) return -1;
    if (Patch(g + 0x30c95, 0xe8, (const void *)CarChase, kChase, 6)) g_lookFixed = 1;
    return g_lookFixed;
}

/* Game thread, every frame. x and y: the right stick. Returns 1 to keep it away from the mouse. */
static int CarLook(DWORD type, float x, float y, float dt, float speed, float back)
{
    if (type != TAG('e', 'c', 'a', 'r') || speed <= 0) { g_lookYaw = g_lookUp = 0; return 0; }
    if (!g_lookFixed && FixCarLook()) Log(g_lookFixed > 0 ? "looking around in cars is on" : "car camera not recognised, the right stick steers");
    if (g_lookFixed <= 0) return 0;
    const int cam = g_xCamera(CAM_CAR);
    if (cam != 1) { g_lookYaw = g_lookUp = 0; return cam == 0; }
    if (dt > 0.1f) dt = 0.1f;
    speed *= 3.1415927f / 180;
    g_lookYaw += x * speed * dt;
    g_lookUp  += y * speed * 0.6f * dt;
    if (x || y) g_lookIdle = 0;
    else if ((g_lookIdle += dt) > back && back > 0) {       /* back to straight ahead */
        const float keep = expf(-5 * dt);
        g_lookYaw *= keep; g_lookUp *= keep;
        if (fabsf(g_lookYaw) < 0.002f && fabsf(g_lookUp) < 0.002f) g_lookYaw = g_lookUp = 0;
    }
    g_lookYaw = remainderf(g_lookYaw, 2 * 3.1415927f);      /* all the way round */
    if (g_lookUp > 0.35f) g_lookUp = 0.35f;
    if (g_lookUp < -1.1f) g_lookUp = -1.1f;
    return 1;
}

#ifdef BPC_TEST
__declspec(dllexport) void TestLookAt(float yaw, float up) { g_lookYaw = yaw; g_lookUp = up; }
__declspec(dllexport) void TestFocusFn(void *f) { g_clGetFocus = (clGetFocus_t)f; }
__declspec(dllexport) float TestLook(int up) { return up ? g_lookUp : g_lookYaw; }
__declspec(dllexport) void TestLookOn(int on)
{
    g_xCamera = (XCameraGet_t)(void *)GetProcAddress(GetModuleHandleA("vital.dll"), "?XCameraGet@@YAEE@Z");
    g_lookFixed = on ? 1 : -1;
}
#endif
