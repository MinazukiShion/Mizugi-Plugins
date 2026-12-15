#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "MQBasePlugin.h"

#define SAFE_MOVE_PRODUCT 0x55534D31
#define SAFE_MOVE_PLUGIN  0x53414631

HINSTANCE g_Module = nullptr;
static HHOOK g_Hook = nullptr;
bool g_Enabled = true;
static bool g_SuppressRight = false;
static bool g_SuppressSpace = false;

static bool LeftButtonDown()
{
    return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
}

static LRESULT CALLBACK SafeMoveMessageHook(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HC_ACTION && wParam == PM_REMOVE) {
        MSG *message = reinterpret_cast<MSG*>(lParam);
        switch (message->message) {
        case WM_RBUTTONDOWN:
            if (g_Enabled && LeftButtonDown()) {
                g_SuppressRight = true;
                message->message = WM_NULL;
            } else {
                g_SuppressRight = false;
            }
            break;
        case WM_RBUTTONUP:
            if (g_SuppressRight) {
                g_SuppressRight = false;
                message->message = WM_NULL;
            }
            break;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (g_Enabled && message->wParam == VK_SPACE && LeftButtonDown()) {
                g_SuppressSpace = true;
                message->message = WM_NULL;
            } else {
                g_SuppressSpace = false;
            }
            break;
        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (g_SuppressSpace && message->wParam == VK_SPACE) {
                g_SuppressSpace = false;
                message->message = WM_NULL;
            }
            break;
        case WM_CANCELMODE:
            g_SuppressRight = false;
            g_SuppressSpace = false;
            break;
        }
    }
    return CallNextHookEx(g_Hook, code, wParam, lParam);
}

bool SafeMoveInstallHook()
{
    if (g_Hook) return true;
    g_Hook = SetWindowsHookExW(WH_GETMESSAGE, SafeMoveMessageHook, g_Module, GetCurrentThreadId());
    return g_Hook != nullptr;
}

void SafeMoveUninstallHook()
{
    if (g_Hook) UnhookWindowsHookEx(g_Hook);
    g_Hook = nullptr;
    g_SuppressRight = false;
    g_SuppressSpace = false;
}

class SafeMovePlugin : public MQStationPlugin {
public:
    void GetPlugInID(DWORD *product, DWORD *id) override { *product = SAFE_MOVE_PRODUCT; *id = SAFE_MOVE_PLUGIN; }
    const char *GetPlugInName() override { return "Mizugi Safe Move v1.0"; }
    const wchar_t *EnumString() override { return L"安全移动（防止误粘连）"; }
    BOOL Initialize() override {
        g_Enabled = SafeMoveInstallHook();
        return TRUE;
    }
    void Exit() override { SafeMoveUninstallHook(); }
    BOOL IsActivated(MQDocument) override { return g_Enabled ? TRUE : FALSE; }
    BOOL Activate(MQDocument, BOOL flag) override {
        if (flag && !g_Hook) return FALSE;
        g_Enabled = flag != FALSE;
        if (!g_Enabled) {
            g_SuppressRight = false;
            g_SuppressSpace = false;
        }
        return flag;
    }
    bool ExecuteCallback(MQDocument, void*) override { return true; }
};

MQBasePlugin *GetPluginClass()
{
    static SafeMovePlugin plugin;
    return &plugin;
}

BOOL APIENTRY DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) g_Module = instance;
    return TRUE;
}
