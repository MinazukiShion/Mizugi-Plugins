#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <vector>
#include <memory>
#include <string>
#include <cstdio>
#include "MQBasePlugin.h"
#include "MQWidget.h"
#include "MQSelectOperation.h"
#include "MizugiNativeSelection.h"
#include "UVAlgorithms.h"

#define UV_PRODUCT 0x55563631
#define UV_PLUGIN  0x51A2E601

struct UVFaceRef {
    int object;
    int face;
};

struct UVLineBatch {
    std::vector<MQPoint> vertices;
};

struct UVSceneDrawCache {
    bool valid = false;
    MQDocument doc = nullptr;
    MQScene scene = nullptr;
    size_t geometryRevision = 0;
    size_t selectionRevision = 0;
    bool frontOnly = false;
    MQPoint camera;
    UVLineBatch selected;
    UVLineBatch excluded;
    UVLineBatch candidates;
    MQObject selectedPrototype = nullptr;
    MQObject excludedPrototype = nullptr;
    MQObject candidatesPrototype = nullptr;
};

static void DeleteUVPrototype(MQObject &object)
{
    if (object) object->DeleteThis();
    object = nullptr;
}

static void ClearUVSceneDrawCache(UVSceneDrawCache &cache)
{
    DeleteUVPrototype(cache.selectedPrototype);
    DeleteUVPrototype(cache.excludedPrototype);
    DeleteUVPrototype(cache.candidatesPrototype);
}

struct UVAdjacentFace {
    int face = -1;
    bool crease = false;
};

struct UVOppositeEdge {
    int face = -1;
    int line = -1;
    int secondFace = -1;
    int secondLine = -1;
};

struct UVTopologyCache {
    bool valid = false;
    MQDocument doc = nullptr;
    MQObject object = nullptr;
    int objectIndex = -1;
    size_t revision = 0;
    std::vector<std::vector<int>> faceVertices;
    std::vector<std::vector<UVAdjacentFace>> adjacent;
    std::map<std::pair<int, int>, UVOppositeEdge> opposite;
};

struct UVBrushFace {
    int object = -1;
    int face = -1;
    MQPoint screen;
};

struct UVBrushCache {
    bool valid = false;
    MQDocument doc = nullptr;
    MQScene scene = nullptr;
    size_t geometryRevision = 0;
    bool currentOnly = false;
    bool cullBackfaces = false;
    int currentObject = -1;
    MQPoint camera;
    MQPoint lookAt;
    float zoom = 1;
    std::vector<UVBrushFace> faces;
};

struct UVPaintFace {
    int face = -1;
    char state = 0;
    bool candidate = false;
    MQCoordinate center;
    std::vector<MQCoordinate> coordinates;
    std::vector<MQCanvasPoint> points;
};

struct UVPaintCache {
    bool valid = false;
    MQDocument doc = nullptr;
    int currentObject = -1;
    size_t geometryRevision = 0;
    size_t selectionRevision = 0;
    size_t uvRevision = 0;
    int width = 0;
    int height = 0;
    double scale = 0;
    double x = 0;
    double y = 0;
    std::vector<UVPaintFace> faces;
    std::unique_ptr<MQCanvas> offscreen;
    bool bitmapValid = false;
};

struct UVPerfCounter {
    uint64_t calls = 0;
    uint64_t totalMs = 0;
    uint64_t maxMs = 0;
    uint64_t items = 0;
};

class UVPerfScope {
    UVPerfCounter &m_Counter;
    ULONGLONG m_Start;
    uint64_t m_Items;
public:
    UVPerfScope(UVPerfCounter &counter, uint64_t items = 0)
        : m_Counter(counter), m_Start(GetTickCount64()), m_Items(items) {}
    ~UVPerfScope() {
        uint64_t elapsed = GetTickCount64() - m_Start;
        ++m_Counter.calls;
        m_Counter.totalMs += elapsed;
        m_Counter.maxMs = std::max(m_Counter.maxMs, elapsed);
        m_Counter.items += m_Items;
    }
};

static void UVWriteLifecycleLog(const char *event, const void *panel, int panelID)
{
    FILE *file = nullptr;
    if (fopen_s(&file, "D:\\Mizuho\\uv_perf.log", "a") != 0 || !file) return;
    fprintf(file, "%llu %s panel=%p id=%d\n", static_cast<unsigned long long>(GetTickCount64()), event, panel, panelID);
    fclose(file);
}

static uint64_t UVKey(uint32_t object_uid, uint32_t face_uid)
{
    return (uint64_t(object_uid) << 32) | face_uid;
}

static uint64_t MakeUVKey(MQDocument doc, int object, int face)
{
    if (!doc) return 0;
    MQObject obj = doc->GetObject(object);
    if (!obj || face < 0 || face >= obj->GetFaceCount()) return 0;
    return UVKey(obj->GetUniqueID(), obj->GetFaceUniqueID(face));
}

static bool ResolveUVKey(MQDocument doc, uint64_t key, UVFaceRef &ref)
{
    if (!doc || !key) return false;
    MQObject obj = doc->GetObjectFromUniqueID(uint32_t(key >> 32));
    if (!obj) return false;
    ref.object = doc->GetObjectIndex(obj);
    ref.face = obj->GetFaceIndexFromUniqueID(uint32_t(key));
    return ref.object >= 0 && ref.face >= 0 && ref.face < obj->GetFaceCount();
}

static bool UVFaceVertices(MQObject obj, int face, std::vector<int> &vertices)
{
    int count = obj ? obj->GetFacePointCount(face) : 0;
    if (count < 0) count = 0;
    vertices.resize(count);
    if (count > 0) obj->GetFacePointArray(face, vertices.data());
    return count > 0;
}

static MQPoint UVFaceNormal(MQObject obj, int face)
{
    std::vector<int> vertices;
    if (!UVFaceVertices(obj, face, vertices) || vertices.size() < 3) return MQPoint(0, 0, 0);
    double x = 0, y = 0, z = 0;
    for (size_t i = 0; i < vertices.size(); ++i) {
        MQPoint a = obj->GetVertex(vertices[i]);
        MQPoint b = obj->GetVertex(vertices[(i + 1) % vertices.size()]);
        x += double(a.y - b.y) * (a.z + b.z);
        y += double(a.z - b.z) * (a.x + b.x);
        z += double(a.x - b.x) * (a.y + b.y);
    }
    double length = std::sqrt(x * x + y * y + z * z);
    if (length <= 1e-20) return MQPoint(0, 0, 0);
    return MQPoint(float(x / length), float(y / length), float(z / length));
}

static MQPoint UVFaceCenter(MQObject obj, int face)
{
    std::vector<int> vertices;
    MQPoint center(0, 0, 0);
    if (!UVFaceVertices(obj, face, vertices)) return center;
    for (int vertex : vertices) center += obj->GetVertex(vertex);
    return center * (1.0f / float(vertices.size()));
}

