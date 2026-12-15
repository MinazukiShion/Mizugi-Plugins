#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <vector>
#include "MQBasePlugin.h"

#define LOCAL_PLUS_PRODUCT 0x55534D31
#define LOCAL_PLUS_PLUGIN  0x4C505231

namespace {

HINSTANCE g_instance = nullptr;
HWND g_main = nullptr;
HWND g_timerWindow = nullptr;
HWND g_panel = nullptr;
HWND g_extension = nullptr;
HWND g_shapeControl = nullptr;
HWND g_childrenControl = nullptr;
UINT_PTR g_timer = 0;
int g_originalPanelWidth = 0;
int g_originalPanelHeight = 0;
bool g_exiting = false;
FILE *g_log = nullptr;

MQDocument g_document = nullptr;

const wchar_t *const kTimerClass = L"MizugiLocalPlusTimer";
const wchar_t *const kExtensionClass = L"MizugiLocalPlusExtension";
const UINT_PTR kTimerId = 0x4C50;
const int kExtensionHeight = 112;
const int kMinimumPanelWidth = 520;
const int kModeAxis = 4101;
const int kModeObjectAxis = 4102;
const int kModeObject = 4103;
const int kLinkChildren = 4104;

int g_mode = kModeObjectAxis;
bool g_linkChildren = true;

struct AxisSnapshot {
    UINT uniqueId;
    MQMatrix matrix;
};
std::vector<AxisSnapshot> g_axes;
UINT g_currentObjectId = 0;
bool g_snapshotValid = false;
bool g_restorePending = false;
bool g_restoring = false;

void Log(const char *format, ...)
{
    if (!g_log) return;
    std::fprintf(g_log, "t=%llu ", static_cast<unsigned long long>(GetTickCount64()));
    va_list args;
    va_start(args, format);
    std::vfprintf(g_log, format, args);
    va_end(args);
    std::fputc('\n', g_log);
    std::fflush(g_log);
}

UINT CurrentObjectId(MQDocument doc)
{
    if (!doc) return 0;
    MQObject obj = doc->GetObject(doc->GetCurrentObjectIndex());
    return obj ? obj->GetUniqueID() : 0;
}

void InvalidateSnapshot()
{
    g_axes.clear();
    g_currentObjectId = 0;
    g_snapshotValid = false;
}

void CancelSnapshot()
{
    InvalidateSnapshot();
    g_restorePending = false;
}

void CaptureSnapshot(MQDocument doc)
{
    InvalidateSnapshot();
    if (!doc) return;
    g_axes.reserve(doc->GetObjectCount());
    for (int i = 0; i < doc->GetObjectCount(); ++i){
        MQObject obj = doc->GetObject(i);
        if (!obj) continue;
        AxisSnapshot item;
        item.uniqueId = obj->GetUniqueID();
        item.matrix = obj->GetLocalMatrix();
        g_axes.push_back(item);
    }
    g_currentObjectId = CurrentObjectId(doc);
    g_snapshotValid = true;
}

bool StructureMatches(MQDocument doc)
{
    if (!doc || doc->GetObjectCount() != static_cast<int>(g_axes.size())) return false;
    if (CurrentObjectId(doc) != g_currentObjectId) return false;
    for (int i = 0; i < doc->GetObjectCount(); ++i){
        MQObject obj = doc->GetObject(i);
        if (!obj || obj->GetUniqueID() != g_axes[i].uniqueId) return false;
    }
    return true;
}

bool MatrixDiffers(const MQMatrix& a, const MQMatrix& b)
{
    for (int i = 0; i < 16; ++i){
        if (std::fabs(a.t[i] - b.t[i]) > 0.00001f) return true;
    }
    return false;
}

bool AxesDiffer(MQDocument doc)
{
    for (int i = 0; i < doc->GetObjectCount(); ++i){
        MQObject obj = doc->GetObject(i);
        if (obj && MatrixDiffers(obj->GetLocalMatrix(), g_axes[i].matrix)) return true;
    }
    return false;
}

void Dump(MQDocument doc, const char *reason)
{
    if (!g_log || !doc) return;
    Log("STATE reason=%s mode=%d link=%d objects=%d current=%u", reason, g_mode,
        g_linkChildren ? 1 : 0, doc->GetObjectCount(), CurrentObjectId(doc));
    for (int i = 0; i < doc->GetObjectCount(); ++i){
        MQObject obj = doc->GetObject(i);
        if (!obj) continue;
        MQPoint t = obj->GetTranslation();
        MQPoint s = obj->GetScaling();
        MQAngle r = obj->GetRotation();
        MQPoint raw0 = obj->GetVertexCount() ? obj->GetVertex(0) : MQPoint(0,0,0);
        Log("OBJ i=%d uid=%u T=%.6g,%.6g,%.6g R=%.6g,%.6g,%.6g S=%.6g,%.6g,%.6g raw0=%.6g,%.6g,%.6g",
            i, obj->GetUniqueID(), t.x,t.y,t.z, r.head,r.pich,r.bank, s.x,s.y,s.z,
            raw0.x,raw0.y,raw0.z);
    }
}

bool IsLocalPanel(HWND hwnd)
{
    if (!hwnd || !IsWindowVisible(hwnd)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return false;
    if (g_main && GetWindow(hwnd, GW_OWNER) != g_main) return false;

    wchar_t className[64] = {};
    GetClassNameW(hwnd, className, 64);
    if (wcscmp(className, L"MTApplicationWindow") != 0) return false;

    wchar_t title[128] = {};
    GetWindowTextW(hwnd, title, 128);
    return wcscmp(title, L"局部轴") == 0
        || wcscmp(title, L"ローカル") == 0
        || wcscmp(title, L"Local") == 0;
}

BOOL CALLBACK FindLocalPanelProc(HWND hwnd, LPARAM param)
{
    if (IsLocalPanel(hwnd)){
        *reinterpret_cast<HWND *>(param) = hwnd;
        return FALSE;
    }
    return TRUE;
}

HWND FindLocalPanel()
{
    HWND found = nullptr;
    EnumWindows(FindLocalPanelProc, reinterpret_cast<LPARAM>(&found));
    return found;
}

struct NativeControls {
    HWND shape;
    HWND children;
};

BOOL CALLBACK FindNativeControlsProc(HWND hwnd, LPARAM param)
{
    NativeControls *result = reinterpret_cast<NativeControls *>(param);
    if (GetParent(hwnd) != g_panel || !IsWindowVisible(hwnd)) return TRUE;
    wchar_t className[64] = {};
    GetClassNameW(hwnd, className, 64);
    if (wcscmp(className, L"MTApplicationWindow") != 0) return TRUE;
    if (!result->shape) result->shape = hwnd;
    else if (!result->children){
        result->children = hwnd;
        return FALSE;
    }
    return TRUE;
}

NativeControls FindNativeControls()
{
    NativeControls result = {};
    if (g_panel) EnumChildWindows(g_panel, FindNativeControlsProc, reinterpret_cast<LPARAM>(&result));
    return result;
}

bool ReadNativeCheck(HWND control, bool& checked)
{
    if (!control || !IsWindow(control)) return false;
    RECT rect;
    GetWindowRect(control, &rect);
    const int width = (std::max)(1, static_cast<int>(rect.right - rect.left));
    const int height = (std::max)(1, static_cast<int>(rect.bottom - rect.top));
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
    if (!dc || !bitmap){
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        return false;
    }
    HGDIOBJ old = SelectObject(dc, bitmap);
    const BOOL printed = PrintWindow(control, dc, PW_RENDERFULLCONTENT);
    int green = 0;
    if (printed){
        for (int y = 0; y < height; ++y){
            for (int x = 0; x < width && x < 24; ++x){
                const COLORREF color = GetPixel(dc, x, y);
                const int r = GetRValue(color), g = GetGValue(color), b = GetBValue(color);
                if (g > 100 && g > r + 30 && g > b + 20) ++green;
            }
        }
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    if (!printed) return false;
    checked = green > 5;
    return true;
}

bool SetNativeCheck(HWND control, bool desired)
{
    bool current = false;
    if (!ReadNativeCheck(control, current)) return false;
    if (current != desired){
        const LPARAM point = MAKELPARAM(10, 10);
        SendMessageW(control, WM_LBUTTONDOWN, MK_LBUTTON, point);
        SendMessageW(control, WM_LBUTTONUP, 0, point);
    }
    bool verified = false;
    return ReadNativeCheck(control, verified) && verified == desired;
}

void ApplyNativeOptions()
{
    NativeControls controls = FindNativeControls();
    g_shapeControl = controls.shape;
    g_childrenControl = controls.children;
    if (!controls.shape || !controls.children){
        Log("NATIVE_OPTIONS_NOT_FOUND shape=%p children=%p", controls.shape, controls.children);
        return;
    }

    EnableWindow(controls.shape, TRUE);
    EnableWindow(controls.children, TRUE);
    const bool shape = SetNativeCheck(controls.shape, g_mode != kModeAxis);
    const bool children = SetNativeCheck(controls.children, g_linkChildren);
    EnableWindow(controls.shape, shape ? FALSE : TRUE);
    EnableWindow(controls.children, children ? FALSE : TRUE);
    Log("NATIVE_OPTIONS mode=%d link=%d shape_sync=%d children_sync=%d", g_mode,
        g_linkChildren ? 1 : 0, shape ? 1 : 0, children ? 1 : 0);
}

void SetControlFont(HWND control)
{
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
}

HWND CreateControl(DWORD style, const wchar_t *className, const wchar_t *text,
    int x, int y, int width, int height, HWND parent, int id)
{
    HWND control = CreateWindowExW(0, className, text,
        WS_CHILD | WS_VISIBLE | style,
        x, y, width, height, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_instance, nullptr);
    if (control) SetControlFont(control);
    return control;
}

LRESULT CALLBACK ExtensionProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message){
    case WM_CREATE:
        CreateControl(0, L"STATIC", L"LocalPlus（接管原生［形状／子级］）", 10, 5, 490, 20, hwnd, 0);
        CreateControl(WS_GROUP | BS_AUTORADIOBUTTON, L"BUTTON", L"仅坐标轴", 10, 28, 145, 24, hwnd, kModeAxis);
        CreateControl(BS_AUTORADIOBUTTON, L"BUTTON", L"对象＋坐标轴", 165, 28, 165, 24, hwnd, kModeObjectAxis);
        CreateControl(BS_AUTORADIOBUTTON, L"BUTTON", L"仅对象", 340, 28, 140, 24, hwnd, kModeObject);
        CreateControl(BS_AUTOCHECKBOX, L"BUTTON", L"联动子级", 10, 56, 145, 24, hwnd, kLinkChildren);
        CreateControl(0, L"STATIC", L"仅对象：保留原生顶点变换，操作后恢复全部局部轴", 165, 58, 340, 22, hwnd, 0);
        CheckRadioButton(hwnd, kModeAxis, kModeObject, g_mode);
        CheckDlgButton(hwnd, kLinkChildren, g_linkChildren ? BST_CHECKED : BST_UNCHECKED);
        return 0;

    case WM_COMMAND:
        if (HIWORD(wparam) == BN_CLICKED){
            const int id = LOWORD(wparam);
            if (id >= kModeAxis && id <= kModeObject){
                g_mode = id;
                CheckRadioButton(hwnd, kModeAxis, kModeObject, id);
            }else if (id == kLinkChildren){
                g_linkChildren = SendMessageW(reinterpret_cast<HWND>(lparam), BM_GETCHECK, 0, 0) == BST_CHECKED;
            }else{
                break;
            }
            CancelSnapshot();
            ApplyNativeOptions();
            if (g_document) CaptureSnapshot(g_document);
            Log("UI_OPTIONS mode=%d link=%d", g_mode, g_linkChildren ? 1 : 0);
            return 0;
        }
        break;

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        SetBkMode(reinterpret_cast<HDC>(wparam), TRANSPARENT);
        SetTextColor(reinterpret_cast<HDC>(wparam), GetSysColor(COLOR_WINDOWTEXT));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_3DFACE));

