/* Linked into the TEST build of the DLL only: a simulated controller. */
#include <windows.h>
#include <xinput.h>

static XINPUT_STATE g_state;
static LONG g_connected = 1;

DWORD WINAPI TestXInput(DWORD i, XINPUT_STATE *s)
{
    if (i != 0 || !g_connected) return ERROR_DEVICE_NOT_CONNECTED;
    *s = g_state;
    return ERROR_SUCCESS;
}
__declspec(dllexport) void TestSetPad(const XINPUT_GAMEPAD *p) { g_state.Gamepad = *p; g_state.dwPacketNumber++; }
__declspec(dllexport) void TestConnect(LONG on) { g_connected = on; }
volatile LONG g_realMouse;
__declspec(dllexport) LONG TestRealMouse(void) { return InterlockedExchange(&g_realMouse, 0); }