static float UVDot(const MQPoint &a, const MQPoint &b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static MQPoint UVCross(const MQPoint &a, const MQPoint &b)
{
    return MQPoint(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

static MQPoint UVNormalize(const MQPoint &value)
{
    float length = std::sqrt(UVDot(value, value));
    return length > 1e-12f ? value * (1.0f / length) : MQPoint(0, 0, 0);
}

static int UVNearestEdge(MQObject obj, int face, const MQPoint &position);

class MizugiUVPlugin;
class UVPanel;

class UVEditorWindow : public MQWindow {
    friend class MizugiUVPlugin;
    MizugiUVPlugin *m_Plugin;
    MQPaintBox *m_Canvas = nullptr;
    MQLabel *m_Status = nullptr;
    MQButton *m_ModeButtons[4] = {};
    bool m_Dragging = false;
    bool m_DragMoved = false;
    bool m_AreaSelecting = false;
    POINT m_AreaStart = {};
    POINT m_AreaCurrent = {};
    MQCoordinate m_LastUV;
    UVPaintCache m_PaintCache;

public:
    UVEditorWindow(MizugiUVPlugin *plugin);
    void Refresh();
    void FinishDrag(MQDocument doc, bool commit);
    void ApplyUVArea(MQDocument doc, bool shift, bool ctrl);
    BOOL OnHide(MQWidgetBase*, MQDocument);
    BOOL OnPaint(MQWidgetBase*, MQDocument, MQWidgetPaintParam&);
    BOOL OnLeftDown(MQWidgetBase*, MQDocument, MQWidgetMouseParam&);
    BOOL OnLeftMove(MQWidgetBase*, MQDocument, MQWidgetMouseParam&);
    BOOL OnLeftUp(MQWidgetBase*, MQDocument, MQWidgetMouseParam&);
    BOOL OnSelect(MQWidgetBase*, MQDocument);
    BOOL OnNeutral(MQWidgetBase*, MQDocument);
    BOOL OnExclude(MQWidgetBase*, MQDocument);
    BOOL OnMove(MQWidgetBase*, MQDocument);
    BOOL OnFit(MQWidgetBase*, MQDocument);
    MQCoordinate ScreenToUV(POINT point);
    bool HitUV(MQDocument doc, POINT point, int &face);
};

class UVPanel : public MQWindow {
    MizugiUVPlugin *m_Plugin;
    MQLabel *m_Status = nullptr;
    MQButton *m_ModeButtons[4] = {};
    MQButton *m_NativeButtons[8] = {};
    MQCheckBox *m_SameMaterial = nullptr;
    MQCheckBox *m_AlongCrease = nullptr;
    MQCheckBox *m_CullBackfaces = nullptr;
    MQSpinBox *m_JoinAngle = nullptr;
    MQSpinBox *m_BrushRadius = nullptr;
    MQSpinBox *m_PackMargin = nullptr;
    MQCheckBox *m_PackRotate = nullptr;

public:
    UVPanel(MizugiUVPlugin *plugin);
    void Refresh();
    BOOL OnNativeMode(MQWidgetBase*, MQDocument);
    BOOL OnNativeOptions(MQWidgetBase*, MQDocument);
    BOOL OnOpen(MQWidgetBase*, MQDocument);
    BOOL OnSelect(MQWidgetBase*, MQDocument);
    BOOL OnNeutral(MQWidgetBase*, MQDocument);
    BOOL OnExclude(MQWidgetBase*, MQDocument);
    BOOL OnMove(MQWidgetBase*, MQDocument);
    BOOL OnAll(MQWidgetBase*, MQDocument);
    BOOL OnClear(MQWidgetBase*, MQDocument);
    BOOL OnPlane(MQWidgetBase*, MQDocument);
    BOOL OnApply(MQWidgetBase*, MQDocument);
    BOOL OnSuggest(MQWidgetBase*, MQDocument);
    BOOL OnProject(MQWidgetBase*, MQDocument);
    BOOL OnBox(MQWidgetBase*, MQDocument);
    BOOL OnCylinder(MQWidgetBase*, MQDocument);
    BOOL OnIslands(MQWidgetBase*, MQDocument);
    BOOL OnSeams(MQWidgetBase*, MQDocument);
    BOOL OnPack(MQWidgetBase*, MQDocument);
    BOOL OnCheck(MQWidgetBase*, MQDocument);
    BOOL OnProblems(MQWidgetBase*, MQDocument);
    BOOL OnScaleUp(MQWidgetBase*, MQDocument);
    BOOL OnScaleDown(MQWidgetBase*, MQDocument);
    BOOL OnRotate(MQWidgetBase*, MQDocument);
};

class MizugiUVPlugin : public MQCommandPlugin {
    friend class UVPanel;
    friend class UVEditorWindow;
    MQDocument m_Doc = nullptr;
    UVPanel *m_Panel = nullptr;
    UVEditorWindow *m_Editor = nullptr;
    bool m_Active = false;
    bool m_SyncingSelection = false;
    bool m_SelDirty = false;
    int m_CurrentObject = -1;
    int m_Mode = 0;
    int m_HoverObject = -1;
    int m_HoverFace = -1;
    std::map<uint64_t, char> m_State;
    std::set<uint64_t> m_Candidates;
    std::set<uint64_t> m_NativeSelected;
    int m_IncludedCount = 0;
    int m_ExcludedCount = 0;
    size_t m_GeometryRevision = 1;
    size_t m_SelectionRevision = 1;
    size_t m_UVRevision = 1;
    DWORD m_NextNativeSync = 0;
    std::map<MQScene, UVSceneDrawCache> m_SceneCache;
    std::map<MQScene, UVBrushCache> m_BrushCaches;
    MQPoint m_PlaneNormal;
    MQPoint m_PlaneCenter;
    bool m_PlaneValid = false;
    double m_ViewScale = 1.0;
    double m_ViewX = 0.0;
    double m_ViewY = 0.0;
    MQSelectOperation m_SelectOperation;
    int m_NativeMode = 0;
    int m_RouteObject = -1;
    int m_RouteFace = -1;
    bool m_BrushActive = false;
    DWORD m_NextInteractiveUpdate = 0;
    DWORD m_NextSelectionRedraw = 0;
    MizugiNative::Options m_NativeOptions;
    UVTopologyCache m_Topology;
    int m_PackMargin = 10;
    bool m_PackRotate = false;
    int m_CheckObject = -1;
    std::set<int> m_CheckFaces;
    std::wstring m_ToolStatus;
    UVPerfCounter m_SyncPerf;
    UVPerfCounter m_BrushPerf;
    UVPerfCounter m_UVGeometryPerf;
    UVPerfCounter m_UVBitmapPerf;

    void FlushPerf(const char *event);
    bool HitFace(MQScene scene, POINT point, int &object, int &face);
    bool HitNative(MQScene scene, POINT point, int &object, int &face, int &line);
    const UVTopologyCache &Topology(MQDocument doc, int object);
    std::vector<MizugiNative::Face> AdjacentFaces(MQDocument doc, int object, int face);
    std::vector<MizugiNative::Face> JoinFaces(MQDocument doc, int object, int face);
    std::vector<MizugiNative::Face> RouteFaces(MQDocument doc, int object, int start, int goal);
    void BeltStrip(MQDocument doc, int object, int face, int line, std::vector<MizugiNative::Face> &faces, std::vector<MizugiNative::Edge> &edges);
    void ApplyNativeFaces(MQDocument doc, const std::vector<MizugiNative::Face> &faces, bool ctrl, bool clear);
    char State(MQDocument doc, int object, int face) const;
    bool Included(MQDocument doc, int object, int face) const;
    void SetState(MQDocument doc, int object, int face, char state, bool refresh = true);
    void ClearIncluded(MQDocument doc);
    void ClickFace(MQDocument doc, int object, int face, bool shift, bool ctrl);
    void ApplyAreaSelection(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE &state);
    void SyncNativeSelection(MQDocument doc, bool force = false);
    void PruneInvalidState(MQDocument doc);
    void ResetDocumentState();
    void Refresh();
    void RecountSelection();
    bool NeedsCustomRedraw() const;
    const UVBrushCache &BrushCache(MQDocument doc, MQScene scene, bool currentOnly, bool cullBackfaces);
    std::vector<MizugiNative::Face> BrushFaces(MQDocument doc, MQScene scene, POINT center, bool currentOnly, bool cullBackfaces);
    void SetMode(int mode);
    void AnalyzePlane(MQDocument doc);
    void ApplyCandidates(MQDocument doc);
    void Suggest(MQDocument doc);
    void ProjectPlane(MQDocument doc);
    bool CollectFaceData(MQDocument doc, std::vector<MizugiUV::Face> &faces);
    std::set<int> SelectedFaces(int object);
    void StoreFaceData(MQDocument doc, const std::vector<MizugiUV::Face> &faces, const wchar_t *undoText);
    void Report(const wchar_t *text);
    void ProjectAlgorithm(MQDocument doc, bool cylinder);
    void SelectUVIslands(MQDocument doc);
    void SelectUVSeams(MQDocument doc);
    void PackUV(MQDocument doc);
    void RunUVCheck(MQDocument doc);
    void SelectUVProblems(MQDocument doc);
    bool TransformUV(MQDocument doc, int operation, double du = 0, double dv = 0);
    void DrawSelection(MQDocument doc, MQScene scene);

public:
    MizugiUVPlugin();
    void GetPlugInID(DWORD *product, DWORD *id) override { *product = UV_PRODUCT; *id = UV_PLUGIN; }
    const char *GetPlugInName() override { return "MizugiUV Workbench v0.5.1"; }
    const wchar_t *EnumString() override { return L"UV 工作台"; }
    BOOL Initialize() override { return TRUE; }
    void Exit() override;
    BOOL Activate(MQDocument doc, BOOL flag) override;
    BOOL IsActivated(MQDocument) override { return m_Active ? TRUE : FALSE; }
    bool ExecuteCallback(MQDocument, void*) override { return true; }
    void OnNewDocument(MQDocument doc, const char*, NEW_DOCUMENT_PARAM&) override;
    void OnEndDocument(MQDocument doc) override;
    void OnObjectSelected(MQDocument doc) override;
    void OnObjectModified(MQDocument doc) override;
    void OnUpdateObjectList(MQDocument doc) override;
    BOOL OnUndo(MQDocument, int) override {
        ++m_GeometryRevision;
        ++m_UVRevision;
        m_CheckObject = -1;
        m_CheckFaces.clear();
        m_SelDirty = true;
        m_NextNativeSync = 0;
        Refresh();
        return FALSE;
    }
    BOOL OnRedo(MQDocument, int) override {
        ++m_GeometryRevision;
        ++m_UVRevision;
        m_CheckObject = -1;
        m_CheckFaces.clear();
        m_SelDirty = true;
        m_NextNativeSync = 0;
        Refresh();
        return FALSE;
    }
    void OnUpdateUndo(MQDocument, int, int) override {
        if (!m_Active) return;
        m_SelDirty = true;
        m_NextNativeSync = GetTickCount() + 50;
        RedrawAllScene();
    }
    BOOL OnLeftButtonDown(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE &state) override;
    BOOL OnLeftButtonMove(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE &state) override;
    BOOL OnLeftButtonUp(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE &state) override;
    BOOL OnMouseMove(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE &state) override;
    void OnDraw(MQDocument doc, MQScene scene, int, int) override;
    BOOL OnRightButtonDown(MQDocument, MQScene, MOUSE_BUTTON_STATE&) override;
    BOOL OnRightButtonMove(MQDocument, MQScene, MOUSE_BUTTON_STATE&) override { return FALSE; }
    BOOL OnRightButtonUp(MQDocument, MQScene, MOUSE_BUTTON_STATE&) override { return FALSE; }
    BOOL OnMiddleButtonDown(MQDocument, MQScene, MOUSE_BUTTON_STATE&) override { return FALSE; }
    BOOL OnMiddleButtonMove(MQDocument, MQScene, MOUSE_BUTTON_STATE&) override { return FALSE; }
    BOOL OnMiddleButtonUp(MQDocument, MQScene, MOUSE_BUTTON_STATE&) override { return FALSE; }
    BOOL OnMouseWheel(MQDocument, MQScene, MOUSE_BUTTON_STATE&) override { return FALSE; }
    BOOL OnKeyDown(MQDocument, MQScene, int, MOUSE_BUTTON_STATE&) override { return FALSE; }
    BOOL OnKeyUp(MQDocument, MQScene, int, MOUSE_BUTTON_STATE&) override { return FALSE; }
};

MizugiUVPlugin::MizugiUVPlugin() : m_PlaneNormal(0, 0, 1), m_PlaneCenter(0, 0, 0)
{
}

void MizugiUVPlugin::FlushPerf(const char *event)
{
    FILE *file = nullptr;
    if (fopen_s(&file, "D:\\Mizuho\\uv_perf.log", "a") != 0 || !file) return;
    fprintf(file, "%llu %s\n", static_cast<unsigned long long>(GetTickCount64()), event);
    auto write = [file](const char *name, UVPerfCounter &counter) {
        if (!counter.calls) return;
        fprintf(file, "  %s calls=%llu total_ms=%llu max_ms=%llu items=%llu\n", name,
            static_cast<unsigned long long>(counter.calls), static_cast<unsigned long long>(counter.totalMs),
            static_cast<unsigned long long>(counter.maxMs), static_cast<unsigned long long>(counter.items));
        counter = UVPerfCounter();
    };
    write("native_sync", m_SyncPerf);
    write("brush_cache", m_BrushPerf);
    write("uv_geometry", m_UVGeometryPerf);
    write("uv_bitmap", m_UVBitmapPerf);
    fclose(file);
}

void MizugiUVPlugin::Exit()
{
    if (m_Editor) m_Editor->FinishDrag(m_Doc, true);
    FlushPerf("exit");
    for (auto &entry : m_SceneCache) ClearUVSceneDrawCache(entry.second);
    m_SceneCache.clear();
    delete m_Editor;
    delete m_Panel;
    m_Editor = nullptr;
    m_Panel = nullptr;
    m_Active = false;
    m_Doc = nullptr;
}

BOOL MizugiUVPlugin::Activate(MQDocument doc, BOOL flag)
{
    m_SelDirty = false;
    m_RouteObject = -1;
    m_RouteFace = -1;
    m_BrushActive = false;
    if (flag) {
        m_Doc = doc;
        m_Active = true;
        UVWriteLifecycleLog("activate_begin", m_Panel, -1);
        delete m_Panel;
        m_Panel = new UVPanel(this);
        UVWriteLifecycleLog("panel_created", m_Panel, m_Panel->GetID());
        m_CurrentObject = doc ? doc->GetCurrentObjectIndex() : -1;
        POINT size = m_Panel->GetJustSize();
        m_Panel->SetWidth(size.x);
        m_Panel->SetHeight(size.y);
        m_Panel->SetVisible(true);
        ApplyLayoutToOptionPanel();
        UVWriteLifecycleLog("panel_shown", m_Panel, m_Panel->GetID());
        if (doc) {
            // Let the newly-created option window paint before the first full selection scan.
            m_SelDirty = true;
            m_NextNativeSync = GetTickCount() + 100;
            RedrawAllScene();
        }
    } else {
        if (m_Editor) m_Editor->FinishDrag(doc, true);
        m_SelectOperation.Clear();
        m_Active = false;
        delete m_Editor;
        m_Editor = nullptr;
        FlushPerf("deactivate");
        UVWriteLifecycleLog("panel_delete", m_Panel, -1);
        delete m_Panel;
        m_Panel = nullptr;
        m_HoverObject = -1;
        m_HoverFace = -1;
        m_Doc = nullptr;
    }
    Refresh();
    return flag;
}

void MizugiUVPlugin::OnNewDocument(MQDocument doc, const char*, NEW_DOCUMENT_PARAM&)
{
    if (m_Editor) m_Editor->FinishDrag(doc, false);
    m_Doc = doc;
    ResetDocumentState();
    m_CurrentObject = doc ? doc->GetCurrentObjectIndex() : -1;
    Refresh();
}

void MizugiUVPlugin::OnEndDocument(MQDocument doc)
{
    if (m_Editor) {
        m_Editor->FinishDrag(doc, false);
        m_Editor->SetVisible(false);
    }
    ResetDocumentState();
    m_Doc = nullptr;
    Refresh();
}

void MizugiUVPlugin::OnObjectSelected(MQDocument doc)
{
    m_Doc = doc;
    if (m_SyncingSelection || !doc) return;
    if (!m_SelDirty && NeedsCustomRedraw()) RedrawAllScene();
    m_SelDirty = true;
}

void MizugiUVPlugin::OnObjectModified(MQDocument doc)
{
    m_Doc = doc;
    ++m_GeometryRevision;
    ++m_UVRevision;
    PruneInvalidState(doc);
    m_Candidates.clear();
    m_PlaneValid = false;
    m_CheckObject = -1;
    m_CheckFaces.clear();
    m_HoverObject = -1;
    m_HoverFace = -1;
    Refresh();
}

void MizugiUVPlugin::OnUpdateObjectList(MQDocument doc)
{
    m_Doc = doc;
    ++m_GeometryRevision;
    m_CurrentObject = doc ? doc->GetCurrentObjectIndex() : -1;
    PruneInvalidState(doc);
    m_Candidates.clear();
    m_PlaneValid = false;
    m_CheckObject = -1;
    m_CheckFaces.clear();
    m_HoverObject = -1;
    m_HoverFace = -1;
    Refresh();
}

void MizugiUVPlugin::ResetDocumentState()
{
    m_State.clear();
    m_Candidates.clear();
    m_NativeSelected.clear();
    m_IncludedCount = 0;
    m_ExcludedCount = 0;
    for (auto &entry : m_SceneCache) ClearUVSceneDrawCache(entry.second);
    m_SceneCache.clear();
    m_BrushCaches.clear();
    m_CheckObject = -1;
    m_CheckFaces.clear();
    m_ToolStatus.clear();
    if (m_Editor) m_Editor->m_PaintCache.valid = false;
    ++m_GeometryRevision;
    ++m_SelectionRevision;
    ++m_UVRevision;
    m_NextNativeSync = 0;
    m_CurrentObject = -1;
    m_HoverObject = -1;
    m_HoverFace = -1;
    m_PlaneValid = false;
    m_SyncingSelection = false;
    m_SelDirty = false;
    m_RouteObject = -1;
    m_RouteFace = -1;
    m_BrushActive = false;
    m_SelectOperation.Clear();
}

void MizugiUVPlugin::RecountSelection()
{
    m_IncludedCount = 0;
    m_ExcludedCount = 0;
    for (const auto &entry : m_State) {
        if (entry.second == 1) ++m_IncludedCount;
        else if (entry.second == 2) ++m_ExcludedCount;
    }
}

bool MizugiUVPlugin::NeedsCustomRedraw() const
{
    if (m_ExcludedCount > 0 || !m_Candidates.empty()) return true;
    for (const auto &entry : m_SceneCache) {
        if (!entry.second.excluded.vertices.empty() || !entry.second.candidates.vertices.empty()) return true;
    }
    return false;
}

void MizugiUVPlugin::Refresh()
{
    if (m_Panel) m_Panel->Refresh();
    if (m_Editor) m_Editor->Refresh();
    if (m_Active && NeedsCustomRedraw()) RedrawAllScene();
}

const UVBrushCache &MizugiUVPlugin::BrushCache(MQDocument doc, MQScene scene, bool currentOnly, bool cullBackfaces)
{
    UVBrushCache &cache = m_BrushCaches[scene];
    MQPoint camera = scene->GetCameraPosition();
    MQPoint lookAt = scene->GetLookAtPosition();
    float zoom = scene->GetZoom();
    int current = doc->GetCurrentObjectIndex();
    if (cache.valid && cache.doc == doc && cache.scene == scene && cache.geometryRevision == m_GeometryRevision &&
        cache.currentOnly == currentOnly && cache.cullBackfaces == cullBackfaces &&
        cache.currentObject == current && cache.camera == camera && cache.lookAt == lookAt && cache.zoom == zoom) return cache;

    UVPerfScope perf(m_BrushPerf);
    cache = UVBrushCache();
    cache.faces.reserve(1024);
    for (int oi = 0; oi < doc->GetObjectCount(); ++oi) {
        MQObject obj = doc->GetObject(oi);
        if (!obj || !obj->GetVisible() || obj->GetLocking() || (currentOnly && oi != current)) continue;
        for (int fi = 0; fi < obj->GetFaceCount(); ++fi) {
            if (obj->GetFacePointCount(fi) < 3) continue;
            if (cullBackfaces && !MizugiNative::FaceFront(scene, obj, fi)) continue;
            MQPoint screen = scene->Convert3DToScreen(UVFaceCenter(obj, fi));
            if (screen == MQPoint(0, 0, 0) || screen.z <= 0) continue;
            cache.faces.push_back(UVBrushFace{oi, fi, screen});
        }
    }
    cache.valid = true;
    cache.doc = doc;
    cache.scene = scene;
    cache.geometryRevision = m_GeometryRevision;
    cache.currentOnly = currentOnly;
    cache.cullBackfaces = cullBackfaces;
    cache.currentObject = current;
    cache.camera = camera;
    cache.lookAt = lookAt;
    cache.zoom = zoom;
    return cache;
}

std::vector<MizugiNative::Face> MizugiUVPlugin::BrushFaces(MQDocument doc, MQScene scene, POINT center, bool currentOnly, bool cullBackfaces)
{
    std::vector<MizugiNative::Face> result;
    const UVBrushCache &cache = BrushCache(doc, scene, currentOnly, cullBackfaces);
    double radius2 = double(m_NativeOptions.brushRadius) * m_NativeOptions.brushRadius;
    for (const UVBrushFace &face : cache.faces) {
        double dx = face.screen.x - center.x;
        double dy = face.screen.y - center.y;
        if (dx * dx + dy * dy <= radius2) result.push_back(MizugiNative::Face{face.object, face.face});
    }
    return result;
}

void MizugiUVPlugin::SetMode(int mode)
{
    if (mode < 0 || mode > 3) return;
    m_Mode = mode;
    Refresh();
}

bool MizugiUVPlugin::HitFace(MQScene scene, POINT point, int &object, int &face)
{
    HIT_TEST_PARAM hit;
    hit.TestVertex = FALSE;
    hit.TestLine = FALSE;
    hit.TestFace = TRUE;
    if (!HitTest(scene, point, hit) || hit.HitType != HIT_TYPE_FACE || hit.ObjectIndex < 0 || hit.FaceIndex < 0) return false;
    object = hit.ObjectIndex;
    face = hit.FaceIndex;
    return true;
}

char MizugiUVPlugin::State(MQDocument doc, int object, int face) const
{
    auto found = m_State.find(MakeUVKey(doc, object, face));
    return found == m_State.end() ? 0 : found->second;
}

bool MizugiUVPlugin::Included(MQDocument doc, int object, int face) const
{
    return State(doc, object, face) == 1;
}

void MizugiUVPlugin::PruneInvalidState(MQDocument doc)
{
    bool changed = false;
    UVFaceRef ref;
    for (auto it = m_State.begin(); it != m_State.end();) {
        if (!ResolveUVKey(doc, it->first, ref)) {
            if (it->second == 1) --m_IncludedCount;
            else if (it->second == 2) --m_ExcludedCount;
            it = m_State.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    for (auto it = m_Candidates.begin(); it != m_Candidates.end();) {
        if (!ResolveUVKey(doc, *it, ref)) it = m_Candidates.erase(it);
        else ++it;
    }
    if (changed) ++m_SelectionRevision;
}

void MizugiUVPlugin::SyncNativeSelection(MQDocument doc, bool force)
{
    if (!doc || m_SyncingSelection) return;
    DWORD now = GetTickCount();
    if (!force && now < m_NextNativeSync) return;
    UVPerfScope perf(m_SyncPerf);
    m_NextNativeSync = now + 250;
    m_NativeSelected.clear();
    int object_count = doc->GetObjectCount();
    for (int oi = 0; oi < object_count; ++oi) {
        MQObject obj = doc->GetObject(oi);
        if (!obj) continue;
        int face_count = obj->GetFaceCount();
        for (int fi = 0; fi < face_count; ++fi) {
            if (obj->GetFacePointCount(fi) < 3 || !doc->IsSelectFace(oi, fi)) continue;
            m_NativeSelected.insert(MakeUVKey(doc, oi, fi));
        }
    }
    bool changed = false;
    for (auto it = m_State.begin(); it != m_State.end();) {
        if (it->second == 1 && m_NativeSelected.find(it->first) == m_NativeSelected.end()) {
            --m_IncludedCount;
            it = m_State.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    for (uint64_t key : m_NativeSelected) {
        if (m_State.find(key) == m_State.end()) {
            m_State[key] = 1;
            ++m_IncludedCount;
            changed = true;
        }
    }
    if (changed) ++m_SelectionRevision;
}

void MizugiUVPlugin::SetState(MQDocument doc, int object, int face, char state, bool refresh)
{
    MQObject obj = doc ? doc->GetObject(object) : nullptr;
    if (!obj || face < 0 || face >= obj->GetFaceCount() || obj->GetFacePointCount(face) < 3) return;
    uint64_t key = MakeUVKey(doc, object, face);
    auto existing = m_State.find(key);
    bool nativeSelected = m_NativeSelected.find(key) != m_NativeSelected.end();
    if (state == 0 && existing == m_State.end() && !nativeSelected) return;
    if (state != 0 && existing != m_State.end() && existing->second == state && (state != 1 || nativeSelected)) return;
    if (existing != m_State.end()) {
        if (existing->second == 1) --m_IncludedCount;
        else if (existing->second == 2) --m_ExcludedCount;
    }
    if (state) {
        m_State[key] = state;
        if (state == 1) ++m_IncludedCount;
        else if (state == 2) ++m_ExcludedCount;
    } else {
        m_State.erase(key);
    }
    m_Candidates.erase(key);
    if (state == 1) m_NativeSelected.insert(key);
    else m_NativeSelected.erase(key);
    bool wasSyncing = m_SyncingSelection;
    m_SyncingSelection = true;
    if (state == 1) {
        if (!nativeSelected) doc->AddSelectFace(object, face);
    } else if (nativeSelected) {
        doc->DeleteSelectFace(object, face);
    }
    m_SyncingSelection = wasSyncing;
    m_CurrentObject = object;
    m_PlaneValid = false;
    ++m_SelectionRevision;
    if (refresh) Refresh();
}

void MizugiUVPlugin::ClearIncluded(MQDocument doc)
{
    UVFaceRef ref;
    m_SyncingSelection = true;
    for (auto it = m_State.begin(); it != m_State.end();) {
        if (it->second == 1) {
            bool nativeSelected = m_NativeSelected.erase(it->first) != 0;
            if (nativeSelected && ResolveUVKey(doc, it->first, ref)) doc->DeleteSelectFace(ref.object, ref.face);
            it = m_State.erase(it);
        } else {
            ++it;
        }
    }
    m_SyncingSelection = false;
    m_IncludedCount = 0;
    m_Candidates.clear();
    m_PlaneValid = false;
    ++m_SelectionRevision;
}

void MizugiUVPlugin::ClickFace(MQDocument doc, int object, int face, bool shift, bool ctrl)
{
    if (ctrl || m_Mode == 1) {
        SetState(doc, object, face, 0);
    } else if (m_Mode == 2) {
        SetState(doc, object, face, 2);
    } else if (shift) {
        SetState(doc, object, face, 1);
    } else {
        ClearIncluded(doc);
        SetState(doc, object, face, 1);
    }
}

void MizugiUVPlugin::ApplyAreaSelection(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE &state)
{
    if (!state.Shift && !state.Ctrl && (m_Mode == 0 || m_Mode == 3)) ClearIncluded(doc);
    if (m_SelectOperation.IsValid()) {
        EDIT_OPTION option;
        GetEditOption(option);
        int current = doc->GetCurrentObjectIndex();
        int object_count = doc->GetObjectCount();
        SCENE_OPTION sceneOptions;
        GetSceneOption(scene, sceneOptions);
        m_SyncingSelection = true;
        for (int oi = 0; oi < object_count; ++oi) {
            MQObject obj = doc->GetObject(oi);
            if (!obj || !obj->GetVisible() || obj->GetLocking()) continue;
            if (option.CurrentObjectOnly && oi != current) continue;
            int face_count = obj->GetFaceCount();
            for (int fi = 0; fi < face_count; ++fi) {
                int count = obj->GetFacePointCount(fi);
                if (count < 3) continue;
                if (m_NativeOptions.cullBackfaces && !MizugiNative::FaceFront(scene, obj, fi)) continue;
                std::vector<int> vertices(count);
                obj->GetFacePointArray(fi, vertices.data());
                MQPoint center(0, 0, 0);
                for (int vertex : vertices) center += obj->GetVertex(vertex);
                center = center * (1.0f / count);
                MQPoint screen = scene->Convert3DToScreen(center);
                if (screen == MQPoint(0, 0, 0) || screen.z <= 0 || !m_SelectOperation.IsInside(screen)) continue;
                char new_state = (state.Ctrl || m_Mode == 1) ? 0 : (m_Mode == 2 ? 2 : 1);
                SetState(doc, oi, fi, new_state, false);
            }
        }
    }
    m_SyncingSelection = false;
    Refresh();
}

static int UVNearestEdge(MQObject obj, int face, const MQPoint &position)
{
    int count = obj ? obj->GetFacePointCount(face) : 0;
    if (count < 2) return -1;
    std::vector<int> vertices(count);
    obj->GetFacePointArray(face, vertices.data());
    int best = 0;
    double bestDistance = 1e300;
    for (int i = 0; i < count; ++i) {
        MQPoint a = obj->GetVertex(vertices[i]);
        MQPoint b = obj->GetVertex(vertices[(i+1)%count]);
        MQPoint ab = b-a;
        float length2 = UVDot(ab, ab);
        float t = length2 > 1e-20f ? UVDot(position-a, ab)/length2 : 0;
        t = std::max(0.0f, std::min(1.0f, t));
        MQPoint delta = position-(a+ab*t);
        double distance = UVDot(delta, delta);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = i;
        }
    }
    return best;
}

bool MizugiUVPlugin::HitNative(MQScene scene, POINT point, int &object, int &face, int &line)
{
    bool edgeMode = m_NativeMode == 2 || m_NativeMode == 3;
    HIT_TEST_PARAM hit;
    hit.TestVertex = FALSE;
    hit.TestLine = edgeMode ? TRUE : FALSE;
    hit.TestFace = TRUE;
    hit.LineIndex = -1;
    if (!HitTest(scene, point, hit) || hit.ObjectIndex < 0 || hit.FaceIndex < 0) return false;
    object = hit.ObjectIndex;
    face = hit.FaceIndex;
    line = hit.LineIndex;
    if (edgeMode && line < 0) line = UVNearestEdge(m_Doc->GetObject(object), face, hit.HitPos);
    return !edgeMode || line >= 0;
}

const UVTopologyCache &MizugiUVPlugin::Topology(MQDocument doc, int object)
{
    MQObject obj = doc ? doc->GetObject(object) : nullptr;
    if (m_Topology.valid && m_Topology.doc == doc && m_Topology.object == obj &&
        m_Topology.objectIndex == object && m_Topology.revision == m_GeometryRevision) return m_Topology;

    m_Topology = UVTopologyCache();
    m_Topology.doc = doc;
    m_Topology.object = obj;
    m_Topology.objectIndex = object;
    m_Topology.revision = m_GeometryRevision;
    if (!obj) {
        m_Topology.valid = true;
        return m_Topology;
    }

    int faceCount = obj->GetFaceCount();
    m_Topology.faceVertices.resize(faceCount);
    m_Topology.adjacent.resize(faceCount);
    std::vector<std::vector<int>> vertexFaces(obj->GetVertexCount());
    for (int fi = 0; fi < faceCount; ++fi) {
        if (obj->GetFacePointCount(fi) < 3) continue;
        UVFaceVertices(obj, fi, m_Topology.faceVertices[fi]);
        for (int vertex : m_Topology.faceVertices[fi]) {
            if (vertex < 0 || vertex >= int(vertexFaces.size())) continue;
            std::vector<int> &faces = vertexFaces[vertex];
            if (faces.empty() || faces.back() != fi) faces.push_back(fi);
        }
        const std::vector<int> &vertices = m_Topology.faceVertices[fi];
        for (size_t i = 0; i < vertices.size(); ++i) {
            int a = vertices[i], b = vertices[(i + 1) % vertices.size()];
            std::pair<int, int> key = std::minmax(a, b);
            auto found = m_Topology.opposite.find(key);
            if (found == m_Topology.opposite.end()) {
                m_Topology.opposite[key] = UVOppositeEdge{fi, int(i)};
            } else if (found->second.face != fi && found->second.secondFace < 0) {
                found->second.secondFace = fi;
                found->second.secondLine = int(i);
            }
        }
    }
    for (int fi = 0; fi < faceCount; ++fi) {
        const std::vector<int> &vertices = m_Topology.faceVertices[fi];
        if (vertices.empty()) continue;
        std::set<int> neighbors;
        for (int vertex : vertices) {
            if (vertex < 0 || vertex >= int(vertexFaces.size())) continue;
            neighbors.insert(vertexFaces[vertex].begin(), vertexFaces[vertex].end());
        }
        neighbors.erase(fi);
        std::map<std::pair<int, int>, bool> edges;
        for (size_t i = 0; i < vertices.size(); ++i) {
            std::pair<int, int> key = std::minmax(vertices[i], vertices[(i + 1) % vertices.size()]);
            edges[key] = obj->GetFaceEdgeCrease(fi, int(i)) > 0;
        }
        for (int other : neighbors) {
            const std::vector<int> &candidate = m_Topology.faceVertices[other];
            bool crease = false;
            for (size_t i = 0; i < candidate.size() && !crease; ++i) {
                std::pair<int, int> key = std::minmax(candidate[i], candidate[(i + 1) % candidate.size()]);
                auto found = edges.find(key);
                if (found != edges.end()) crease = found->second || obj->GetFaceEdgeCrease(other, int(i)) > 0;
            }
            m_Topology.adjacent[fi].push_back(UVAdjacentFace{other, crease});
        }
    }
    m_Topology.valid = true;
    return m_Topology;
}

std::vector<MizugiNative::Face> MizugiUVPlugin::AdjacentFaces(MQDocument doc, int object, int face)
{
    std::vector<MizugiNative::Face> result;
    const UVTopologyCache &cache = Topology(doc, object);
    MQObject obj = cache.object;
    if (!obj || face < 0 || face >= int(cache.adjacent.size())) return result;
    int material = obj->GetFaceMaterial(face);
    MQPoint normal = m_NativeOptions.joinAngle > 0 ? UVFaceNormal(obj, face) : MQPoint(0, 0, 0);
    float threshold = std::cos(m_NativeOptions.joinAngle * 3.141592653589793f / 180.0f);
    for (const UVAdjacentFace &next : cache.adjacent[face]) {
        if (m_NativeOptions.sameMaterial && obj->GetFaceMaterial(next.face) != material) continue;
        if (m_NativeOptions.joinAngle > 0 && UVDot(normal, UVFaceNormal(obj, next.face)) < threshold) continue;
        if (m_NativeOptions.alongCrease && !next.crease) continue;
        result.push_back(MizugiNative::Face{object, next.face});
    }
    return result;
}

std::vector<MizugiNative::Face> MizugiUVPlugin::JoinFaces(MQDocument doc, int object, int face)
{
    std::vector<MizugiNative::Face> result;
    const UVTopologyCache &cache = Topology(doc, object);
    if (face < 0 || face >= int(cache.adjacent.size())) return result;
    std::vector<char> visited(cache.adjacent.size(), 0);
    std::queue<int> pending;
    visited[face] = 1;
    pending.push(face);
    while (!pending.empty()) {
        int current = pending.front();
        pending.pop();
        result.push_back(MizugiNative::Face{object, current});
        for (const MizugiNative::Face &next : AdjacentFaces(doc, object, current)) {
            if (!visited[next.face]) {
                visited[next.face] = 1;
                pending.push(next.face);
            }
        }
    }
    return result;
}

std::vector<MizugiNative::Face> MizugiUVPlugin::RouteFaces(MQDocument doc, int object, int start, int goal)
{
    std::vector<MizugiNative::Face> result;
    const UVTopologyCache &cache = Topology(doc, object);
    if (start < 0 || goal < 0 || start >= int(cache.adjacent.size()) || goal >= int(cache.adjacent.size())) return result;
    if (start == goal) {
        result.push_back(MizugiNative::Face{object, start});
        return result;
    }
    std::vector<int> parent(cache.adjacent.size(), -2);
    std::queue<int> pending;
    parent[start] = -1;
    pending.push(start);
    bool found = false;
    while (!pending.empty() && !found) {
        int current = pending.front();
        pending.pop();
        for (const MizugiNative::Face &next : AdjacentFaces(doc, object, current)) {
            if (parent[next.face] != -2) continue;
            parent[next.face] = current;
            if (next.face == goal) {
                found = true;
                break;
            }
            pending.push(next.face);
        }
    }
    if (!found) return result;
    for (int current = goal; current >= 0; current = parent[current]) result.push_back(MizugiNative::Face{object, current});
    std::reverse(result.begin(), result.end());
    return result;
}

void MizugiUVPlugin::BeltStrip(MQDocument doc, int object, int face, int line,
    std::vector<MizugiNative::Face> &faces, std::vector<MizugiNative::Edge> &edges)
{
    const UVTopologyCache &cache = Topology(doc, object);
    MQObject obj = cache.object;
    if (!obj || face < 0 || face >= int(cache.faceVertices.size())) return;
    int count = int(cache.faceVertices[face].size());
    if (count < 3 || line < 0 || line >= count) return;
    std::set<int> faceSeen;
    std::set<std::pair<int, int>> edgeSeen;
    std::queue<MizugiNative::Edge> pending;
    pending.push(MizugiNative::Edge{object, face, line});
    if (count == 4) pending.push(MizugiNative::Edge{object, face, (line + 2) % 4});
    while (!pending.empty()) {
        MizugiNative::Edge current = pending.front();
        pending.pop();
        if (!edgeSeen.insert(std::make_pair(current.face, current.line)).second) continue;
        edges.push_back(current);
        if (faceSeen.insert(current.face).second) faces.push_back(MizugiNative::Face{object, current.face});
        const std::vector<int> &vertices = cache.faceVertices[current.face];
        if (current.line < 0 || current.line >= int(vertices.size())) continue;
        std::pair<int, int> key = std::minmax(vertices[current.line], vertices[(current.line + 1) % vertices.size()]);
        auto opposite = cache.opposite.find(key);
        if (opposite == cache.opposite.end()) continue;
        int nextFace = opposite->second.face == current.face ? opposite->second.secondFace : opposite->second.face;
        int nextLine = opposite->second.face == current.face ? opposite->second.secondLine : opposite->second.line;
        if (nextFace < 0 || obj->GetFacePointCount(nextFace) != 4) continue;
        pending.push(MizugiNative::Edge{object, nextFace, (nextLine + 2) % 4});
    }
}

void MizugiUVPlugin::ApplyNativeFaces(MQDocument doc, const std::vector<MizugiNative::Face> &faces, bool ctrl, bool clear)
{
    size_t oldRevision = m_SelectionRevision;
    if (clear) ClearIncluded(doc);
    m_SyncingSelection = true;
    for (const MizugiNative::Face &face : faces) SetState(doc, face.object, face.face, ctrl ? 0 : 1, false);
    m_SyncingSelection = false;
    if (m_SelectionRevision != oldRevision) Refresh();
}

BOOL MizugiUVPlugin::OnLeftButtonDown(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE &state)
{
    m_SelectOperation.Clear();
    m_BrushActive = false;
    int object, face, line;
    if (HitNative(scene, state.MousePos, object, face, line)) {
        bool shift = state.Shift != 0, ctrl = state.Ctrl != 0;
        switch (m_NativeMode) {
        case 0:
            ClickFace(doc, object, face, shift, ctrl);
            break;
        case 1:
            ApplyNativeFaces(doc, JoinFaces(doc, object, face), ctrl, !shift && !ctrl);
            break;
        case 2: {
            std::vector<MizugiNative::Face> faces;
            std::vector<MizugiNative::Edge> edges;
            BeltStrip(doc, object, face, line, faces, edges);
            ApplyNativeFaces(doc, faces, ctrl, !shift && !ctrl);
            break;
        }
        case 3: {
            std::vector<MizugiNative::Face> faces;
            std::vector<MizugiNative::Edge> edges;
            BeltStrip(doc, object, face, line, faces, edges);
            if (!shift && !ctrl) doc->ClearSelect(MQDOC_CLEARSELECT_LINE);
            for (const MizugiNative::Edge &edge : edges) {
                if (ctrl) doc->DeleteSelectLine(edge.object, edge.face, edge.line);
                else doc->AddSelectLine(edge.object, edge.face, edge.line);
            }
            Refresh();
            break;
        }
        case 4: {
            std::vector<MizugiNative::Face> faces;
            faces.push_back(MizugiNative::Face{object, face});
            std::vector<MizugiNative::Face> grow = AdjacentFaces(doc, object, face);
            faces.insert(faces.end(), grow.begin(), grow.end());
            ApplyNativeFaces(doc, faces, ctrl, false);
            break;
        }
        case 5:
            if (m_RouteObject != object || m_RouteFace < 0) {
                m_RouteObject = object;
                m_RouteFace = face;
                ApplyNativeFaces(doc, std::vector<MizugiNative::Face>(1, MizugiNative::Face{object, face}), ctrl, !shift && !ctrl);
                SetStatusString(L"路径起点已设置，点击终点；右键结束");
            } else {
                std::vector<MizugiNative::Face> path = RouteFaces(doc, object, m_RouteFace, face);
                if (path.empty()) SetStatusString(L"两个面之间没有符合限制的路径");
                else ApplyNativeFaces(doc, path, ctrl, false);
                m_RouteObject = -1;
                m_RouteFace = -1;
            }
            break;
        case 6:
            doc->SetCurrentObjectIndex(object);
            m_CurrentObject = object;
            ClickFace(doc, object, face, shift, ctrl);
            break;
        case 7: {
            m_BrushActive = true;
            if (!shift && !ctrl) ClearIncluded(doc);
            EDIT_OPTION option;
            GetEditOption(option);
            SCENE_OPTION sceneOptions;
            GetSceneOption(scene, sceneOptions);
            ApplyNativeFaces(doc, BrushFaces(doc, scene, state.MousePos, option.CurrentObjectOnly != 0, m_NativeOptions.cullBackfaces != 0), ctrl, false);
            break;
        }
        }
        return TRUE;
    }
    if (m_NativeMode != 0) return TRUE;
    EDIT_OPTION option;
    GetEditOption(option);
    if (option.SelectRect) m_SelectOperation.Begin(MQSelectOperation::SELECT_RECT, state.MousePos);
    else if (option.SelectRope) m_SelectOperation.Begin(MQSelectOperation::SELECT_ROPE, state.MousePos);
    else if (!state.Shift && !state.Ctrl && (m_Mode == 0 || m_Mode == 3)) {
        ClearIncluded(doc);
        Refresh();
    }
    return TRUE;
}

BOOL MizugiUVPlugin::OnLeftButtonMove(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE &state)
{
    if (m_BrushActive) {
        DWORD now = GetTickCount();
        if (now < m_NextInteractiveUpdate) return TRUE;
        m_NextInteractiveUpdate = now + 33;
        EDIT_OPTION option;
        GetEditOption(option);
        SCENE_OPTION sceneOptions;
        GetSceneOption(scene, sceneOptions);
        ApplyNativeFaces(doc, BrushFaces(doc, scene, state.MousePos, option.CurrentObjectOnly != 0, m_NativeOptions.cullBackfaces != 0), state.Ctrl != 0, false);
        RedrawScene(scene);
        return TRUE;
    }
    if (m_SelectOperation.GetType() == MQSelectOperation::SELECT_NONE) return FALSE;
    m_SelectOperation.Move(state.MousePos);
    RedrawScene(scene);
    return TRUE;
}

BOOL MizugiUVPlugin::OnLeftButtonUp(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE &state)
{
    if (m_BrushActive) {
        EDIT_OPTION option;
        GetEditOption(option);
        ApplyNativeFaces(doc, BrushFaces(doc, scene, state.MousePos, option.CurrentObjectOnly != 0, m_NativeOptions.cullBackfaces != 0), state.Ctrl != 0, false);
        m_BrushActive = false;
        Refresh();
        return TRUE;
    }
    if (m_SelectOperation.GetType() == MQSelectOperation::SELECT_NONE) return FALSE;
    ApplyAreaSelection(doc, scene, state);
    m_SelectOperation.Finish();
    RedrawAllScene();
    return TRUE;
}

BOOL MizugiUVPlugin::OnRightButtonDown(MQDocument, MQScene, MOUSE_BUTTON_STATE&)
{
    if (m_NativeMode == 5) {
        m_RouteObject = -1;
        m_RouteFace = -1;
        SetStatusString(L"路径选择已结束");
        return TRUE;
    }
    return FALSE;
}

BOOL MizugiUVPlugin::OnMouseMove(MQDocument, MQScene, MOUSE_BUTTON_STATE&) { return FALSE; }

void MizugiUVPlugin::OnDraw(MQDocument doc, MQScene scene, int, int)
{
    if (m_SelDirty && static_cast<LONG>(GetTickCount() - m_NextNativeSync) < 0) {
        DWORD now = GetTickCount();
        if (NeedsCustomRedraw() && static_cast<LONG>(now - m_NextSelectionRedraw) >= 0) {
            m_NextSelectionRedraw = now + 33;
            RedrawScene(scene);
        }
    } else if (m_SelDirty) {
        m_SelDirty = false;
        m_CurrentObject = doc->GetCurrentObjectIndex();
        SyncNativeSelection(doc);
        PruneInvalidState(doc);
        m_Candidates.clear();
        m_PlaneValid = false;
        if (m_Panel) m_Panel->Refresh();
        if (m_Editor) m_Editor->Refresh();
    }
    DrawSelection(doc, scene);
    if (m_SelectOperation.GetType() != MQSelectOperation::SELECT_NONE) m_SelectOperation.Draw(this, doc, scene);
}

void MizugiUVPlugin::DrawSelection(MQDocument doc, MQScene scene)
{
    if (!doc) return;
    if (m_ExcludedCount == 0 && m_Candidates.empty()) {
        for (auto &entry : m_SceneCache) ClearUVSceneDrawCache(entry.second);
        m_SceneCache.clear();
        return;
    }
    SCENE_OPTION options;
    GetSceneOption(scene, options);
    if (!options.ShowLine) return;
    MQPoint camera = scene->GetCameraPosition();
    auto append_face = [&](UVLineBatch &batch, MQObject obj, int face) {
        if (!obj || !obj->GetVisible()) return;
        if (options.FrontOnly && !MizugiNative::FaceFront(scene, obj, face)) return;
        std::vector<int> vertices;
        if (!UVFaceVertices(obj, face, vertices) || vertices.size() < 2) return;
        double minx = 1e30, miny = 1e30, minz = 1e30, maxx = -1e30, maxy = -1e30, maxz = -1e30;
        for (int vertex : vertices) {
            MQPoint point = obj->GetVertex(vertex);
            minx = std::min(minx, double(point.x));
            maxx = std::max(maxx, double(point.x));
            miny = std::min(miny, double(point.y));
            maxy = std::max(maxy, double(point.y));
            minz = std::min(minz, double(point.z));
            maxz = std::max(maxz, double(point.z));
        }
        double dx = maxx-minx, dy = maxy-miny, dz = maxz-minz;
        double diagonal = std::sqrt(dx*dx + dy*dy + dz*dz);
        MQPoint towardCamera = camera - UVFaceCenter(obj, face);
        float length = std::sqrt(UVDot(towardCamera, towardCamera));
        MQPoint offset = length > 1e-12f ? towardCamera * (float(std::max(diagonal * 0.0005, 1e-5) / length)) : MQPoint(0, 0, 0);
        for (size_t i = 0; i < vertices.size(); ++i) {
            batch.vertices.push_back(obj->GetVertex(vertices[i]) + offset);
            batch.vertices.push_back(obj->GetVertex(vertices[(i + 1) % vertices.size()]) + offset);
        }
    };
    UVSceneDrawCache &cache = m_SceneCache[scene];
    if (!cache.valid || cache.doc != doc || cache.scene != scene || cache.geometryRevision != m_GeometryRevision ||
        cache.selectionRevision != m_SelectionRevision || cache.frontOnly != (options.FrontOnly != 0) || cache.camera != camera) {
        ClearUVSceneDrawCache(cache);
        cache = UVSceneDrawCache();
        UVFaceRef ref;
        for (const auto &entry : m_State) {
            if (!ResolveUVKey(doc, entry.first, ref)) continue;
            MQObject obj = doc->GetObject(ref.object);
            if (entry.second == 2) append_face(cache.excluded, obj, ref.face);
        }
        for (uint64_t key : m_Candidates) {
            if (!ResolveUVKey(doc, key, ref)) continue;
            append_face(cache.candidates, doc->GetObject(ref.object), ref.face);
        }
        cache.valid = true;
        cache.doc = doc;
        cache.scene = scene;
        cache.geometryRevision = m_GeometryRevision;
        cache.selectionRevision = m_SelectionRevision;
        cache.frontOnly = options.FrontOnly != 0;
        cache.camera = camera;
    }
    auto build_prototype = [](const UVLineBatch &batch, MQObject &prototype) {
        if (batch.vertices.empty()) return;
        prototype = MQ_CreateObject();
        if (!prototype) return;
        prototype->ReserveVertex(int(batch.vertices.size()));
        prototype->ReserveFace(int(batch.vertices.size() / 2));
        for (size_t i = 0; i < batch.vertices.size(); i += 2) {
            int a = prototype->AddVertex(batch.vertices[i]);
            int b = prototype->AddVertex(batch.vertices[i + 1]);
            int segment[2] = {a, b};
            prototype->AddFace(2, segment);
        }
    };
    if (!cache.selectedPrototype) build_prototype(cache.selected, cache.selectedPrototype);
    if (!cache.excludedPrototype) build_prototype(cache.excluded, cache.excludedPrototype);
    if (!cache.candidatesPrototype) build_prototype(cache.candidates, cache.candidatesPrototype);
    auto draw_batch = [&](const UVLineBatch &batch, MQObject prototype, const MQColor &color) {
        if (batch.vertices.empty() || !prototype) return;
        MQObject draw = CreateDrawingObjectByClone(doc, prototype, DRAW_OBJECT_LINE);
        if (!draw) return;
        draw->SetColor(color);
        draw->SetColorValid(TRUE);
        draw->RemoveRenderFlag(MQOBJECT_RENDER_OVERWRITELINE);
        draw->RemoveRenderFlag(MQOBJECT_RENDER_OVERWRITEFACE);
        draw->RemoveRenderFlag(MQOBJECT_RENDER_SCREEN);
        draw->AddRenderEraseFlag(MQOBJECT_RENDER_SHADOW);
    };
    draw_batch(cache.excluded, cache.excludedPrototype, MQColor(1, 0.15f, 0.15f));
    draw_batch(cache.candidates, cache.candidatesPrototype, MQColor(1, 0.85f, 0.1f));
}

void MizugiUVPlugin::AnalyzePlane(MQDocument doc)
{
    m_Candidates.clear();
    m_PlaneValid = false;
    MQObject obj = doc ? doc->GetObject(m_CurrentObject) : nullptr;
    if (!obj) {
        SetStatusString(L"请先选择或补充一个面");
        Refresh();
        return;
    }
    SyncNativeSelection(doc, true);
    std::vector<int> seeds;
    UVFaceRef ref;
    for (const auto &entry : m_State) {
        if (entry.second == 1 && ResolveUVKey(doc, entry.first, ref) && ref.object == m_CurrentObject) seeds.push_back(ref.face);
    }
    if (seeds.empty()) {
        SetStatusString(L"请先选择或补充一个平面种子面");
        Refresh();
        return;
    }
    MQPoint normal(0, 0, 0), center(0, 0, 0);
    for (int face : seeds) {
        normal += UVFaceNormal(obj, face);
        center += UVFaceCenter(obj, face);
    }
    normal = normal * (1.0f / float(seeds.size()));
    center = center * (1.0f / float(seeds.size()));
    normal = UVNormalize(normal);
    if (UVDot(normal, normal) < 0.5f) {
        SetStatusString(L"种子面法线互相抵消，请补充同方向面");
        Refresh();
        return;
    }
    int vertex_count = obj->GetVertexCount();
    if (vertex_count <= 0) {
        SetStatusString(L"当前对象没有可用于分析的顶点");
        Refresh();
        return;
    }
    double minx = 1e30, miny = 1e30, minz = 1e30;
    double maxx = -1e30, maxy = -1e30, maxz = -1e30;
    for (int vi = 0; vi < vertex_count; ++vi) {
        MQPoint point = obj->GetVertex(vi);
        minx = std::min(minx, double(point.x));
        maxx = std::max(maxx, double(point.x));
        miny = std::min(miny, double(point.y));
        maxy = std::max(maxy, double(point.y));
        minz = std::min(minz, double(point.z));
        maxz = std::max(maxz, double(point.z));
    }
    double dx = maxx - minx, dy = maxy - miny, dz = maxz - minz;
    double diagonal = std::sqrt(dx * dx + dy * dy + dz * dz);
    double tolerance = std::max(diagonal * 0.001, 1e-5);
    double angle_threshold = std::cos(12.0 * 3.141592653589793 / 180.0);
    for (int fi = 0; fi < obj->GetFaceCount(); ++fi) {
        char state = State(doc, m_CurrentObject, fi);
        if (state == 1 || state == 2 || obj->GetFacePointCount(fi) < 3) continue;
        MQPoint face_normal = UVFaceNormal(obj, fi);
        if (UVDot(face_normal, face_normal) < 0.5f) continue;
        MQPoint delta = UVFaceCenter(obj, fi) - center;
        if (std::fabs(UVDot(face_normal, normal)) >= angle_threshold && std::fabs(UVDot(delta, normal)) <= tolerance) {
            m_Candidates.insert(MakeUVKey(doc, m_CurrentObject, fi));
        }
    }
    m_PlaneNormal = normal;
    m_PlaneCenter = center;
    m_PlaneValid = true;
    wchar_t text[160];
    swprintf_s(text, L"平面候选 %d 面；排除的面不会加入，确认后点“应用候选”", int(m_Candidates.size()));
    SetStatusString(text);
    Refresh();
}

void MizugiUVPlugin::ApplyCandidates(MQDocument doc)
{
    if (m_Candidates.empty()) {
        SetStatusString(L"没有可应用的候选面");
        Refresh();
        return;
    }
    int applied = 0;
    UVFaceRef ref;
    m_SyncingSelection = true;
    for (uint64_t key : m_Candidates) {
        if (!ResolveUVKey(doc, key, ref)) continue;
        m_State[key] = 1;
        m_NativeSelected.insert(key);
        doc->AddSelectFace(ref.object, ref.face);
        ++applied;
    }
    m_SyncingSelection = false;
    m_Candidates.clear();
    RecountSelection();
    ++m_SelectionRevision;
    wchar_t text[96];
    swprintf_s(text, L"已确认 %d 个平面候选面", applied);
    SetStatusString(text);
    Refresh();
}

void MizugiUVPlugin::Suggest(MQDocument)
{
    wchar_t text[256];
    swprintf_s(text, L"建议：已选 %d，候选 %d，排除 %d。用“补充”增加种子面；“撤销”恢复自动分析；“排除”禁止加入。",
        m_IncludedCount, int(m_Candidates.size()), m_ExcludedCount);
    SetStatusString(text);
    if (m_Panel) m_Panel->Refresh();
}

void MizugiUVPlugin::ProjectPlane(MQDocument doc)
{
    std::vector<uint64_t> faces;
    for (const auto &entry : m_State) if (entry.second == 1) faces.push_back(entry.first);
    if (faces.empty()) faces.assign(m_Candidates.begin(), m_Candidates.end());
    if (faces.empty()) {
        SetStatusString(L"没有可投影的已选面或候选面");
        Refresh();
        return;
    }
    if (!m_PlaneValid) AnalyzePlane(doc);
    if (!m_PlaneValid) {
        SetStatusString(L"平面分析失败，未修改 UV");
        Refresh();
        return;
    }
    MQPoint axis = m_PlaneNormal;
    MQPoint reference = std::fabs(axis.x) <= std::fabs(axis.y) && std::fabs(axis.x) <= std::fabs(axis.z)
        ? MQPoint(1, 0, 0) : (std::fabs(axis.y) <= std::fabs(axis.z) ? MQPoint(0, 1, 0) : MQPoint(0, 0, 1));
    MQPoint tangent = UVNormalize(UVCross(reference, axis));
    MQPoint bitangent = UVNormalize(UVCross(axis, tangent));
    if (UVDot(tangent, tangent) < 0.5f || UVDot(bitangent, bitangent) < 0.5f) {
        SetStatusString(L"无法建立平面坐标系，未修改 UV");
        Refresh();
        return;
    }
    std::map<uint64_t, std::vector<MQCoordinate>> output;
    double min_u = 1e30, min_v = 1e30, max_u = -1e30, max_v = -1e30;
    UVFaceRef ref;
    for (uint64_t key : faces) {
        if (!ResolveUVKey(doc, key, ref)) continue;
        MQObject obj = doc->GetObject(ref.object);
        int count = obj->GetFacePointCount(ref.face);
        if (count < 3) continue;
        std::vector<int> vertices(count);
        obj->GetFacePointArray(ref.face, vertices.data());
        std::vector<MQCoordinate> coordinates;
        coordinates.reserve(count);
        for (int vertex : vertices) {
            MQPoint point = obj->GetVertex(vertex) - m_PlaneCenter;
            double u = UVDot(point, tangent);
            double v = UVDot(point, bitangent);
            min_u = std::min(min_u, u);
            max_u = std::max(max_u, u);
            min_v = std::min(min_v, v);
            max_v = std::max(max_v, v);
            coordinates.push_back(MQCoordinate(float(u), float(v)));
        }
        output[key] = coordinates;
    }
    double scale = std::max(max_u - min_u, max_v - min_v);
    if (output.empty() || !std::isfinite(scale) || scale < 1e-20) {
        SetStatusString(L"投影区域退化，未修改 UV");
        Refresh();
        return;
    }
    for (auto &entry : output) {
        if (!ResolveUVKey(doc, entry.first, ref)) continue;
        MQObject obj = doc->GetObject(ref.object);
        for (MQCoordinate &coordinate : entry.second) {
            coordinate.u = float(0.05 + 0.9 * (coordinate.u - min_u) / scale);
            coordinate.v = float(0.05 + 0.9 * (coordinate.v - min_v) / scale);
        }
        obj->SetFaceCoordinateArray(ref.face, entry.second.data());
    }
    ++m_UVRevision;
    UpdateUndo(L"UV 平面投影");
    SetStatusString(L"已按分析平面投影，保持长宽比");
    Refresh();
}

bool MizugiUVPlugin::CollectFaceData(MQDocument doc, std::vector<MizugiUV::Face> &faces)
{
    faces.clear();
    MQObject obj = doc ? doc->GetObject(m_CurrentObject) : nullptr;
    if (!obj) return false;
    for (int fi = 0; fi < obj->GetFaceCount(); ++fi) {
        int count = obj->GetFacePointCount(fi);
        if (count < 3) continue;
        MizugiUV::Face face;
        face.index = fi;
        face.vertices.resize(count);
        obj->GetFacePointArray(fi, face.vertices.data());
        face.positions.reserve(count);
        for (int vertex : face.vertices) {
            MQPoint point = obj->GetVertex(vertex);
            face.positions.push_back(MizugiUV::Vec3{point.x, point.y, point.z});
        }
        face.uv.resize(count);
        std::vector<MQCoordinate> coordinates(count);
        obj->GetFaceCoordinateArray(fi, coordinates.data());
        for (int i = 0; i < count; ++i) face.uv[i] = MizugiUV::Vec2{coordinates[i].u, coordinates[i].v};
        faces.push_back(std::move(face));
    }
    return !faces.empty();
}

std::set<int> MizugiUVPlugin::SelectedFaces(int object)
{
    std::set<int> result;
    UVFaceRef ref;
    for (const auto &entry : m_State) {
        if (entry.second == 1 && ResolveUVKey(m_Doc, entry.first, ref) && ref.object == object) result.insert(ref.face);
    }
    return result;
}

void MizugiUVPlugin::StoreFaceData(MQDocument doc, const std::vector<MizugiUV::Face> &faces, const wchar_t *undoText)
{
    MQObject obj = doc ? doc->GetObject(m_CurrentObject) : nullptr;
    if (!obj) return;
    for (const MizugiUV::Face &face : faces) {
        if (face.index < 0 || face.index >= obj->GetFaceCount() || face.uv.size() != face.vertices.size()) continue;
        std::vector<MQCoordinate> coordinates(face.uv.size());
        for (size_t i = 0; i < face.uv.size(); ++i) coordinates[i] = MQCoordinate(float(face.uv[i].x), float(face.uv[i].y));
        obj->SetFaceCoordinateArray(face.index, coordinates.data());
    }
    ++m_UVRevision;
    m_CheckObject = -1;
    m_CheckFaces.clear();
    UpdateUndo(undoText);
    Refresh();
}

void MizugiUVPlugin::Report(const wchar_t *text)
{
    m_ToolStatus = text ? text : L"";
    SetStatusString(text);
    Refresh();
}

void MizugiUVPlugin::ProjectAlgorithm(MQDocument doc, bool cylinder)
{
    std::vector<MizugiUV::Face> faces;
    if (!CollectFaceData(doc, faces)) {
        Report(L"当前对象没有可投影的面");
        return;
    }
    std::set<int> selection = SelectedFaces(m_CurrentObject);
    if (cylinder) MizugiUV::CylinderProject(faces, selection);
    else MizugiUV::BoxProject(faces, selection);
    StoreFaceData(doc, faces, cylinder ? L"UV 圆柱投影" : L"UV 盒式投影");
    wchar_t text[192];
    swprintf_s(text, L"%s投影完成：%d 面；保持长宽比，可继续“完整孤岛排布”",
        cylinder ? L"圆柱" : L"盒式", selection.empty() ? int(faces.size()) : int(selection.size()));
    Report(text);
}

void MizugiUVPlugin::SelectUVIslands(MQDocument doc)
{
    std::vector<MizugiUV::Face> faces;
    if (!CollectFaceData(doc, faces)) {
        Report(L"当前对象没有可分析的面");
        return;
    }
    std::set<int> selection = SelectedFaces(m_CurrentObject);
    if (selection.empty()) {
        Report(L"先选择孤岛中的任意面，再扩展为完整 UV 孤岛");
        return;
    }
    std::vector<MizugiNative::Face> expanded;
    int islandCount = 0;
    for (const MizugiUV::Island &island : MizugiUV::FindIslands(faces)) {
        bool include = false;
        for (int localFace : island.faces) {
            if (selection.count(faces[localFace].index)) include = true;
        }
        if (!include) continue;
        ++islandCount;
        for (int localFace : island.faces) expanded.push_back(MizugiNative::Face{m_CurrentObject, faces[localFace].index});
    }
    if (expanded.empty()) {
        Report(L"选区没有可用的 UV 孤岛");
        return;
    }
    ApplyNativeFaces(doc, expanded, false, true);
    wchar_t text[160];
    swprintf_s(text, L"已扩展为 %d 个完整 UV 孤岛，共 %d 面", islandCount, int(expanded.size()));
    Report(text);
}

void MizugiUVPlugin::SelectUVSeams(MQDocument doc)
{
    std::vector<MizugiUV::Face> faces;
    if (!CollectFaceData(doc, faces)) {
        Report(L"当前对象没有可分析的面");
        return;
    }
    std::vector<MizugiUV::Seam> seams = MizugiUV::FindSeams(faces);
    doc->ClearSelect(MQDOC_CLEARSELECT_LINE);
    for (const MizugiUV::Seam &seam : seams) doc->AddSelectLine(m_CurrentObject, seam.face, seam.line);
    wchar_t text[160];
    swprintf_s(text, L"已选择 %d 条 UV 缝边/边界；只改变选择，不修改几何", int(seams.size()));
    Report(text);
}

void MizugiUVPlugin::PackUV(MQDocument doc)
{
    std::vector<MizugiUV::Face> faces;
    if (!CollectFaceData(doc, faces)) {
        Report(L"当前对象没有可排布的面");
        return;
    }
    std::set<int> selection = SelectedFaces(m_CurrentObject);
    MizugiUV::PackOptions options;
    options.margin = m_PackMargin / 1000.0;
    options.rotate = m_PackRotate;
    MizugiUV::PackResult result = MizugiUV::PackIslands(faces, selection, options);
    if (!result.success) {
        Report(selection.empty() ? L"排布失败：当前对象没有有效 UV 孤岛" : L"排布失败：选区没有有效 UV 孤岛");
        return;
    }
    StoreFaceData(doc, faces, L"UV 完整孤岛排布");
    wchar_t text[224];
    swprintf_s(text, L"已排布 %d 个完整孤岛（%d 面），间距 %d‰，保持相对比例%s",
        result.islands, result.faces, m_PackMargin, options.rotate ? L"，允许 90° 旋转" : L"，不旋转");
    Report(text);
}

void MizugiUVPlugin::RunUVCheck(MQDocument doc)
{
    std::vector<MizugiUV::Face> faces;
    if (!CollectFaceData(doc, faces)) {
        Report(L"当前对象没有可检查的面");
        return;
    }
    MizugiUV::CheckResult result = MizugiUV::CheckUV(faces);
    m_CheckObject = m_CurrentObject;
    m_CheckFaces = result.problemFaces;
    wchar_t text[320];
    swprintf_s(text, L"UV 检查：缺失 %d｜越界 %d｜零面积 %d｜翻面 %d｜包围盒重叠 %d 对；问题面 %d",
        result.missing, result.outside, result.zeroArea, result.flipped, result.overlapPairs, int(result.problemFaces.size()));
    Report(text);
}

void MizugiUVPlugin::SelectUVProblems(MQDocument doc)
{
    if (m_CheckObject != m_CurrentObject) RunUVCheck(doc);
    if (m_CheckFaces.empty()) {
        Report(L"没有已记录的问题面；可先执行“检查 UV”");
        return;
    }
    ClearIncluded(doc);
    m_SyncingSelection = true;
    for (int face : m_CheckFaces) SetState(doc, m_CurrentObject, face, 1, false);
    m_SyncingSelection = false;
    wchar_t text[160];
    swprintf_s(text, L"已选中 %d 个问题面；重叠项按孤岛包围盒保守判断", int(m_CheckFaces.size()));
    Report(text);
}

bool MizugiUVPlugin::TransformUV(MQDocument doc, int operation, double du, double dv)
{
    if (!doc || (operation == 0 && std::fabs(du) + std::fabs(dv) <= 1e-12)) return false;
    std::vector<UVFaceRef> faces;
    UVFaceRef ref;
    for (const auto &entry : m_State) {
        if (entry.second == 1 && ResolveUVKey(doc, entry.first, ref)) faces.push_back(ref);
    }
    if (faces.empty()) return false;
    double center_u = 0, center_v = 0, scale = 1.0;
    if (operation != 0) {
        double min_u = 1e30, min_v = 1e30, max_u = -1e30, max_v = -1e30;
        bool any = false;
        for (const UVFaceRef &face : faces) {
            MQObject obj = doc->GetObject(face.object);
            int count = obj->GetFacePointCount(face.face);
            std::vector<MQCoordinate> coordinates(count);
            if (count > 0) obj->GetFaceCoordinateArray(face.face, coordinates.data());
            for (const MQCoordinate &coordinate : coordinates) {
                min_u = std::min(min_u, double(coordinate.u));
                max_u = std::max(max_u, double(coordinate.u));
                min_v = std::min(min_v, double(coordinate.v));
                max_v = std::max(max_v, double(coordinate.v));
                any = true;
            }
        }
        if (!any) return false;
        center_u = (min_u + max_u) * 0.5;
        center_v = (min_v + max_v) * 0.5;
        scale = operation == 1 ? 1.1 : (operation == 2 ? 1.0 / 1.1 : 1.0);
    }
    bool changed = false;
    for (const UVFaceRef &face : faces) {
        MQObject obj = doc->GetObject(face.object);
        int count = obj->GetFacePointCount(face.face);
        if (count < 3) continue;
        std::vector<MQCoordinate> coordinates(count);
        obj->GetFaceCoordinateArray(face.face, coordinates.data());
        for (MQCoordinate &coordinate : coordinates) {
            if (operation == 0) {
                coordinate.u += float(du);
                coordinate.v += float(dv);
            } else {
                double u = coordinate.u - center_u;
                double v = coordinate.v - center_v;
                if (operation == 3) std::swap(u, v), u = -u;
                coordinate.u = float(center_u + u * scale);
                coordinate.v = float(center_v + v * scale);
            }
        }
        obj->SetFaceCoordinateArray(face.face, coordinates.data());
        changed = true;
    }
    if (changed) {
        ++m_UVRevision;
        m_CheckObject = -1;
        m_CheckFaces.clear();
        if (operation != 0) {
            UpdateUndo(L"UV 变换");
            Refresh();
        } else {
            DWORD now = GetTickCount();
            if (now >= m_NextInteractiveUpdate) {
                m_NextInteractiveUpdate = now + 33;
                Refresh();
            }
        }
    }
    return changed;
}

UVPanel::UVPanel(MizugiUVPlugin *plugin)
    : MQWindow(MQWindow::GetSystemWidgetID(MQSystemWidget::OptionPanel)), m_Plugin(plugin)
{
    SetTitle(L"MizugiUV");
    MQFrame *root = CreateVerticalFrame(this);
    CreateLabel(root, L"UV 工作台 · 主 UV");
    CreateLabel(root, L"原生选择");
    const wchar_t *nativeNames[8] = {L"通常", L"接合面", L"带状", L"连续边", L"扩展", L"路径", L"现物指定", L"刷选"};
    const wchar_t *nativeIcons[8] = {L"select_normal.svg", L"select_join.svg", L"select_belt.svg", L"select_edgeloop.svg", L"select_grow.svg", L"select_route.svg", L"select_curobj.svg", L"select_brush.svg"};
    for (int row = 0; row < 2; ++row) {
        MQFrame *nativeRow = CreateHorizontalFrame(root);
        nativeRow->SetUniformSize(true);
        for (int col = 0; col < 4; ++col) {
            int index = row * 4 + col;
            m_NativeButtons[index] = CreateButton(nativeRow, nativeNames[index]);
            m_NativeButtons[index]->SetSystemSVGFile(nativeIcons[index]);
            m_NativeButtons[index]->SetImagePosition(MQButton::IMAGE_LEFT);
            m_NativeButtons[index]->AddClickEvent(this, &UVPanel::OnNativeMode);
        }
    }
    MQFrame *nativeChecks = CreateHorizontalFrame(root);
    m_SameMaterial = CreateCheckBox(nativeChecks, L"同材质");
    m_SameMaterial->AddChangedEvent(this, &UVPanel::OnNativeOptions);
    m_AlongCrease = CreateCheckBox(nativeChecks, L"路径沿折痕");
    m_AlongCrease->AddChangedEvent(this, &UVPanel::OnNativeOptions);
    m_CullBackfaces = CreateCheckBox(nativeChecks, L"剔除背面");
    m_CullBackfaces->AddChangedEvent(this, &UVPanel::OnNativeOptions);
    MQFrame *nativeValues = CreateHorizontalFrame(root);
    CreateLabel(nativeValues, L"角度");
    m_JoinAngle = CreateSpinBox(nativeValues);
    m_JoinAngle->SetMin(0);
    m_JoinAngle->SetMax(90);
    m_JoinAngle->SetPosition(0);
    m_JoinAngle->AddChangedEvent(this, &UVPanel::OnNativeOptions);
    CreateLabel(nativeValues, L"刷选半径");
    m_BrushRadius = CreateSpinBox(nativeValues);
    m_BrushRadius->SetMin(4);
    m_BrushRadius->SetMax(128);
    m_BrushRadius->SetPosition(24);
    m_BrushRadius->AddChangedEvent(this, &UVPanel::OnNativeOptions);
    MQFrame *modes = CreateHorizontalFrame(root);
    modes->SetUniformSize(true);
    m_ModeButtons[0] = CreateButton(modes, L"选择/补充");
    m_ModeButtons[0]->AddClickEvent(this, &UVPanel::OnSelect);
    m_ModeButtons[1] = CreateButton(modes, L"撤销选择");
    m_ModeButtons[1]->AddClickEvent(this, &UVPanel::OnNeutral);
    m_ModeButtons[2] = CreateButton(modes, L"排除");
    m_ModeButtons[2]->AddClickEvent(this, &UVPanel::OnExclude);
    MQFrame *actions = CreateHorizontalFrame(root);
    actions->SetUniformSize(true);
    m_ModeButtons[3] = CreateButton(actions, L"移动");
    m_ModeButtons[3]->AddClickEvent(this, &UVPanel::OnMove);
    MQButton *button = CreateButton(actions, L"全选对象");
    button->AddClickEvent(this, &UVPanel::OnAll);
    button = CreateButton(actions, L"清空状态");
    button->AddClickEvent(this, &UVPanel::OnClear);
    button = CreateButton(root, L"打开 UV 画布");
    button->AddClickEvent(this, &UVPanel::OnOpen);
    MQFrame *plane = CreateHorizontalFrame(root);
    plane->SetUniformSize(true);
    button = CreateButton(plane, L"平面分析");
    button->AddClickEvent(this, &UVPanel::OnPlane);
    button = CreateButton(plane, L"应用候选");
    button->AddClickEvent(this, &UVPanel::OnApply);
    button = CreateButton(plane, L"分析建议");
    button->AddClickEvent(this, &UVPanel::OnSuggest);
    button = CreateButton(root, L"按已选/候选面平面投影");
    button->AddClickEvent(this, &UVPanel::OnProject);
    CreateLabel(root, L"投影展开与 UV 孤岛");
    MQFrame *projections = CreateHorizontalFrame(root);
    projections->SetUniformSize(true);
    button = CreateButton(projections, L"盒式投影");
    button->AddClickEvent(this, &UVPanel::OnBox);
    button = CreateButton(projections, L"圆柱投影");
    button->AddClickEvent(this, &UVPanel::OnCylinder);
    MQFrame *islands = CreateHorizontalFrame(root);
    islands->SetUniformSize(true);
    button = CreateButton(islands, L"扩展完整孤岛");
    button->AddClickEvent(this, &UVPanel::OnIslands);
    button = CreateButton(islands, L"选择 UV 缝边");
    button->AddClickEvent(this, &UVPanel::OnSeams);
    MQFrame *packOptions = CreateHorizontalFrame(root);
    CreateLabel(packOptions, L"排布间距‰");
    m_PackMargin = CreateSpinBox(packOptions);
    m_PackMargin->SetMin(0);
    m_PackMargin->SetMax(50);
    m_PackMargin->SetPosition(10);
    m_PackMargin->AddChangedEvent(this, &UVPanel::OnNativeOptions);
    m_PackRotate = CreateCheckBox(packOptions, L"允许 90° 旋转");
    m_PackRotate->AddChangedEvent(this, &UVPanel::OnNativeOptions);
    button = CreateButton(root, L"完整孤岛排布（无选区=当前对象）");
    button->AddClickEvent(this, &UVPanel::OnPack);
    MQFrame *checks = CreateHorizontalFrame(root);
    checks->SetUniformSize(true);
    button = CreateButton(checks, L"检查 UV");
    button->AddClickEvent(this, &UVPanel::OnCheck);
    button = CreateButton(checks, L"选择问题面");
    button->AddClickEvent(this, &UVPanel::OnProblems);
    MQFrame *transform = CreateHorizontalFrame(root);
    transform->SetUniformSize(true);
    button = CreateButton(transform, L"放大 10%");
    button->AddClickEvent(this, &UVPanel::OnScaleUp);
    button = CreateButton(transform, L"缩小 10%");
    button->AddClickEvent(this, &UVPanel::OnScaleDown);
    button = CreateButton(transform, L"旋转 90°");
    button->AddClickEvent(this, &UVPanel::OnRotate);
    m_Status = CreateLabel(root);
    m_Status->SetWordWrap(true);
    m_Status->SetHintSizeRateY(4);
    Refresh();
}

void UVPanel::Refresh()
{
    for (int i = 0; i < 4; ++i) {
        if (m_ModeButtons[i] && m_ModeButtons[i]->GetDown() != (i == m_Plugin->m_Mode)) {
            m_ModeButtons[i]->SetDown(i == m_Plugin->m_Mode);
        }
    }
    for (int i = 0; i < 8; ++i) {
        if (m_NativeButtons[i] && m_NativeButtons[i]->GetDown() != (i == m_Plugin->m_NativeMode)) {
            m_NativeButtons[i]->SetDown(i == m_Plugin->m_NativeMode);
        }
    }
    if (!m_Status) return;
    const wchar_t *modes[] = {L"选择/补充", L"撤销选择", L"排除", L"UV 移动"};
    wchar_t summary[256];
    swprintf_s(summary, L"模式：%s\n已选 %d｜排除 %d｜候选 %d\n排除不会被自动分析覆盖。",
        modes[m_Plugin->m_Mode], m_Plugin->m_IncludedCount, m_Plugin->m_ExcludedCount, int(m_Plugin->m_Candidates.size()));
    std::wstring text = summary;
    if (!m_Plugin->m_ToolStatus.empty()) text += L"\n" + m_Plugin->m_ToolStatus;
    if (m_Status->GetText() != text) m_Status->SetText(text);
}

BOOL UVPanel::OnNativeMode(MQWidgetBase *sender, MQDocument)
{
    for (int i = 0; i < 8; ++i) {
        if (m_NativeButtons[i] == sender) {
            m_Plugin->m_NativeMode = i;
            m_Plugin->m_RouteObject = -1;
            m_Plugin->m_RouteFace = -1;
            m_Plugin->m_BrushActive = false;
            m_Plugin->Refresh();
            return TRUE;
        }
    }
    return TRUE;
}

BOOL UVPanel::OnNativeOptions(MQWidgetBase*, MQDocument)
{
    m_Plugin->m_NativeOptions.sameMaterial = m_SameMaterial->GetChecked();
    m_Plugin->m_NativeOptions.alongCrease = m_AlongCrease->GetChecked();
    m_Plugin->m_NativeOptions.cullBackfaces = m_CullBackfaces->GetChecked();
    m_Plugin->m_NativeOptions.joinAngle = float(m_JoinAngle->GetPosition());
    m_Plugin->m_NativeOptions.brushRadius = float(m_BrushRadius->GetPosition());
    m_Plugin->m_PackMargin = m_PackMargin->GetPosition();
    m_Plugin->m_PackRotate = m_PackRotate->GetChecked();
    return TRUE;
}

BOOL UVPanel::OnOpen(MQWidgetBase*, MQDocument doc)
{
    if (!m_Plugin->m_Editor) m_Plugin->m_Editor = new UVEditorWindow(m_Plugin);
    m_Plugin->m_Doc = doc;
    m_Plugin->m_Editor->SetVisible(true);
    m_Plugin->m_Editor->Refresh();
    return TRUE;
}

BOOL UVPanel::OnSelect(MQWidgetBase*, MQDocument) { m_Plugin->SetMode(0); return TRUE; }
BOOL UVPanel::OnNeutral(MQWidgetBase*, MQDocument) { m_Plugin->SetMode(1); return TRUE; }
BOOL UVPanel::OnExclude(MQWidgetBase*, MQDocument) { m_Plugin->SetMode(2); return TRUE; }
BOOL UVPanel::OnMove(MQWidgetBase*, MQDocument)
{
    m_Plugin->SetMode(3);
    m_Plugin->SetStatusString(L"移动模式拖动已选 UV；Shift 追加选择，Ctrl 移除");
    return TRUE;
}

BOOL UVPanel::OnAll(MQWidgetBase*, MQDocument doc)
{
    MQObject obj = doc ? doc->GetObject(m_Plugin->m_CurrentObject) : nullptr;
    if (!obj) return TRUE;
    m_Plugin->m_SyncingSelection = true;
    for (int fi = 0; fi < obj->GetFaceCount(); ++fi) {
        if (obj->GetFacePointCount(fi) < 3) continue;
        uint64_t key = MakeUVKey(doc, m_Plugin->m_CurrentObject, fi);
        m_Plugin->m_State[key] = 1;
        m_Plugin->m_NativeSelected.insert(key);
        doc->AddSelectFace(m_Plugin->m_CurrentObject, fi);
    }
    m_Plugin->m_SyncingSelection = false;
    m_Plugin->m_Candidates.clear();
    m_Plugin->m_PlaneValid = false;
    m_Plugin->RecountSelection();
    ++m_Plugin->m_SelectionRevision;
    m_Plugin->Refresh();
    return TRUE;
}

BOOL UVPanel::OnClear(MQWidgetBase*, MQDocument doc)
{
    UVFaceRef ref;
    m_Plugin->m_SyncingSelection = true;
    for (const auto &entry : m_Plugin->m_State) {
        if (entry.second == 1 && ResolveUVKey(doc, entry.first, ref)) doc->DeleteSelectFace(ref.object, ref.face);
    }
    m_Plugin->m_SyncingSelection = false;
    m_Plugin->m_State.clear();
    m_Plugin->m_NativeSelected.clear();
    m_Plugin->m_IncludedCount = 0;
    m_Plugin->m_ExcludedCount = 0;
    m_Plugin->m_Candidates.clear();
    m_Plugin->m_PlaneValid = false;
    ++m_Plugin->m_SelectionRevision;
    m_Plugin->Refresh();
    return TRUE;
}

BOOL UVPanel::OnPlane(MQWidgetBase*, MQDocument doc) { m_Plugin->AnalyzePlane(doc); return TRUE; }
BOOL UVPanel::OnApply(MQWidgetBase*, MQDocument doc) { m_Plugin->ApplyCandidates(doc); return TRUE; }
BOOL UVPanel::OnSuggest(MQWidgetBase*, MQDocument doc) { m_Plugin->Suggest(doc); return TRUE; }
BOOL UVPanel::OnProject(MQWidgetBase*, MQDocument doc) { m_Plugin->ProjectPlane(doc); return TRUE; }
BOOL UVPanel::OnBox(MQWidgetBase*, MQDocument doc) { m_Plugin->ProjectAlgorithm(doc, false); return TRUE; }
BOOL UVPanel::OnCylinder(MQWidgetBase*, MQDocument doc) { m_Plugin->ProjectAlgorithm(doc, true); return TRUE; }
BOOL UVPanel::OnIslands(MQWidgetBase*, MQDocument doc) { m_Plugin->SelectUVIslands(doc); return TRUE; }
BOOL UVPanel::OnSeams(MQWidgetBase*, MQDocument doc) { m_Plugin->SelectUVSeams(doc); return TRUE; }
BOOL UVPanel::OnPack(MQWidgetBase*, MQDocument doc) { m_Plugin->PackUV(doc); return TRUE; }
BOOL UVPanel::OnCheck(MQWidgetBase*, MQDocument doc) { m_Plugin->RunUVCheck(doc); return TRUE; }
BOOL UVPanel::OnProblems(MQWidgetBase*, MQDocument doc) { m_Plugin->SelectUVProblems(doc); return TRUE; }
BOOL UVPanel::OnScaleUp(MQWidgetBase*, MQDocument doc) { m_Plugin->TransformUV(doc, 1); return TRUE; }
BOOL UVPanel::OnScaleDown(MQWidgetBase*, MQDocument doc) { m_Plugin->TransformUV(doc, 2); return TRUE; }
BOOL UVPanel::OnRotate(MQWidgetBase*, MQDocument doc) { m_Plugin->TransformUV(doc, 3); return TRUE; }

UVEditorWindow::UVEditorWindow(MizugiUVPlugin *plugin) : MQWindow(), m_Plugin(plugin)
{
    SetTitle(L"MizugiUV · 主 UV");
    SetCanResize(true);
    SetMaximizeButton(true);
    SetWidth(480);
    SetHeight(420);
    MQFrame *root = CreateVerticalFrame(this);
    root->SetVertLayout(MQWidgetBase::LAYOUT_FILL);
    root->SetHorzLayout(MQWidgetBase::LAYOUT_FILL);
    MQFrame *toolbar = CreateHorizontalFrame(root);
    toolbar->SetUniformSize(true);
    m_ModeButtons[0] = CreateButton(toolbar, L"选择");
    m_ModeButtons[0]->AddClickEvent(this, &UVEditorWindow::OnSelect);
    m_ModeButtons[1] = CreateButton(toolbar, L"撤销");
    m_ModeButtons[1]->AddClickEvent(this, &UVEditorWindow::OnNeutral);
    m_ModeButtons[2] = CreateButton(toolbar, L"排除");
    m_ModeButtons[2]->AddClickEvent(this, &UVEditorWindow::OnExclude);
    m_ModeButtons[3] = CreateButton(toolbar, L"移动");
    m_ModeButtons[3]->AddClickEvent(this, &UVEditorWindow::OnMove);
    MQButton *button = CreateButton(toolbar, L"适应");
    button->AddClickEvent(this, &UVEditorWindow::OnFit);
    m_Canvas = CreatePaintBox(root);
    m_Canvas->SetWidth(400);
    m_Canvas->SetHeight(300);
    m_Canvas->SetHintSizeRateX(28);
    m_Canvas->SetHintSizeRateY(12);
    m_Canvas->SetVertLayout(MQWidgetBase::LAYOUT_FILL);
    m_Canvas->SetHorzLayout(MQWidgetBase::LAYOUT_FILL);
    m_Canvas->AddPaintEvent(this, &UVEditorWindow::OnPaint);
    m_Canvas->AddLeftDownEvent(this, &UVEditorWindow::OnLeftDown);
    m_Canvas->AddMouseMoveEvent(this, &UVEditorWindow::OnLeftMove);
    m_Canvas->AddLeftUpEvent(this, &UVEditorWindow::OnLeftUp);
    m_Status = CreateLabel(root, L"绿色已选｜黄色候选｜红色排除");
    AddHideEvent(this, &UVEditorWindow::OnHide);
    SetWidth(480);
    SetHeight(420);
    Refresh();
}

void UVEditorWindow::Refresh()
{
    for (int i = 0; i < 4; ++i) {
        if (m_ModeButtons[i] && m_ModeButtons[i]->GetDown() != (i == m_Plugin->m_Mode)) {
            m_ModeButtons[i]->SetDown(i == m_Plugin->m_Mode);
        }
    }
    if (m_Canvas) m_Canvas->Repaint(false);
    if (m_Status) {
        wchar_t text[160];
        swprintf_s(text, L"主 UV｜已选 %d｜候选 %d｜移动模式可拖动", m_Plugin->m_IncludedCount, int(m_Plugin->m_Candidates.size()));
        if (m_Status->GetText() != text) m_Status->SetText(text);
    }
}

void UVEditorWindow::FinishDrag(MQDocument, bool commit)
{
    if (m_AreaSelecting) {
        m_AreaSelecting = false;
        if (m_Canvas) m_Canvas->CaptureMouse(false);
    }
    if (!m_Dragging) return;
    bool update = commit && m_DragMoved;
    m_Dragging = false;
    m_DragMoved = false;
    if (m_Canvas) m_Canvas->CaptureMouse(false);
    if (update) m_Plugin->UpdateUndo(L"UV 移动");
    m_Plugin->Refresh();
}

void UVEditorWindow::ApplyUVArea(MQDocument doc, bool shift, bool ctrl)
{
    if (!m_AreaSelecting) return;
    if (!shift && !ctrl && (m_Plugin->m_Mode == 0 || m_Plugin->m_Mode == 3)) m_Plugin->ClearIncluded(doc);
    if (m_AreaStart.x != m_AreaCurrent.x || m_AreaStart.y != m_AreaCurrent.y) {
        MQObject obj = doc ? doc->GetObject(m_Plugin->m_CurrentObject) : nullptr;
        if (obj && obj->GetVisible()) {
            int width = m_Canvas->GetWidth();
            int height = m_Canvas->GetHeight();
            double side = std::max(50, std::min(width, height) - 80) * m_Plugin->m_ViewScale;
            double x0 = (width - side) * 0.5 + m_Plugin->m_ViewX;
            double y0 = (height - side) * 0.5 + m_Plugin->m_ViewY;
            int left = std::min(m_AreaStart.x, m_AreaCurrent.x);
            int right = std::max(m_AreaStart.x, m_AreaCurrent.x);
            int top = std::min(m_AreaStart.y, m_AreaCurrent.y);
            int bottom = std::max(m_AreaStart.y, m_AreaCurrent.y);
            auto applyCenter = [&](int fi, MQCoordinate center) {
                double x = x0 + side * center.u;
                double y = y0 + side * (1.0 - center.v);
                if (x < left || x > right || y < top || y > bottom) return;
                char state = (ctrl || m_Plugin->m_Mode == 1) ? 0 : (m_Plugin->m_Mode == 2 ? 2 : 1);
                m_Plugin->SetState(doc, m_Plugin->m_CurrentObject, fi, state, false);
            };
            m_Plugin->m_SyncingSelection = true;
            if (m_PaintCache.valid && m_PaintCache.doc == doc && m_PaintCache.currentObject == m_Plugin->m_CurrentObject &&
                m_PaintCache.geometryRevision == m_Plugin->m_GeometryRevision && m_PaintCache.uvRevision == m_Plugin->m_UVRevision) {
                for (const UVPaintFace &cached : m_PaintCache.faces) applyCenter(cached.face, cached.center);
            } else {
                int face_count = obj->GetFaceCount();
                for (int fi = 0; fi < face_count; ++fi) {
                    int count = obj->GetFacePointCount(fi);
                    if (count < 3) continue;
                    std::vector<MQCoordinate> coordinates(count);
                    obj->GetFaceCoordinateArray(fi, coordinates.data());
                    MQCoordinate center(0, 0);
                    for (const MQCoordinate &coordinate : coordinates) {
                        center.u += coordinate.u;
                        center.v += coordinate.v;
                    }
                    center.u /= count;
                    center.v /= count;
                    applyCenter(fi, center);
                }
            }
            m_Plugin->m_SyncingSelection = false;
        }
    }
    m_AreaSelecting = false;
    m_Canvas->CaptureMouse(false);
    m_Plugin->Refresh();
}

BOOL UVEditorWindow::OnHide(MQWidgetBase*, MQDocument doc)
{
    FinishDrag(doc, true);
    return FALSE;
}

BOOL UVEditorWindow::OnSelect(MQWidgetBase*, MQDocument) { m_Plugin->SetMode(0); return TRUE; }
BOOL UVEditorWindow::OnNeutral(MQWidgetBase*, MQDocument) { m_Plugin->SetMode(1); return TRUE; }
BOOL UVEditorWindow::OnExclude(MQWidgetBase*, MQDocument) { m_Plugin->SetMode(2); return TRUE; }
BOOL UVEditorWindow::OnMove(MQWidgetBase*, MQDocument) { m_Plugin->SetMode(3); return TRUE; }
BOOL UVEditorWindow::OnFit(MQWidgetBase*, MQDocument)
{
    m_Plugin->m_ViewScale = 1.0;
    m_Plugin->m_ViewX = 0.0;
    m_Plugin->m_ViewY = 0.0;
    Refresh();
    return TRUE;
}

MQCoordinate UVEditorWindow::ScreenToUV(POINT point)
{
    int width = m_Canvas->GetWidth();
    int height = m_Canvas->GetHeight();
    double side = std::max(50, std::min(width, height) - 80) * m_Plugin->m_ViewScale;
    double x0 = (width - side) * 0.5 + m_Plugin->m_ViewX;
    double y0 = (height - side) * 0.5 + m_Plugin->m_ViewY;
    return MQCoordinate(float((point.x - x0) / side), float(1.0 - (point.y - y0) / side));
}

bool UVEditorWindow::HitUV(MQDocument doc, POINT point, int &face)
{
    MQObject obj = doc ? doc->GetObject(m_Plugin->m_CurrentObject) : nullptr;
    if (!obj || !obj->GetVisible()) return false;
    MQCoordinate query = ScreenToUV(point);
    auto contains = [query](const std::vector<MQCoordinate> &coordinates) {
        bool inside = false;
        MQCoordinate previous = coordinates.back();
        for (const MQCoordinate &current : coordinates) {
            if ((current.v > query.v) != (previous.v > query.v) &&
                query.u < (previous.u - current.u) * (query.v - current.v) / (previous.v - current.v) + current.u) {
                inside = !inside;
            }
            previous = current;
        }
        return inside;
    };
    if (m_PaintCache.valid && m_PaintCache.doc == doc && m_PaintCache.currentObject == m_Plugin->m_CurrentObject &&
        m_PaintCache.geometryRevision == m_Plugin->m_GeometryRevision && m_PaintCache.uvRevision == m_Plugin->m_UVRevision) {
        for (auto it = m_PaintCache.faces.rbegin(); it != m_PaintCache.faces.rend(); ++it) {
            if (contains(it->coordinates)) {
                face = it->face;
                return true;
            }
        }
        return false;
    }
    for (int fi = obj->GetFaceCount() - 1; fi >= 0; --fi) {
        int count = obj->GetFacePointCount(fi);
        if (count < 3) continue;
        std::vector<MQCoordinate> coordinates(count);
        obj->GetFaceCoordinateArray(fi, coordinates.data());
        if (contains(coordinates)) {
            face = fi;
            return true;
        }
    }
    return false;
}

BOOL UVEditorWindow::OnPaint(MQWidgetBase*, MQDocument doc, MQWidgetPaintParam &param)
{
    if (!param.Canvas) return TRUE;
    int width = m_Canvas->GetWidth();
    int height = m_Canvas->GetHeight();
    double side = std::max(50, std::min(width, height) - 80) * m_Plugin->m_ViewScale;
    double x0 = (width - side) * 0.5 + m_Plugin->m_ViewX;
    double y0 = (height - side) * 0.5 + m_Plugin->m_ViewY;
    const int cells = 16;
    auto draw_background = [&](MQCanvas *target) {
        target->Clear(35, 39, 45, 255);
        for (int y = 0; y < cells; ++y) {
            for (int x = 0; x < cells; ++x) {
                int shade = (x + y) % 2 ? 74 : 110;
                target->SetColor(shade, shade, shade, 255);
                target->FillRect(float(x0 + side * x / cells), float(y0 + side * y / cells),
                    float(side / cells + 0.5), float(side / cells + 0.5));
            }
        }
        target->SetColor(220, 220, 220, 255);
        target->SetStrokeWidth(1.5f);
        target->DrawRect(float(x0), float(y0), float(side), float(side));
    };
    MQObject obj = doc ? doc->GetObject(m_Plugin->m_CurrentObject) : nullptr;
    if (obj && obj->GetVisible()) {
        bool rebuildGeometry = !m_PaintCache.valid || m_PaintCache.doc != doc || m_PaintCache.currentObject != m_Plugin->m_CurrentObject ||
            m_PaintCache.geometryRevision != m_Plugin->m_GeometryRevision || m_PaintCache.uvRevision != m_Plugin->m_UVRevision;
        if (rebuildGeometry) {
            UVPerfScope perf(m_Plugin->m_UVGeometryPerf, obj->GetFaceCount());
            m_PaintCache.faces.clear();
            int face_count = obj->GetFaceCount();
            m_PaintCache.faces.reserve(face_count);
            for (int fi = 0; fi < face_count; ++fi) {
                int count = obj->GetFacePointCount(fi);
                if (count < 3) continue;
                UVPaintFace cached;
                cached.face = fi;
                cached.coordinates.resize(count);
                obj->GetFaceCoordinateArray(fi, cached.coordinates.data());
                cached.center = MQCoordinate(0, 0);
                for (const MQCoordinate &coordinate : cached.coordinates) {
                    cached.center.u += coordinate.u;
                    cached.center.v += coordinate.v;
                }
                cached.center.u /= count;
                cached.center.v /= count;
                m_PaintCache.faces.push_back(std::move(cached));
            }
            m_PaintCache.valid = true;
            m_PaintCache.bitmapValid = false;
            m_PaintCache.doc = doc;
            m_PaintCache.currentObject = m_Plugin->m_CurrentObject;
            m_PaintCache.geometryRevision = m_Plugin->m_GeometryRevision;
            m_PaintCache.uvRevision = m_Plugin->m_UVRevision;
        }
        bool rebuildBitmap = !m_PaintCache.bitmapValid || m_PaintCache.selectionRevision != m_Plugin->m_SelectionRevision ||
            m_PaintCache.width != width || m_PaintCache.height != height || m_PaintCache.scale != m_Plugin->m_ViewScale ||
            m_PaintCache.x != m_Plugin->m_ViewX || m_PaintCache.y != m_Plugin->m_ViewY;
        if (rebuildBitmap) {
            UVPerfScope perf(m_Plugin->m_UVBitmapPerf, m_PaintCache.faces.size());
            m_PaintCache.offscreen = std::make_unique<MQCanvas>(0, 0, width, height);
            draw_background(m_PaintCache.offscreen.get());
            for (UVPaintFace &cached : m_PaintCache.faces) {
                cached.state = m_Plugin->State(doc, m_Plugin->m_CurrentObject, cached.face);
                cached.candidate = m_Plugin->m_Candidates.count(MakeUVKey(doc, m_Plugin->m_CurrentObject, cached.face)) != 0;
                cached.points.clear();
                cached.points.reserve(cached.coordinates.size() + 1);
                for (const MQCoordinate &coordinate : cached.coordinates) {
                    cached.points.push_back(MQCanvasPoint(float(x0 + side * coordinate.u), float(y0 + side * (1.0 - coordinate.v))));
                }
                cached.points.push_back(cached.points.front());
                int count = int(cached.points.size()) - 1;
                if (cached.state || cached.candidate) {
                    if (cached.state == 2) m_PaintCache.offscreen->SetColor(255, 70, 70, 70);
                    else if (cached.state == 1) m_PaintCache.offscreen->SetColor(70, 255, 130, 70);
                    else m_PaintCache.offscreen->SetColor(255, 225, 50, 70);
                    m_PaintCache.offscreen->FillPolygon(cached.points.data(), count);
                }
                if (cached.state == 2) m_PaintCache.offscreen->SetColor(255, 70, 70, 255);
                else if (cached.state == 1) m_PaintCache.offscreen->SetColor(70, 255, 130, 255);
                else if (cached.candidate) m_PaintCache.offscreen->SetColor(255, 225, 50, 255);
                else m_PaintCache.offscreen->SetColor(25, 30, 35, 230);
                m_PaintCache.offscreen->SetStrokeWidth(cached.state ? 2.0f : 0.8f);
                m_PaintCache.offscreen->DrawPolyline(cached.points.data(), int(cached.points.size()));
            }
            m_PaintCache.bitmapValid = true;
            m_PaintCache.selectionRevision = m_Plugin->m_SelectionRevision;
            m_PaintCache.width = width;
            m_PaintCache.height = height;
            m_PaintCache.scale = m_Plugin->m_ViewScale;
            m_PaintCache.x = m_Plugin->m_ViewX;
            m_PaintCache.y = m_Plugin->m_ViewY;
        }
        if (m_PaintCache.bitmapValid) {
            unsigned char *buffer = nullptr;
            size_t rowBytes = 0;
            m_PaintCache.offscreen->GetBitmap(buffer, rowBytes);
            if (buffer && rowBytes > 0) {
                BITMAPINFO info = {};
                info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                info.bmiHeader.biWidth = width;
                info.bmiHeader.biHeight = -height;
                info.bmiHeader.biPlanes = 1;
                info.bmiHeader.biBitCount = 32;
                info.bmiHeader.biCompression = BI_RGB;
                info.bmiHeader.biSizeImage = DWORD(rowBytes * height);
                param.Canvas->DrawDIB(&info, buffer, 0, 0, width, height);
            }
        }
    } else {
        m_PaintCache.valid = false;
        m_PaintCache.bitmapValid = false;
        draw_background(param.Canvas);
    }
    if (m_AreaSelecting) {
        param.Canvas->SetColor(240, 240, 240, 255);
        param.Canvas->SetStrokeWidth(1.0f);
        param.Canvas->DrawRect(float(std::min(m_AreaStart.x, m_AreaCurrent.x)), float(std::min(m_AreaStart.y, m_AreaCurrent.y)),
            float(std::abs(m_AreaCurrent.x - m_AreaStart.x)), float(std::abs(m_AreaCurrent.y - m_AreaStart.y)));
    }
    param.Canvas->SetColor(240, 240, 240, 255);
    param.Canvas->SetFontSize(13);
    param.Canvas->DrawText(L"单选｜Shift追加｜Ctrl移除｜空白拖框", 10, 10, 340, 24, false);
    return TRUE;
}

BOOL UVEditorWindow::OnLeftDown(MQWidgetBase*, MQDocument doc, MQWidgetMouseParam &param)
{
    m_AreaSelecting = false;
    int face;
    if (HitUV(doc, param.ClientPos, face)) {
        int object = m_Plugin->m_CurrentObject;
        if (m_Plugin->m_Mode == 3 && m_Plugin->Included(doc, object, face)) {
            m_Dragging = true;
            m_DragMoved = false;
            m_LastUV = ScreenToUV(param.ClientPos);
            m_Canvas->CaptureMouse(true);
            return TRUE;
        }
        m_Plugin->ClickFace(doc, object, face, param.Shift, param.Ctrl);
        return TRUE;
    }
    m_AreaSelecting = true;
    m_AreaStart = param.ClientPos;
    m_AreaCurrent = param.ClientPos;
    m_Canvas->CaptureMouse(true);
    return TRUE;
}

BOOL UVEditorWindow::OnLeftMove(MQWidgetBase*, MQDocument doc, MQWidgetMouseParam &param)
{
    if (m_AreaSelecting) {
        m_AreaCurrent = param.ClientPos;
        m_Canvas->Repaint(false);
        return TRUE;
    }
    if (!m_Dragging) return FALSE;
    MQCoordinate uv = ScreenToUV(param.ClientPos);
    double du = uv.u - m_LastUV.u;
    double dv = uv.v - m_LastUV.v;
    m_LastUV = uv;
    if (m_Plugin->TransformUV(doc, 0, du, dv)) m_DragMoved = true;
    return TRUE;
}

BOOL UVEditorWindow::OnLeftUp(MQWidgetBase*, MQDocument doc, MQWidgetMouseParam &param)
{
    if (m_AreaSelecting) {
        ApplyUVArea(doc, param.Shift, param.Ctrl);
        return TRUE;
    }
    if (!m_Dragging) return FALSE;
    FinishDrag(doc, true);
    return TRUE;
}

MQBasePlugin *GetPluginClass()
{
    static MizugiUVPlugin plugin;
    return &plugin;
}

BOOL APIENTRY DllMain(HINSTANCE, DWORD, LPVOID)
{
    return TRUE;
}