    case WM_ERASEBKGND:
        {
            RECT rect;
            GetClientRect(hwnd, &rect);
            FillRect(reinterpret_cast<HDC>(wparam), &rect, GetSysColorBrush(COLOR_3DFACE));
        }
        return 1;

    case WM_DESTROY:
        if (g_extension == hwnd) g_extension = nullptr;
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void LayoutExtension()
{
    if (!g_panel || !g_extension || !IsWindow(g_panel) || !IsWindow(g_extension)) return;
    RECT client;
    GetClientRect(g_panel, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    SetWindowPos(g_extension, HWND_TOP, 0, height - kExtensionHeight,
        width, kExtensionHeight, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void DetachPanel(bool resizeBack)
{
    if (g_shapeControl && IsWindow(g_shapeControl)) EnableWindow(g_shapeControl, TRUE);
    if (g_childrenControl && IsWindow(g_childrenControl)) EnableWindow(g_childrenControl, TRUE);
    g_shapeControl = nullptr;
    g_childrenControl = nullptr;
    if (g_extension && IsWindow(g_extension)) DestroyWindow(g_extension);
    g_extension = nullptr;
    if (resizeBack && g_panel && IsWindow(g_panel) && g_originalPanelHeight > 0){
        SetWindowPos(g_panel, nullptr, 0, 0, g_originalPanelWidth, g_originalPanelHeight,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    g_panel = nullptr;
    g_originalPanelWidth = 0;
    g_originalPanelHeight = 0;
    CancelSnapshot();
}

void AttachPanel(HWND panel)
{
    RECT rect;
    GetWindowRect(panel, &rect);
    g_panel = panel;
    g_originalPanelWidth = rect.right - rect.left;
    g_originalPanelHeight = rect.bottom - rect.top;

    g_extension = CreateWindowExW(0, kExtensionClass, nullptr,
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
        0, 0, 10, kExtensionHeight, panel, nullptr, g_instance, nullptr);
    if (!g_extension){
        g_panel = nullptr;
        g_originalPanelWidth = 0;
        g_originalPanelHeight = 0;
        return;
    }

    SetWindowPos(panel, nullptr, 0, 0,
        (std::max)(g_originalPanelWidth, kMinimumPanelWidth),
        g_originalPanelHeight + kExtensionHeight,
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    LayoutExtension();
    ApplyNativeOptions();
    if (g_document) CaptureSnapshot(g_document);
    Log("PANEL_ATTACH panel=%p extension=%p", panel, g_extension);
}

void SyncPanel()
{
    HWND found = FindLocalPanel();
    if (!found){
        if (g_panel) DetachPanel(false);
        return;
    }
    if (g_panel != found){
        if (g_panel) DetachPanel(false);
        AttachPanel(found);
        return;
    }
    if (!g_extension || !IsWindow(g_extension)){
        RECT rect;
        GetWindowRect(found, &rect);
        g_originalPanelHeight = rect.bottom - rect.top - kExtensionHeight;
        AttachPanel(found);
        return;
    }

    RECT rect;
    GetWindowRect(found, &rect);
    const int width = rect.right - rect.left;
    const int height = rect.bottom - rect.top;
    const int requiredHeight = g_originalPanelHeight + kExtensionHeight;
    bool nativeLayoutChanged = false;
    if (width < kMinimumPanelWidth || height < requiredHeight){
        SetWindowPos(found, nullptr, 0, 0,
            (std::max)(width, kMinimumPanelWidth), (std::max)(height, requiredHeight),
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        nativeLayoutChanged = true;
    }
    LayoutExtension();

    if (nativeLayoutChanged || !g_shapeControl || !IsWindow(g_shapeControl)
        || !g_childrenControl || !IsWindow(g_childrenControl)
        || IsWindowEnabled(g_shapeControl) || IsWindowEnabled(g_childrenControl)){
        ApplyNativeOptions();
    }
}

LRESULT CALLBACK TimerProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message){
    case WM_CREATE:
        g_timer = SetTimer(hwnd, kTimerId, 100, nullptr);
        return 0;
    case WM_TIMER:
        if (wparam == kTimerId && !g_exiting) SyncPanel();
        return 0;
    case WM_DESTROY:
        if (g_timer) KillTimer(hwnd, g_timer);
        g_timer = 0;
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

bool RegisterWindowClasses()
{
    WNDCLASSEXW timer = {};
    timer.cbSize = sizeof(timer);
    timer.lpfnWndProc = TimerProc;
    timer.hInstance = g_instance;
    timer.lpszClassName = kTimerClass;
    if (!RegisterClassExW(&timer) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    WNDCLASSEXW extension = {};
    extension.cbSize = sizeof(extension);
    extension.lpfnWndProc = ExtensionProc;
    extension.hInstance = g_instance;
    extension.hCursor = LoadCursor(nullptr, IDC_ARROW);
    extension.hbrBackground = GetSysColorBrush(COLOR_3DFACE);
    extension.lpszClassName = kExtensionClass;
    if (!RegisterClassExW(&extension) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    return true;
}

class LocalPlusPlugin : public MQStationPlugin
{
public:
    void GetPlugInID(DWORD *product, DWORD *id) override
    {
        *product = LOCAL_PLUS_PRODUCT;
        *id = LOCAL_PLUS_PLUGIN;
    }
    const char *GetPlugInName() override { return "LocalPlus v1.0"; }
    const wchar_t *EnumString() override { return L"LocalPlus 局部轴增强"; }

    BOOL Initialize() override
    {
        wchar_t logPath[MAX_PATH] = {};
        if (GetEnvironmentVariableW(L"LOCALPLUS_LOG", logPath, MAX_PATH) > 0){
            g_log = _wfopen(logPath, L"w");
        }
        g_exiting = false;
        g_main = MQ_GetWindowHandle();
        if (!RegisterWindowClasses()) return FALSE;
        g_timerWindow = CreateWindowExW(0, kTimerClass, nullptr, 0,
            0, 0, 0, 0, HWND_MESSAGE, nullptr, g_instance, nullptr);
        if (!g_timerWindow) return FALSE;
        Log("INITIALIZE");
        return TRUE;
    }

    void Exit() override
    {
        g_exiting = true;
        DetachPanel(true);
        if (g_timerWindow && IsWindow(g_timerWindow)) DestroyWindow(g_timerWindow);
        g_timerWindow = nullptr;
        g_document = nullptr;
        Log("EXIT");
        if (g_log) std::fclose(g_log);
        g_log = nullptr;
    }

    BOOL Activate(MQDocument, BOOL) override { return FALSE; }
    BOOL IsActivated(MQDocument) override { return FALSE; }

    void OnNewDocument(MQDocument doc, const char *, NEW_DOCUMENT_PARAM&) override
    {
        g_document = doc;
        CancelSnapshot();
    }
    void OnInsertDocument(MQDocument doc, const char *, INSERT_DOCUMENT_PARAM&) override
    {
        g_document = doc;
        CancelSnapshot();
    }
    void OnEndDocument(MQDocument doc) override
    {
        if (g_document == doc) g_document = nullptr;
        CancelSnapshot();
    }
    void OnUpdateObjectList(MQDocument doc) override
    {
        g_document = doc;
        CancelSnapshot();
    }
    BOOL OnUndo(MQDocument doc, int) override
    {
        g_document = doc;
        CancelSnapshot();
        Log("UNDO");
        return FALSE;
    }
    BOOL OnRedo(MQDocument doc, int) override
    {
        g_document = doc;
        CancelSnapshot();
        Log("REDO");
        return FALSE;
    }

    void OnObjectModified(MQDocument doc) override
    {
        g_document = doc;
        if (g_restoring) return;
        if (g_mode != kModeObject || !g_snapshotValid || !g_panel || !IsWindowVisible(g_panel)){
            InvalidateSnapshot();
            return;
        }
        if (!StructureMatches(doc)){
            CancelSnapshot();
            Log("SNAPSHOT_REJECTED structure_changed");
            return;
        }
        if (!AxesDiffer(doc)){
            CaptureSnapshot(doc);
            return;
        }

        Dump(doc, "native_before_restore");
        g_snapshotValid = false;
        g_restorePending = true;
        BeginCallback(nullptr);
    }

    void OnDraw(MQDocument doc, MQScene, int, int) override
    {
        g_document = doc;
        if (!g_snapshotValid && !g_restorePending && !g_restoring
            && g_panel && IsWindowVisible(g_panel)){
            CaptureSnapshot(doc);
        }
    }

protected:
    bool ExecuteCallback(MQDocument doc, void *) override
    {
        if (!doc || !g_restorePending || g_restoring) return false;
        if (!StructureMatches(doc)){
            CancelSnapshot();
            Log("RESTORE_CANCELLED structure_changed");
            return false;
        }

        g_restoring = true;
        for (int i = 0; i < doc->GetObjectCount(); ++i){
            MQObject obj = doc->GetObject(i);
            if (obj) obj->SetLocalMatrix(g_axes[i].matrix);
        }
        g_restoring = false;
        g_restorePending = false;
        CaptureSnapshot(doc);
        Dump(doc, "after_restore");
        return true;
    }
};

} // namespace

BOOL APIENTRY DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH){
        g_instance = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}

MQBasePlugin *GetPluginClass()
{
    static LocalPlusPlugin plugin;
    return &plugin;
}
