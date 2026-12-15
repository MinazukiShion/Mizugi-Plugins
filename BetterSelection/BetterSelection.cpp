#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <utility>
#include <vector>
#include "MQBasePlugin.h"
#include "MQWidget.h"

#define BETTER_SELECTION_PRODUCT 0x55534D31
#define BETTER_SELECTION_PLUGIN  0x42534531

class BetterSelectionPlugin;

class BetterSelectionWindow : public MQWindow
{
public:
    BetterSelectionWindow(int id, BetterSelectionPlugin *plugin);
    BOOL OnSelectObjects(MQWidgetBase *sender, MQDocument doc);
    BOOL OnSelectFaces(MQWidgetBase *sender, MQDocument doc);

private:
    BetterSelectionPlugin *m_Plugin;
};

class BetterSelectionPlugin : public MQCommandPlugin
{
public:
    BetterSelectionPlugin();

    void GetPlugInID(DWORD *product, DWORD *id) override;
    const char *GetPlugInName() override;
    const wchar_t *EnumString() override;
    BOOL Initialize() override;
    void Exit() override;
    BOOL Activate(MQDocument doc, BOOL flag) override;

    void SelectHierarchyObjects(MQDocument doc, bool append);
    void SelectHierarchyFaces(MQDocument doc, bool append);

private:
    struct HierarchyBlock {
        std::vector<MQObject> sources;
    };

    std::vector<MQObject> GetRoots(MQDocument doc);
    std::vector<HierarchyBlock> GetHierarchyBlocks(MQDocument doc, const std::vector<MQObject>& roots);
    std::vector<int> GetHierarchyIndices(MQDocument doc, const std::vector<MQObject>& roots);
    int GetSelectedObjectCount(MQDocument doc);

    BetterSelectionWindow *m_Window;
};

BetterSelectionWindow::BetterSelectionWindow(int id, BetterSelectionPlugin *plugin)
    : MQWindow(id), m_Plugin(plugin)
{
    MQFrame *frame = CreateVerticalFrame(this);
    frame->SetOutSpace(0.2);

    CreateLabel(frame, L"以已选对象为根；无已选对象时使用当前对象");
    MQButton *objects = CreateButton(frame, L"选择层级对象");
    objects->AddClickEvent(this, &BetterSelectionWindow::OnSelectObjects);

    MQButton *faces = CreateButton(frame, L"选择层级全部面");
    faces->AddClickEvent(this, &BetterSelectionWindow::OnSelectFaces);

    CreateLabel(frame, L"选择：普通点击替换　Shift＋点击追加");
    CreateLabel(frame, L"面选择包含隐藏对象，明确跳过锁定对象");
}

