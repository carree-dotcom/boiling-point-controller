/* Looking around in a car. Included by dinput.c.
 *
 * In a car the game steers with the mouse, except in the "alternative" camera where the mouse
 * looks around. So in the other two cameras the right stick is kept away from the mouse and
 * turns the view here. Boats, tanks and aircraft use the mouse to aim or fly and are left alone.
 *
 * Inside view: the car's own angles, turned by ours. Chase view: our angles are added to the
 * direction the game puts the camera in; it then looks for walls and aims at the car itself.
 * The game's angles: pitch, yaw, roll in radians, forward = +z, yaw to the right, pitch down. */

typedef BYTE (__cdecl *XCameraGet_t)(BYTE);
static XCameraGet_t g_xCamera;
static int g_lookFixed;                 /* 1 = both places patched, -1 = unknown game.dll */
static float g_lookYaw, g_lookUp;       /* game thread only, right and up are positive */
static float g_lookIdle;                /* seconds since the stick was released */
#define CAM_CAR 1                       /* XCameraGet slot; 0 = inside, 1 = chase, 2 = alternative */

static void AnglesToMatrix(const float *a, float m[3][3])
{
    const float sp = sinf(a[0]), cp = cosf(a[0]), sy = sinf(a[1]), cy = cosf(a[1]), sr = sinf(a[2]), cr = cosf(a[2]);
    m[0][0] = cy * cr + sy * sp * sr; m[0][1] = sy * sp * cr - cy * sr; m[0][2] = sy * cp;
    m[1][0] = cp * sr;                m[1][1] = cp * cr;                m[1][2] = -sp;
    m[2][0] = cy * sp * sr - sy * cr; m[2][1] = sy * sr + cy * sp * cr; m[2][2] = cy * cp;
}

/* Turns the angles by yaw and up, seen from inside the car: on a slope or leaning over,
 * looking sideways keeps the horizon where it belongs. */
static void TurnAngles(float *a, float yaw, float up)
{
    const float look[3] = { -up, yaw, 0 };
    float m[3][3], l[3][3], r[3][3];
    AnglesToMatrix(a, m); AnglesToMatrix(look, l);
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) r[i][j] = m[i][0] * l[0][j] + m[i][1] * l[1][j] + m[i][2] * l[2][j];
    const float s = r[1][2] > 1 ? 1 : r[1][2] < -1 ? -1 : r[1][2];
    a[0] = -asinf(s); a[1] = atan2f(r[0][2], r[2][2]); a[2] = atan2f(r[1][0], r[1][1]);
}

/* Instead of t_entity::GetViewParams, called by the car for the inside view. The view has the
 * opposite sign of the car's angles. */
__attribute__((thiscall, force_align_arg_pointer)) static void CarInside(const BYTE *car, float *pos, float *view)
{
    (*(void (__attribute__((thiscall)) **)(const BYTE *, float *, float *))0x620e99c0)(car, pos, view);
    if ((!g_lookYaw && !g_lookUp) || g_clGetFocus(FOCUS_INPUT) != *(const short *)(car + 0x14) || g_xCamera(CAM_CAR)) return;
    float a[3] = { -view[0], -view[1], -view[2] };
    TurnAngles(a, g_lookYaw, g_lookUp);
    for (int i = 0; i < 3; i++) view[i] = -a[i];
}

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
    static const char kInside[] = "\xff\x15\xc0\x99\x0e\x62", kChase[] = "\xff\x15\x74\x94\x0e\x62";
    if (memcmp(g + 0x2c051, "\x53\x56\x8b\xcf", 4) || memcmp(g + 0x2c055, kInside, 6) || memcmp(g + 0x30c89, "\x8d\x87\xcc\x0f\x00\x00\x50", 7)
        || memcmp(g + 0x30c95, kChase, 6)) return -1;
    if (Patch(g + 0x2c055, 0xe8, (const void *)CarInside, kInside, 6) && Patch(g + 0x30c95, 0xe8, (const void *)CarChase, kChase, 6)) g_lookFixed = 1;
    return g_lookFixed;
}

/* Game thread, every frame. x and y: the right stick. Returns 1 if it was used for looking. */
static int CarLook(DWORD type, float x, float y, float dt, float speed, float back)
{
    if (type != TAG('e', 'c', 'a', 'r') || speed <= 0) { g_lookYaw = g_lookUp = 0; return 0; }
    if (!g_lookFixed && FixCarLook()) Log(g_lookFixed > 0 ? "looking around in cars is on" : "car camera not recognised, the right stick steers");
    if (g_lookFixed <= 0) return 0;
    const int cam = g_xCamera(CAM_CAR);
    if (cam > 1) { g_lookYaw = g_lookUp = 0; return 0; }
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
    const float side = cam ? 3.1415927f : 2.4f, down = cam ? 1.1f : 0.6f, up = cam ? 0.35f : 0.6f;
    if (cam) g_lookYaw = remainderf(g_lookYaw, 2 * side);   /* all the way round */
    else if (g_lookYaw > side) g_lookYaw = side;            /* not through your own neck */
    else if (g_lookYaw < -side) g_lookYaw = -side;
    if (g_lookUp > up) g_lookUp = up;
    if (g_lookUp < -down) g_lookUp = -down;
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