BOOL BetterSelectionWindow::OnSelectObjects(MQWidgetBase *, MQDocument doc)
{
    m_Plugin->SelectHierarchyObjects(doc, (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
    return TRUE;
}

BOOL BetterSelectionWindow::OnSelectFaces(MQWidgetBase *, MQDocument doc)
{
    m_Plugin->SelectHierarchyFaces(doc, (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
    return TRUE;
}

BetterSelectionPlugin::BetterSelectionPlugin()
    : m_Window(nullptr)
{
}

void BetterSelectionPlugin::GetPlugInID(DWORD *product, DWORD *id)
{
    *product = BETTER_SELECTION_PRODUCT;
    *id = BETTER_SELECTION_PLUGIN;
}

const char *BetterSelectionPlugin::GetPlugInName()
{
    return "BetterSelection v1.3";
}

const wchar_t *BetterSelectionPlugin::EnumString()
{
    return L"BetterSelection";
}

BOOL BetterSelectionPlugin::Initialize()
{
    return TRUE;
}

void BetterSelectionPlugin::Exit()
{
    delete m_Window;
    m_Window = nullptr;
}

BOOL BetterSelectionPlugin::Activate(MQDocument, BOOL flag)
{
    if (flag){
        delete m_Window;
        m_Window = new BetterSelectionWindow(MQWindow::GetSystemWidgetID(MQSystemWidget::OptionPanel), this);
        m_Window->SetTitle(L"BetterSelection");
        POINT size = m_Window->GetJustSize();
        m_Window->SetWidth(size.x);
        m_Window->SetHeight(size.y);
        m_Window->SetVisible(true);
        SetStatusString(L"层级选择；普通点击替换，Shift＋点击追加");
    }else{
        // The host may destroy OptionPanel children while deactivating the command.
        delete m_Window;
        m_Window = nullptr;
    }
    return flag;
}

std::vector<MQObject> BetterSelectionPlugin::GetRoots(MQDocument doc)
{
    std::vector<MQObject> roots;
    if (!doc) return roots;

    const int objectCount = doc->GetObjectCount();
    for (int oi = 0; oi < objectCount; ++oi){
        MQObject obj = doc->GetObject(oi);
        if (obj && obj->GetSelected()) roots.push_back(obj);
    }

    if (roots.empty()){
        MQObject current = doc->GetObject(doc->GetCurrentObjectIndex());
        if (current) roots.push_back(current);
    }
    return roots;
}

std::vector<BetterSelectionPlugin::HierarchyBlock> BetterSelectionPlugin::GetHierarchyBlocks(
    MQDocument doc, const std::vector<MQObject>& roots)
{
    std::vector<HierarchyBlock> blocks;
    if (!doc) return blocks;

    // Metasequoia stores hierarchy as document order + absolute depth. A root's
    // complete subtree ends immediately before the next object whose depth is
    // less than or equal to the root depth.
    const int objectCount = doc->GetObjectCount();
    int previousEnd = -1;
    for (MQObject root : roots){
        if (!root) continue;
        const int rootIndex = doc->GetObjectIndex(root);
        if (rootIndex < 0 || rootIndex >= objectCount || rootIndex < previousEnd) continue;

        const int rootDepth = root->GetDepth();
        int end = rootIndex + 1;
        while (end < objectCount){
            MQObject next = doc->GetObject(end);
            if (next && next->GetDepth() <= rootDepth) break;
            ++end;
        }

        HierarchyBlock block;
        for (int oi = rootIndex; oi < end; ++oi){
            MQObject obj = doc->GetObject(oi);
            if (obj) block.sources.push_back(obj);
        }
        if (block.sources.empty()) continue;
        blocks.push_back(std::move(block));
        previousEnd = end;
    }
    return blocks;
}

std::vector<int> BetterSelectionPlugin::GetHierarchyIndices(
    MQDocument doc, const std::vector<MQObject>& roots)
{
    std::vector<int> result;
    const std::vector<HierarchyBlock> blocks = GetHierarchyBlocks(doc, roots);
    for (const HierarchyBlock& block : blocks){
        for (MQObject obj : block.sources){
            const int oi = doc->GetObjectIndex(obj);
            if (oi >= 0) result.push_back(oi);
        }
    }
    return result;
}

int BetterSelectionPlugin::GetSelectedObjectCount(MQDocument doc)
{
    int count = 0;
    if (!doc) return count;
    const int objectCount = doc->GetObjectCount();
    for (int oi = 0; oi < objectCount; ++oi){
        MQObject obj = doc->GetObject(oi);
        if (obj && obj->GetSelected()) ++count;
    }
    return count;
}

void BetterSelectionPlugin::SelectHierarchyObjects(MQDocument doc, bool append)
{
    if (!doc) return;
    const std::vector<MQObject> roots = GetRoots(doc);
    if (roots.empty()){
        SetStatusString(L"选择层级对象：没有可用的根对象");
        return;
    }
    const std::vector<int> targets = GetHierarchyIndices(doc, roots);

    if (!append){
        const int objectCount = doc->GetObjectCount();
        for (int oi = 0; oi < objectCount; ++oi){
            MQObject obj = doc->GetObject(oi);
            if (obj) obj->SetSelected(FALSE);
        }
    }
    for (int oi : targets){
        MQObject obj = doc->GetObject(oi);
        if (obj) obj->SetSelected(TRUE);
    }

    wchar_t status[192];
    swprintf_s(status, L"层级对象：根 %zu，本次 %zu，当前共选 %d%s",
        roots.size(), targets.size(), GetSelectedObjectCount(doc), append ? L"（Shift 追加）" : L"");
    SetStatusString(status);
    RedrawAllScene();
}

void BetterSelectionPlugin::SelectHierarchyFaces(MQDocument doc, bool append)
{
    if (!doc) return;
    const std::vector<MQObject> roots = GetRoots(doc);
    if (roots.empty()){
        SetStatusString(L"选择层级全部面：没有可用的根对象");
        return;
    }
    const std::vector<int> targets = GetHierarchyIndices(doc, roots);

    if (!append) doc->ClearSelect(MQDOC_CLEARSELECT_FACE);

    int selectedFaces = 0;
    int skippedLocked = 0;
    for (int oi : targets){
        MQObject obj = doc->GetObject(oi);
        if (!obj) continue;
        if (obj->GetLocking()){
            ++skippedLocked;
            continue;
        }
        const int faceCount = obj->GetFaceCount();
        for (int fi = 0; fi < faceCount; ++fi){
            if (obj->GetFacePointCount(fi) <= 0) continue;
            if (doc->AddSelectFace(oi, fi)) ++selectedFaces;
        }
    }

    wchar_t status[224];
    swprintf_s(status, L"层级全部面：根 %zu，选中 %d 面，跳过 %d 个锁定对象%s",
        roots.size(), selectedFaces, skippedLocked, append ? L"（Shift 追加）" : L"");
    SetStatusString(status);
    RedrawAllScene();
}

MQBasePlugin *GetPluginClass()
{
    static BetterSelectionPlugin plugin;
    return &plugin;
}
