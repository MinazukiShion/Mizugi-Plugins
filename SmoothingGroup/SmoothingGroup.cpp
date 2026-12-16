//---------------------------------------------------------------------------
//
//   SmoothingGroup for Metasequoia  v3.20
//
//     3ds Max style smoothing groups (per Autodesk official docs):
//       - 32 numbered buttons grid; click assigns selected faces to the group
//       - buttons highlight which groups the current selection belongs to
//       - Select By SG / Clear All / Auto Smooth + threshold
//       - crease-based normal preview (compatible with native smoothing)
//       - OBJ export with the chosen mode
//     Native selection: LMB single / Shift add / Ctrl remove, area selection,
//     RMB stays view-rotate (Metasequoia convention).
//     Legacy E1 XML is read for compatibility; new persistence is handled by SmoothingGroupIO (E2).
//
//---------------------------------------------------------------------------
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <algorithm>
#include "MQBasePlugin.h"
#include "MQWidget.h"
#include "MQ3DLib.h"
#include "MQSelectOperation.h"
#include "MizugiNativeSelection.h"

HINSTANCE g_hInstance;

#define SG_PRODUCT 0x53473031
#define SG_PLUGIN  0x7C49A2E1
#ifdef SG_AUTOTEST
// Distinct plugin ID so the test build can load next to the installed plugin.
#undef SG_PLUGIN
#define SG_PLUGIN 0x7C49A2F1
#endif
#define SG_UDATA_NAME "sgmask"
#define SG_EDGE_STATE_NAME "edge_state"
#define SG_AUTHOR_NORMALS_NAME "author_normals"
#define SG_E2_MASK_MARKER "sg_e2_mask_present"
#define SG_E2_EDGE_MARKER "sg_e2_edge_present"
#define SG_MAX_GROUP 32

#define SG_NORMAL_BUILTIN 0
#define SG_NORMAL_SG      1
#define SG_NORMAL_BOTH    2
#define SG_NORMAL_EXPLICIT 3

static void SGLog(const char *fmt, ...)
{
	FILE *fp = fopen("D:\\Mizuho\\sg_debug.log", "a");
	if (!fp) return;
	va_list ap;
	va_start(ap, fmt);
	vfprintf(fp, fmt, ap);
	va_end(ap);
	fputc('\n', fp);
	fclose(fp);
}

class SGWindow;

class SmoothingGroupPlugin : public MQCommandPlugin
{
public:
	SmoothingGroupPlugin();

	virtual void GetPlugInID(DWORD *Product, DWORD *ID);
	virtual const char *GetPlugInName(void);
	virtual const wchar_t *EnumString(void);
	virtual BOOL Initialize();
	virtual void Exit();
	virtual BOOL Activate(MQDocument doc, BOOL flag);
	virtual BOOL IsActivated(MQDocument) { return m_Active ? TRUE : FALSE; }

	virtual void OnNewDocument(MQDocument doc, const char *filename, NEW_DOCUMENT_PARAM& param);
	virtual void OnSaveDocument(MQDocument doc, const char *filename, SAVE_DOCUMENT_PARAM& param);
	virtual void OnEndDocument(MQDocument doc);
	virtual void OnObjectSelected(MQDocument doc);
	virtual void OnObjectModified(MQDocument doc);
	virtual int OnReceiveUserMessage(MQDocument doc, DWORD src_product, DWORD src_id, const char *description, void *message);
	virtual void OnUpdateObjectList(MQDocument doc);
	virtual BOOL OnUndo(MQDocument doc, int undo_state);
	virtual BOOL OnRedo(MQDocument doc, int redo_state);

	virtual BOOL OnLeftButtonDown(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state);
	virtual BOOL OnLeftButtonMove(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state);
	virtual BOOL OnLeftButtonUp(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state);
	virtual BOOL OnRightButtonDown(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state);
	virtual BOOL OnMouseMove(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state);
	virtual void OnDraw(MQDocument doc, MQScene scene, int width, int height);
	virtual BOOL OnMiddleButtonDown(MQDocument, MQScene, MOUSE_BUTTON_STATE&) { return FALSE; }
	virtual BOOL OnMiddleButtonMove(MQDocument, MQScene, MOUSE_BUTTON_STATE&) { return FALSE; }
	virtual BOOL OnMiddleButtonUp(MQDocument, MQScene, MOUSE_BUTTON_STATE&)   { return FALSE; }
	virtual BOOL OnRightButtonMove(MQDocument, MQScene, MOUSE_BUTTON_STATE&)  { return FALSE; }
	virtual BOOL OnRightButtonUp(MQDocument, MQScene, MOUSE_BUTTON_STATE&)    { return FALSE; }
	virtual BOOL OnMouseWheel(MQDocument, MQScene, MOUSE_BUTTON_STATE&)       { return FALSE; }
	virtual BOOL OnKeyDown(MQDocument, MQScene, int, MOUSE_BUTTON_STATE&)     { return FALSE; }
	virtual BOOL OnKeyUp(MQDocument, MQScene, int, MOUSE_BUTTON_STATE&)       { return FALSE; }

	int  EnsureUserData(MQDocument doc);
	bool FaceSelected(MQDocument doc, int oi, MQObject obj, int fi);
	void AssignGroup(MQDocument doc, int group, bool add);
	void ToggleAssignGroup(MQDocument doc, int group);
	void ClearGroup(MQDocument doc, bool selectedOnly);
	void SelectByGroup(MQDocument doc, int group);
	void AutoGroup(MQDocument doc, float angleDeg, bool selectedOnly);
	void Colorize(MQDocument doc, bool enable, const std::vector<char>* onlyObjs = nullptr, bool redraw = true);
	void CreasePreview(MQDocument doc, int mode, float angleDeg, const std::vector<char>* onlyObjs = nullptr, bool redraw = true);
	void SelectSharpEdges(MQDocument doc, bool byAngle, float angleDeg);
	void SetCreaseSelected(MQDocument doc, bool mark);
	void ClearEdgeOverride(MQDocument doc);
	void GroupByCrease(MQDocument doc);
	void ExportOBJ(MQDocument doc, int mode, float angleDeg);
	bool WriteOBJ(MQDocument doc, int mode, float angleDeg, const wchar_t *path);
	void RefreshGroupList();

	struct ColorObjectBackup {
		bool captured = false;
		UINT objectUid = 0;
		std::vector<UINT> faceUids;
		std::vector<int> offsets;
		std::vector<DWORD> colors;
	};
	void CaptureColorObject(MQDocument doc, int oi, MQObject obj);
	void ResetColorState();
	void MarkPreviewDirty(MQDocument doc, bool wholeScene);
	void FlushPreview(MQDocument doc);

	// The normal preview writes MQOBJECT_NORMAL_FIX into the document. Keep a
	// snapshot of the pre-preview per-corner state so leaving the preview
	// (deactivate / exit / "native normals") restores exactly what was there
	// before, including authored fixed normals.
	struct PreviewObjectNormals {
		int faceCount = 0;
		std::vector<unsigned char> flags;
		std::vector<MQPoint> normals;
	};
	void CapturePreviewObject(MQObject obj);
	void ClearFixedNormalsForObject(MQObject obj);
	bool RestorePreviewNormals(MQDocument doc, bool clearAllWhenNoSnapshot);
	std::map<UINT, PreviewObjectNormals> m_PreviewSnapshot;

	// Author-normal rotation policy: authored/custom FIX normals must travel with
	// a rigid geometry rotation. We keep a small vertex sample per authored
	// object; on OnObjectModified we fit the rigid rotation and rotate its FIX
	// normals. Derived preview normals are recomputed separately (FlushPreview).
	struct AuthorSnapshot {
		std::vector<int> vids;
		std::vector<MQPoint> vpos;
	};
	std::map<UINT, AuthorSnapshot> m_AuthorSnapshots;
	void EnsureAuthorSnapshots(MQDocument doc);
	void RotateAuthorNormalsOnModify(MQDocument doc);
	void RecoverAuthorMarkers(MQDocument doc);

#ifdef SG_AUTOTEST
	// Build-time test hook (never compiled into the release DLL): drives the
	// preview lifecycle so the probe can verify snapshot/restore without UI clicks.
	void AutoTestHook(MQDocument doc);
#endif

	int m_UserDataID;
	MQDocument m_UserDataDoc = NULL;
	float m_Angle;
	int m_WeightMode = 0; // 0=uniform, 1=angle, 2=area
	int m_PreviewMode = -1;  // -1 = 原生，其余见 SG_NORMAL_*
	bool m_ColorEnabled = false;
	bool m_Active = false;
	std::vector<char> m_ObjDirty;
	MQDocument m_Doc;
	MQDocument m_ColorStateDoc = NULL;
	std::vector<int> m_ColorMaterialModes;
	std::map<UINT, ColorObjectBackup> m_ColorObjects;
	MQDocument m_PreviewMaterialDoc = NULL;
	int m_PreviewMaterialIndex = -1;
	bool m_InternalEdit = false;
	bool m_PreviewDirty = false;
	bool m_AutoAdoptChecked = false;
	// True when the current preview was adopted automatically (not chosen by
	// the user). Such a preview must not overwrite authored normals if the
	// document content changes (e.g. importing a Locked/Max file into a doc
	// where SG preview was already active); user-clicked preview modes clear it.
	bool m_PreviewAutoAdopted = false;
	bool m_PreviewAllObjects = false;
	UINT m_PreviewObjectUID = 0;
	DWORD m_PreviewModifiedTick = 0;
	std::vector<UINT> m_KnownObjectUIDs;
	SGWindow *m_Window;

	int m_HoverObject, m_HoverFace;
	int m_DragObject, m_DragFace;
	int m_DragMode;  // 0=single/add 1=add 2=remove
	bool m_ListDirty = false;
	bool m_SelDirty = false;
	MQSelectOperation m_SelectOperation;
	int m_NativeMode = 0;
	int m_RouteObject = -1;
	int m_RouteFace = -1;
	bool m_BrushActive = false;
	MizugiNative::Options m_NativeOptions;

	struct BrushCacheEntry {
		int object;
		int face;
		MQPoint screen;
	};
	std::vector<BrushCacheEntry> m_BrushCache;
	bool m_BrushCacheValid = false;
	MQDocument m_BrushCacheDoc = NULL;
	MQScene m_BrushCacheScene = NULL;
	bool m_BrushCacheCurrentOnly = false;
	bool m_BrushCacheFrontOnly = false;
	int m_BrushCacheCurrent = -1;
	float m_BrushView[16] = {0};
	float m_BrushProj[16] = {0};
	DWORD m_BrushLastApply = 0;
	DWORD m_BrushGestureStart = 0;
	int m_BrushQueries = 0;
	int m_BrushBuilds = 0;
	int m_BrushChanged = 0;
	void ClearBrushCache();
	void ApplyBrush(MQDocument doc, MQScene scene, POINT pt, bool ctrl);

	bool HitFace(MQScene scene, POINT pt, int& outObj, int& outFace);
	bool HitNative(MQScene scene, POINT pt, int& outObj, int& outFace, int& outLine);
	int ApplyNativeFaces(MQDocument doc, const std::vector<MizugiNative::Face>& faces, bool ctrl, bool clear);
	void ToggleFace(MQDocument doc, int oi, int fi, int mode);
	void ApplyAreaSelection(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state);
};

//---------------------------------------------------------------------------
// helpers
//---------------------------------------------------------------------------
static void FaceNormal(MQObject obj, int fi, const std::vector<int>& vidx, float out[3])
{
	MQPoint p0 = obj->GetVertex(vidx[0]);
	MQPoint p1 = obj->GetVertex(vidx[1]);
	MQPoint p2 = obj->GetVertex(vidx[2]);
	float ux = p1.x - p0.x, uy = p1.y - p0.y, uz = p1.z - p0.z;
	float vx = p2.x - p0.x, vy = p2.y - p0.y, vz = p2.z - p0.z;
	// 水杉的法线约定与右手叉积相反（实测读回确认）
	out[0] = -(uy * vz - uz * vy);
	out[1] = -(uz * vx - ux * vz);
	out[2] = -(ux * vy - uy * vx);
	float len = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	if (len > 1e-12f) { out[0] /= len; out[1] /= len; out[2] /= len; }
}

static unsigned int GroupColor(int group)  // ARGB
{
	float h = fmodf((group - 1) * 47.0f, 360.0f) / 60.0f;
	float x = 1.0f - fabsf(fmodf(h, 2.0f) - 1.0f);
	float r = 0, g = 0, b = 0;
	if      (h < 1) { r = 1; g = x; }
	else if (h < 2) { r = x; g = 1; }
	else if (h < 3) { g = 1; b = x; }
	else if (h < 4) { g = x; b = 1; }
	else if (h < 5) { r = x; b = 1; }
	else            { r = 1; b = x; }
	unsigned int R = (unsigned int)(r * 255), G = (unsigned int)(g * 255), B = (unsigned int)(b * 255);
	return 0xFF000000 | (R << 16) | (G << 8) | B;
}

// per-object mesh analysis shared by preview/export
struct ObjInfo {
	std::vector< std::vector<int> > fverts;
	std::vector< std::vector<float> > fnorm;
	std::vector<unsigned int> fmask;
	bool hasSGData = false;
	std::map<unsigned long long, std::vector< std::pair<int,int> > > edgeFaces;
	std::map<unsigned long long, bool> edgeSharp;
	bool explicitEdges = false;
	std::vector<float> farea;
	std::vector<std::vector<float> > fangle;
};

static void AnalyzeObject(MQObject obj, int uid, ObjInfo& info, int edgeUid = -1)
{
	int nf = obj->GetFaceCount();
	info.fverts.resize(nf);
	info.fnorm.assign(nf, std::vector<float>(3, 0.f));
	info.fmask.assign(nf, 0u);
	info.farea.assign((size_t)nf, 0.0f);
	info.fangle.assign((size_t)nf, std::vector<float>());
	for (int fi = 0; fi < nf; fi++){
		int nv = obj->GetFacePointCount(fi);
		if (nv < 3){ info.fverts[fi].clear(); continue; }
		info.fverts[fi].resize(nv);
		obj->GetFacePointArray(fi, info.fverts[fi].data());
		FaceNormal(obj, fi, info.fverts[fi], info.fnorm[fi].data());
		// Area and corner-angle weights (for optional angle/area normal averaging).
		{
			int vc = obj->GetVertexCount();
			bool valid = true;
			for (int v : info.fverts[fi]) if (v < 0 || v >= vc){ valid = false; break; }
			if (!valid){ info.farea[fi] = 0.0f; info.fangle[fi].assign((size_t)nv, 1.0f); }
			else {
			float area = 0.0f;
			for (int k = 1; k + 1 < nv; k++){
				MQPoint p0 = obj->GetVertex(info.fverts[fi][0]);
				MQPoint pk = obj->GetVertex(info.fverts[fi][k]);
				MQPoint pk1 = obj->GetVertex(info.fverts[fi][k+1]);
				float ux = pk.x-p0.x, uy = pk.y-p0.y, uz = pk.z-p0.z;
				float vx = pk1.x-p0.x, vy = pk1.y-p0.y, vz = pk1.z-p0.z;
				float cx = uy*vz-uz*vy, cy = uz*vx-ux*vz, cz = ux*vy-uy*vx;
				area += 0.5f * sqrtf(cx*cx + cy*cy + cz*cz);
			}
			info.farea[fi] = area;
			info.fangle[fi].assign((size_t)nv, 1.0f);
			for (int i = 0; i < nv; i++){
				MQPoint pv = obj->GetVertex(info.fverts[fi][i]);
				MQPoint pa = obj->GetVertex(info.fverts[fi][(i+nv-1)%nv]);
				MQPoint pb = obj->GetVertex(info.fverts[fi][(i+1)%nv]);
				float ux = pa.x-pv.x, uy = pa.y-pv.y, uz = pa.z-pv.z;
				float vx = pb.x-pv.x, vy = pb.y-pv.y, vz = pb.z-pv.z;
				float lu = sqrtf(ux*ux+uy*uy+uz*uz), lv = sqrtf(vx*vx+vy*vy+vz*vz);
				float c = (lu > 1e-12f && lv > 1e-12f) ? (ux*vx+uy*vy+uz*vz)/(lu*lv) : 1.0f;
				if (c > 1.0f) c = 1.0f; if (c < -1.0f) c = -1.0f;
				float a = acosf(c);
				if (a < 1e-4f) a = 1e-4f;
				info.fangle[fi][i] = a;
			}
			}
		}
		if (uid > 0 && obj->GetFaceUserData(uid, fi, &info.fmask[fi])) info.hasSGData = true;
		for (int i = 0; i < nv; i++){
			int a = info.fverts[fi][i], b = info.fverts[fi][(i + 1) % nv];
			unsigned long long key = a < b ?
				((unsigned long long)a << 32 | (unsigned)b) :
				((unsigned long long)b << 32 | (unsigned)a);
			info.edgeFaces[key].push_back(std::make_pair(fi, i));
		}
	}
	if (edgeUid > 0){
		char enabled = 0;
		info.explicitEdges = obj->GetUserData(edgeUid, &enabled) && enabled;
	}
	if (info.explicitEdges){
		for (const auto &kv : info.edgeFaces){
			bool sharp = false;
			for (const auto &fc : kv.second)
				if (obj->GetFaceEdgeCrease(fc.first, fc.second) >= 0.5f){ sharp = true; break; }
			info.edgeSharp[kv.first] = sharp;
		}
	}
}

static unsigned long long EdgeKey(int a, int b)
{
	return a < b ? ((unsigned long long)a << 32 | (unsigned)b)
	             : ((unsigned long long)b << 32 | (unsigned)a);
}

static bool SharedEdgeKeyAtVertex(const ObjInfo& info, int f1, int f2, int vertex, unsigned long long &sharedKey)
{
	int nv = (int)info.fverts[f1].size();
	for (int i = 0; i < nv; i++){
		int a = info.fverts[f1][i], b = info.fverts[f1][(i + 1) % nv];
		if (a != vertex && b != vertex) continue;
		auto it = info.edgeFaces.find(EdgeKey(a, b));
		if (it == info.edgeFaces.end()) continue;
		for (const auto &fc : it->second)
			if (fc.first == f2){ sharedKey = it->first; return true; }
	}
	return false;
}

static bool SmoothPair(const ObjInfo& info, int f1, int f2, int vertex, int mode, float cosT)
{
	if (f1 == f2) return true;
	float d = info.fnorm[f1][0] * info.fnorm[f2][0]
	        + info.fnorm[f1][1] * info.fnorm[f2][1]
	        + info.fnorm[f1][2] * info.fnorm[f2][2];
	if (mode == SG_NORMAL_BUILTIN) return d >= cosT;
	unsigned long long key = 0;
	if (info.explicitEdges && SharedEdgeKeyAtVertex(info, f1, f2, vertex, key)){
		auto sharp = info.edgeSharp.find(key);
		// Explicit edge mode is a complete override: both forced-soft and
		// forced-hard states supersede the SG mask relationship.
		if (sharp != info.edgeSharp.end()) return !sharp->second;
	}
	if ((info.fmask[f1] & info.fmask[f2]) == 0) return false;
	return mode != SG_NORMAL_BOTH || d >= cosT;
}

static std::vector<MQPoint> ComputeCornerNormals(const ObjInfo& info, int mode, float cosT, int weightMode = 0)
{
	int nf = (int)info.fverts.size();
	std::vector<int> offsets(nf + 1, 0);
	std::map<int, std::vector<int> > vertFaces;
	for (int fi = 0; fi < nf; fi++){
		offsets[fi + 1] = offsets[fi] + (int)info.fverts[fi].size();
		for (int v : info.fverts[fi]) vertFaces[v].push_back(fi);
	}

	std::vector<MQPoint> result(offsets[nf]);
	std::vector<int> visited(nf, 0), stack;
	int visitToken = 0;
	for (int fi = 0; fi < nf; fi++){
		int nvf = (int)info.fverts[fi].size();
		for (int i = 0; i < nvf; i++){
			int vertex = info.fverts[fi][i];
			const auto &candidates = vertFaces[vertex];
			float acc[3] = {0, 0, 0};
			stack.clear();
			stack.push_back(fi);
			visited[fi] = ++visitToken;
			while (!stack.empty()){
				int f = stack.back(); stack.pop_back();
				float w = 1.0f;
				if (weightMode == 1 || weightMode == 2){
					int ci = 0, fnv = (int)info.fverts[f].size();
					for (; ci < fnv; ++ci) if (info.fverts[f][ci] == vertex) break;
					if (ci < fnv){
						if (weightMode == 1 && ci < (int)info.fangle[f].size()) w = info.fangle[f][ci];
						else if (weightMode == 2 && f < (int)info.farea.size()) w = info.farea[f];
					}
					if (w < 1e-6f) w = 1e-6f;
				}
				acc[0] += w * info.fnorm[f][0];
				acc[1] += w * info.fnorm[f][1];
				acc[2] += w * info.fnorm[f][2];
				for (int f2 : candidates){
					if (visited[f2] == visitToken) continue;
					unsigned long long sharedKey = 0;
					if (!SharedEdgeKeyAtVertex(info, f, f2, vertex, sharedKey)) continue;
					if (!SmoothPair(info, f, f2, vertex, mode, cosT)) continue;
					visited[f2] = visitToken;
					stack.push_back(f2);
				}
			}
			float len = sqrtf(acc[0]*acc[0] + acc[1]*acc[1] + acc[2]*acc[2]);
			if (len > 1e-12f)
				result[offsets[fi] + i] = MQPoint(acc[0]/len, acc[1]/len, acc[2]/len);
			else
				result[offsets[fi] + i] = MQPoint(info.fnorm[fi][0], info.fnorm[fi][1], info.fnorm[fi][2]);
		}
	}
	return result;
}

// Standard OBJ has one smoothing-group label per face. Encode connected
// smooth components from the effective edge relation; keep original masks
// separately in mq_sg_mask because overlapping masks are not representable
// losslessly by OBJ's single integer label.
static std::vector<int> BuildOBJFaceSmoothing(const ObjInfo &info, int mode, float cosT)
{
	const int nf = (int)info.fverts.size();
	std::vector<int> parent(nf), rank(nf, 0), result(nf, 0);
	for (int i = 0; i < nf; ++i) parent[i] = i;
	auto root = [&](int x) { while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; } return x; };
	for (const auto &kv : info.edgeFaces){
		const auto &inc = kv.second;
		for (size_t i = 0; i < inc.size(); ++i) for (size_t j = i + 1; j < inc.size(); ++j){
			int a = inc[i].first, b = inc[j].first;
			if (a == b || info.fverts[a].empty() || info.fverts[b].empty()) continue;
			int vertex = info.fverts[a][inc[i].second];
			if (!SmoothPair(info, a, b, vertex, mode, cosT)) continue;
			int ra = root(a), rb = root(b); if (ra == rb) continue;
			if (rank[ra] < rank[rb]) std::swap(ra, rb); parent[rb] = ra; if (rank[ra] == rank[rb]) rank[ra]++;
		}
	}
	std::map<int, int> componentSize;
	for (int i = 0; i < nf; ++i) if (!info.fverts[i].empty()) componentSize[root(i)]++;
	std::map<int, int> componentId; int nextId = 1;
	for (int i = 0; i < nf; ++i){
		if (info.fverts[i].empty()) continue;
		int r = root(i); if (componentSize[r] < 2) continue;
		auto it = componentId.find(r); if (it == componentId.end()) it = componentId.insert(std::make_pair(r, nextId++)).first;
		result[i] = it->second;
	}
	return result;
}

//---------------------------------------------------------------------------
// window
//---------------------------------------------------------------------------
class SGWindow : public MQWindow
{
public:
	SGWindow(int id, SmoothingGroupPlugin *plugin) : MQWindow(id)
	{
		m_Plugin = plugin;

		MQFrame *frame = CreateVerticalFrame(this);
		frame->SetOutSpace(0.2);

		CreateLabel(frame, L"平滑组（选中面后点组号指定）");
		CreateLabel(frame, L"原生选择");
		const wchar_t *nativeNames[8] = {L"通常", L"接合面", L"带状", L"连续边", L"扩展", L"路径", L"现物指定", L"刷选"};
		const wchar_t *nativeIcons[8] = {L"select_normal.svg", L"select_join.svg", L"select_belt.svg", L"select_edgeloop.svg", L"select_grow.svg", L"select_route.svg", L"select_curobj.svg", L"select_brush.svg"};
		for (int nativeRowIndex = 0; nativeRowIndex < 2; nativeRowIndex++){
			MQFrame *nativeRow = CreateHorizontalFrame(frame);
			nativeRow->SetUniformSize(true);
			for (int col = 0; col < 4; col++){
				int index = nativeRowIndex * 4 + col;
				m_NativeButtons[index] = CreateButton(nativeRow, nativeNames[index]);
				m_NativeButtons[index]->SetSystemSVGFile(nativeIcons[index]);
				m_NativeButtons[index]->SetImagePosition(MQButton::IMAGE_LEFT);
				m_NativeButtons[index]->AddClickEvent(this, &SGWindow::OnNativeMode);
				if (index == 0) m_NativeButtons[index]->SetDown(true);
			}
		}
		MQFrame *nativeChecks = CreateHorizontalFrame(frame);
		m_SameMaterial = CreateCheckBox(nativeChecks, L"同材质");
		m_SameMaterial->AddChangedEvent(this, &SGWindow::OnNativeOptions);
		m_AlongCrease = CreateCheckBox(nativeChecks, L"路径沿折痕");
		m_AlongCrease->AddChangedEvent(this, &SGWindow::OnNativeOptions);
		MQFrame *nativeValues = CreateHorizontalFrame(frame);
		CreateLabel(nativeValues, L"角度");
		m_JoinAngle = CreateSpinBox(nativeValues);
		m_JoinAngle->SetMin(0);
		m_JoinAngle->SetMax(90);
		m_JoinAngle->SetPosition(0);
		m_JoinAngle->AddChangedEvent(this, &SGWindow::OnNativeOptions);
		CreateLabel(nativeValues, L"刷选半径");
		m_BrushRadius = CreateSpinBox(nativeValues);
		m_BrushRadius->SetMin(4);
		m_BrushRadius->SetMax(128);
		m_BrushRadius->SetPosition(24);
		m_BrushRadius->AddChangedEvent(this, &SGWindow::OnNativeOptions);
		for (int row = 0; row < 4; row++){
			MQFrame *hf = CreateHorizontalFrame(frame);
			hf->SetUniformSize(true);
			for (int col = 0; col < 8; col++){
				int g = row * 8 + col + 1;
				wchar_t buf[8];
				swprintf(buf, 8, L"%d", g);
				m_BtnGroup[g - 1] = CreateButton(hf, buf);
				m_BtnGroup[g - 1]->AddClickEvent(this, &SGWindow::OnGroup);
			}
		}

		MQFrame *row1 = CreateHorizontalFrame(frame);
		m_BtnSelect   = CreateButton(row1, L"按组选择");
		m_BtnClearSel = CreateButton(row1, L"清除选中");
		m_BtnClearAll = CreateButton(row1, L"全部清除");

		MQFrame *row4 = CreateHorizontalFrame(frame);
		CreateLabel(row4, L"角度");
		m_AngleSpin = CreateSpinBox(row4);
		m_AngleSpin->SetMin(1);
		m_AngleSpin->SetMax(180);
		m_AngleSpin->SetPosition(45);
		m_AngleSpin->AddChangedEvent(this, &SGWindow::OnAngleChanged);
		m_BtnAuto = CreateButton(row4, L"自动分组");
		m_BtnAutoSel = CreateButton(row4, L"选区分组");

		MQFrame *row5 = CreateHorizontalFrame(frame);
		m_BtnColor   = CreateButton(row5, L"按组上色");
		m_BtnUncolor = CreateButton(row5, L"清除颜色");

		CreateLabel(frame, L"法线预览（折痕方式）");
		MQFrame *row6 = CreateHorizontalFrame(frame);
		m_BtnNrmBuiltin  = CreateButton(row6, L"自带法线");
		m_BtnNrmSG       = CreateButton(row6, L"平滑组");
		m_BtnNrmBoth     = CreateButton(row6, L"组合");
		m_BtnNrmExplicit = CreateButton(row6, L"显式");

		CreateLabel(frame, L"锐边工具");
		MQFrame *rowE = CreateHorizontalFrame(frame);
		m_BtnSharpSel    = CreateButton(rowE, L"选择锐边");
		m_BtnCreaseSet   = CreateButton(rowE, L"标记折痕");
		m_BtnCreaseClr   = CreateButton(rowE, L"清除折痕");
		m_BtnGroupCrease = CreateButton(rowE, L"按折痕分组");
		MQFrame *rowE2 = CreateHorizontalFrame(frame);
		m_BtnEdgeOverrideClr = CreateButton(rowE2, L"清除覆盖（恢复 SG）");

		MQFrame *row7 = CreateHorizontalFrame(frame);
		m_ExportMode = CreateComboBox(row7);
		m_ExportMode->AddItem(L"自带法线");
		m_ExportMode->AddItem(L"平滑组法线");
		m_ExportMode->AddItem(L"组合法线");
		m_ExportMode->SetCurrentIndex(SG_NORMAL_SG);
		m_BtnExport = CreateButton(row7, L"导出 OBJ");

		MQFrame *rowW = CreateHorizontalFrame(frame);
		CreateLabel(rowW, L"Weight");
		m_WeightModeCombo = CreateComboBox(rowW);
		m_WeightModeCombo->AddItem(L"Uniform");
		m_WeightModeCombo->AddItem(L"Angle");
		m_WeightModeCombo->AddItem(L"Area");
		m_WeightModeCombo->SetCurrentIndex(0);
		m_WeightModeCombo->AddChangedEvent(this, &SGWindow::OnWeightChanged);

		m_BtnSelect->AddClickEvent(this, &SGWindow::OnSelect);
		m_BtnClearSel->AddClickEvent(this, &SGWindow::OnClearSel);
		m_BtnClearAll->AddClickEvent(this, &SGWindow::OnClearAll);
		m_BtnAuto->AddClickEvent(this, &SGWindow::OnAuto);
		m_BtnAutoSel->AddClickEvent(this, &SGWindow::OnAutoSel);
		m_BtnColor->AddClickEvent(this, &SGWindow::OnColor);
		m_BtnUncolor->AddClickEvent(this, &SGWindow::OnUncolor);
		m_BtnNrmBuiltin->AddClickEvent(this, &SGWindow::OnNrmBuiltin);
		m_BtnNrmSG->AddClickEvent(this, &SGWindow::OnNrmSG);
		m_BtnNrmBoth->AddClickEvent(this, &SGWindow::OnNrmBoth);
		m_BtnNrmExplicit->AddClickEvent(this, &SGWindow::OnNrmExplicit);
		m_BtnExport->AddClickEvent(this, &SGWindow::OnExport);
		m_BtnSharpSel->AddClickEvent(this, &SGWindow::OnSharpSel);
		m_BtnCreaseSet->AddClickEvent(this, &SGWindow::OnCreaseSet);
		m_BtnCreaseClr->AddClickEvent(this, &SGWindow::OnCreaseClr);
		m_BtnGroupCrease->AddClickEvent(this, &SGWindow::OnGroupCrease);
		m_BtnEdgeOverrideClr->AddClickEvent(this, &SGWindow::OnEdgeOverrideClr);
	}

	SmoothingGroupPlugin *m_Plugin;
	MQButton *m_BtnGroup[SG_MAX_GROUP];
	int m_CurrentGroup = 1;
	MQSpinBox *m_AngleSpin;
	MQComboBox *m_ExportMode;
	MQComboBox *m_WeightModeCombo;
	MQButton *m_BtnSelect, *m_BtnClearSel, *m_BtnClearAll, *m_BtnAuto, *m_BtnAutoSel;
	MQButton *m_BtnColor, *m_BtnUncolor;
	MQButton *m_BtnNrmBuiltin, *m_BtnNrmSG, *m_BtnNrmBoth, *m_BtnNrmExplicit, *m_BtnExport;
	MQButton *m_BtnSharpSel, *m_BtnCreaseSet, *m_BtnCreaseClr, *m_BtnGroupCrease, *m_BtnEdgeOverrideClr;
	MQButton *m_NativeButtons[8];
	MQCheckBox *m_SameMaterial, *m_AlongCrease;
	MQSpinBox *m_JoinAngle, *m_BrushRadius;

	BOOL OnGroup(MQWidgetBase *s, MQDocument doc)
	{
		for (int g = 0; g < SG_MAX_GROUP; g++){
			if (m_BtnGroup[g] == s){
				SGLog("BTN group %d t=%u", g + 1, GetTickCount());
				m_CurrentGroup = g + 1;
				m_Plugin->ToggleAssignGroup(doc, g + 1);  // 再点一次=取消归入该组
				return TRUE;
			}
		}
		return TRUE;
	}
	BOOL OnAngleChanged(MQWidgetBase *s, MQDocument doc)
	{
		m_Plugin->m_Angle = (float)m_AngleSpin->GetPosition();
		return TRUE;
	}
	BOOL OnNativeMode(MQWidgetBase *s, MQDocument doc)
	{
		for (int i = 0; i < 8; i++){
			if (m_NativeButtons[i] == s){
				m_Plugin->m_NativeMode = i;
				m_Plugin->m_RouteObject = -1;
				m_Plugin->m_RouteFace = -1;
				m_Plugin->m_BrushActive = false;
				m_Plugin->ClearBrushCache();
				for (int j = 0; j < 8; j++) m_NativeButtons[j]->SetDown(i == j);
				return TRUE;
			}
		}
		return TRUE;
	}
	BOOL OnNativeOptions(MQWidgetBase *s, MQDocument doc)
	{
		m_Plugin->m_NativeOptions.sameMaterial = m_SameMaterial->GetChecked();
		m_Plugin->m_NativeOptions.alongCrease = m_AlongCrease->GetChecked();
		m_Plugin->m_NativeOptions.joinAngle = (float)m_JoinAngle->GetPosition();
		m_Plugin->m_NativeOptions.brushRadius = (float)m_BrushRadius->GetPosition();
		return TRUE;
	}
	BOOL OnSelect(MQWidgetBase *s, MQDocument doc)  { SGLog("BTN select t=%u", GetTickCount()); m_Plugin->SelectByGroup(doc, CurrentGroup()); return TRUE; }
	BOOL OnClearSel(MQWidgetBase *s, MQDocument doc){ m_Plugin->ClearGroup(doc, true);  return TRUE; }
	BOOL OnClearAll(MQWidgetBase *s, MQDocument doc){ m_Plugin->ClearGroup(doc, false); return TRUE; }
	BOOL OnAuto(MQWidgetBase *s, MQDocument doc)    { SGLog("BTN auto t=%u", GetTickCount()); m_Plugin->AutoGroup(doc, (float)m_AngleSpin->GetPosition(), false); return TRUE; }
	BOOL OnAutoSel(MQWidgetBase *s, MQDocument doc) { SGLog("BTN autosel t=%u", GetTickCount()); m_Plugin->AutoGroup(doc, (float)m_AngleSpin->GetPosition(), true); return TRUE; }
	BOOL OnColor(MQWidgetBase *s, MQDocument doc)   { SGLog("BTN color t=%u", GetTickCount()); m_Plugin->Colorize(doc, true);  return TRUE; }
	BOOL OnUncolor(MQWidgetBase *s, MQDocument doc) { m_Plugin->Colorize(doc, false); return TRUE; }
	BOOL OnNrmBuiltin(MQWidgetBase *s, MQDocument doc) { m_Plugin->m_PreviewMode = SG_NORMAL_BUILTIN; m_Plugin->m_PreviewAutoAdopted = false; m_Plugin->CreasePreview(doc, SG_NORMAL_BUILTIN, m_Plugin->m_Angle); return TRUE; }
	BOOL OnNrmSG(MQWidgetBase *s, MQDocument doc)      { m_Plugin->m_PreviewMode = SG_NORMAL_SG; m_Plugin->m_PreviewAutoAdopted = false; m_Plugin->CreasePreview(doc, SG_NORMAL_SG, m_Plugin->m_Angle);      return TRUE; }
	BOOL OnNrmBoth(MQWidgetBase *s, MQDocument doc)    { m_Plugin->m_PreviewMode = SG_NORMAL_BOTH; m_Plugin->m_PreviewAutoAdopted = false; m_Plugin->CreasePreview(doc, SG_NORMAL_BOTH, m_Plugin->m_Angle);    return TRUE; }
	BOOL OnNrmExplicit(MQWidgetBase *s, MQDocument doc){ m_Plugin->m_PreviewMode = SG_NORMAL_EXPLICIT; m_Plugin->m_PreviewAutoAdopted = false; m_Plugin->CreasePreview(doc, SG_NORMAL_EXPLICIT, m_Plugin->m_Angle); return TRUE; }
	BOOL OnExport(MQWidgetBase *s, MQDocument doc)     { m_Plugin->ExportOBJ(doc, m_ExportMode->GetCurrentIndex(), m_Plugin->m_Angle); return TRUE; }
	BOOL OnWeightChanged(MQWidgetBase *s, MQDocument doc){
		m_Plugin->m_WeightMode = m_WeightModeCombo->GetCurrentIndex();
		if (m_Plugin->m_PreviewMode > SG_NORMAL_BUILTIN){
			m_Plugin->m_PreviewAutoAdopted = false;
			m_Plugin->m_PreviewDirty = true;
			m_Plugin->m_PreviewAllObjects = true;
			m_Plugin->m_PreviewObjectUID = 0;
			m_Plugin->CreasePreview(doc, m_Plugin->m_PreviewMode, m_Plugin->m_Angle);
		}
		return TRUE;
	}
	BOOL OnSharpSel(MQWidgetBase *s, MQDocument doc)   { m_Plugin->SelectSharpEdges(doc, false, m_Plugin->m_Angle); return TRUE; }
	BOOL OnCreaseSet(MQWidgetBase *s, MQDocument doc)  { m_Plugin->SetCreaseSelected(doc, true); return TRUE; }
	BOOL OnCreaseClr(MQWidgetBase *s, MQDocument doc)  { m_Plugin->SetCreaseSelected(doc, false); return TRUE; }
	BOOL OnGroupCrease(MQWidgetBase *s, MQDocument doc){ m_Plugin->GroupByCrease(doc); return TRUE; }
	BOOL OnEdgeOverrideClr(MQWidgetBase *s, MQDocument doc){ m_Plugin->ClearEdgeOverride(doc); return TRUE; }

	int CurrentGroup()
	{
		return m_CurrentGroup;
	}
};

//---------------------------------------------------------------------------
SmoothingGroupPlugin::SmoothingGroupPlugin()
{
	m_UserDataID = -1;
	m_Angle = 45.0f;
	m_WeightMode = 0;
	// Automation/hand-test override: SG_WEIGHT_MODE=uniform|angle|area.
	if (const char *wm = std::getenv("SG_WEIGHT_MODE")){
		if (std::strcmp(wm, "angle") == 0) m_WeightMode = 1;
		else if (std::strcmp(wm, "area") == 0) m_WeightMode = 2;
	}
	m_Window = NULL;
	m_HoverObject = m_HoverFace = -1;
	m_DragObject = m_DragFace = -1;
	m_DragMode = 0;
	m_Doc = NULL;
}

void SmoothingGroupPlugin::GetPlugInID(DWORD *Product, DWORD *ID)
{
	*Product = SG_PRODUCT;
	*ID      = SG_PLUGIN;
}

const char *SmoothingGroupPlugin::GetPlugInName(void)
{
	return "Smoothing Group v3.20";
}

const wchar_t *SmoothingGroupPlugin::EnumString(void)
{
	return L"平滑组";
}

BOOL SmoothingGroupPlugin::Initialize()
{
	return TRUE;
}

void SmoothingGroupPlugin::Exit()
{
	m_Active = false;
	ClearBrushCache();
	// If a preview is still applied when the application exits, restore the
	// original normals so no preview state is left in the in-memory document.
	{
		bool previousInternalEdit = m_InternalEdit;
		m_InternalEdit = true;
		RestorePreviewNormals(m_Doc, false);
		m_InternalEdit = previousInternalEdit;
	}
	ResetColorState();
	delete m_Window;
	m_Window = NULL;
}

BOOL SmoothingGroupPlugin::Activate(MQDocument doc, BOOL flag)
{
	SGLog("Activate flag=%d t=%u", flag, GetTickCount());
	m_Active = flag ? true : false;
	m_RouteObject = -1;
	m_RouteFace = -1;
	m_BrushActive = false;
	ClearBrushCache();
	m_KnownObjectUIDs.clear();
	if (flag){
		m_PreviewDirty = false;
		m_PreviewAllObjects = false;
		m_PreviewObjectUID = 0;
		m_Doc = doc;
		EnsureUserData(doc);
		delete m_Window;
		SGLog("creating SGWindow...");
		m_Window = new SGWindow(MQWindow::GetSystemWidgetID(MQSystemWidget::OptionPanel), this);
		SGLog("SGWindow=%p", (void*)m_Window);
		m_Window->SetTitle(L"平滑组");
		POINT size = m_Window->GetJustSize();
		m_Window->SetWidth(size.x);
		m_Window->SetHeight(size.y);
		m_Window->SetVisible(true);
		ApplyLayoutToOptionPanel();
		SetStatusString(L"左键单选｜Shift追加｜Ctrl移除｜空白拖出矩形/套索｜右键旋转");
		RefreshGroupList();
		// Re-create the preview that was active before switching to another
		// tool. Deferred to OnDraw so the write does not belong to an undoable
		// event procedure.
		if (m_PreviewMode > SG_NORMAL_BUILTIN && doc != NULL){
			m_PreviewDirty = true;
			m_PreviewAllObjects = true;
			m_PreviewObjectUID = 0;
			RedrawAllScene();
		}
	}else{
		// Keeping the preview applied while other tools are active is the
		// point here: the SG look must survive Rotate. OnObjectModified and
		// OnDraw still arrive while this command is inactive, so the preview
		// is refreshed after the edit. It is restored only by the "native
		// normals" button, save, exit or a new document.
		m_SelectOperation.Clear();
		m_DragObject = m_DragFace = -1;
		// 宿主在停用时可能销毁 OptionPanel 子窗口，必须置空防野指针
		delete m_Window;
		m_Window = NULL;
		m_Doc = NULL;
	}
	return flag;
}

int SmoothingGroupPlugin::EnsureUserData(MQDocument doc)
{
	// 用户数据 ID 是文档作用域；每次操作先解析当前文档，避免跨文档复用。
	int found = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
	if (found > 0){
		m_UserDataID = found;
	}else if (m_UserDataDoc != doc || m_UserDataID <= 0){
		m_UserDataID = doc->CreateFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME, sizeof(unsigned int));
	}
	m_UserDataDoc = doc;
	return m_UserDataID;
}

bool SmoothingGroupPlugin::FaceSelected(MQDocument doc, int oi, MQObject obj, int fi)
{
	// 严格面级（Max 语义），不做顶点兜底溢出
	return doc->IsSelectFace(oi, fi) != 0;
}

void SmoothingGroupPlugin::RefreshGroupList()
{
	if (m_Window == NULL) return;
	MQDocument doc = m_Doc;
	if (doc == NULL) return;
	int uid = EnsureUserData(doc);
	if (uid <= 0) return;
	int counts[SG_MAX_GROUP] = {0};
	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL) continue;
		int nf = obj->GetFaceCount();
		for (int fi = 0; fi < nf; fi++){
			if (obj->GetFacePointCount(fi) == 0) continue;
			if (!FaceSelected(doc, oi, obj, fi)) continue;
			unsigned int mask = 0;
			obj->GetFaceUserData(uid, fi, &mask);
			for (int g = 0; g < SG_MAX_GROUP; g++)
				if (mask & (1u << g)) counts[g]++;
		}
	}
	for (int g = 0; g < SG_MAX_GROUP; g++){
		wchar_t buf[16];
		if (counts[g] > 0) swprintf(buf, 16, L"%d●", g + 1);
		else               swprintf(buf, 16, L"%d", g + 1);
		if (m_Window->m_BtnGroup[g]->GetText() != buf) m_Window->m_BtnGroup[g]->SetText(buf);
	}
}

void SmoothingGroupPlugin::OnObjectSelected(MQDocument doc)
{
	m_Doc = doc;
	m_SelDirty = true;  // 防抖：事件再多也只在下一帧刷新一次
}

void SmoothingGroupPlugin::MarkPreviewDirty(MQDocument doc, bool wholeScene)
{
	// The preview stays applied while other tools are used (e.g. the native
	// Rotate command), so edits must refresh it even when this plugin is not
	// the active command.
	if (doc == NULL || m_InternalEdit) return;
	m_Doc = doc;
	m_SelDirty = true;
	UINT objectUID = 0;
	if (!wholeScene){
		MQObject current = doc->GetObject(doc->GetCurrentObjectIndex());
		if (current != NULL) objectUID = current->GetUniqueID();
	}
	if (wholeScene || objectUID == 0 ||
		(m_PreviewDirty && !m_PreviewAllObjects && m_PreviewObjectUID != objectUID)){
		m_PreviewAllObjects = true;
		m_PreviewObjectUID = 0;
	}else if (!m_PreviewAllObjects){
		m_PreviewObjectUID = objectUID;
	}
	m_PreviewDirty = true;
	m_PreviewModifiedTick = GetTickCount();
	ClearBrushCache();
	// FlushPreview() runs from OnDraw and no longer has the old 60 ms gate, so
	// the first redraw after this edit always refreshes the preview.
}

static bool DocumentHasSGMasks(MQDocument doc);
static bool DocumentHasAuthorNormals(MQDocument doc);

// Per-object eligibility for auto-adopt: objects that carry real SG masks and
// are not marked as authored normals. Mixed documents (e.g. 5Cockpit2: masks
// + authored objects) adopt only the mask objects; authored ones stay intact.
static bool ObjectHasSGMaskData(MQObject obj, int uid)
{
	if (obj == NULL || uid <= 0) return false;
	int nf = obj->GetFaceCount();
	for (int fi = 0; fi < nf; ++fi){
		unsigned int mask = 0;
		if (obj->GetFaceUserData(uid, fi, &mask) && mask) return true;
	}
	return false;
}
static bool ObjectHasAuthorMarker(MQObject obj, int auid)
{
	if (obj == NULL || auid <= 0) return false;
	char enabled = 0;
	return obj->GetUserData(auid, &enabled) && enabled;
}
static bool ObjectHasFixedNormals(MQObject obj)
{
	if (obj == NULL) return false;
	int nf = obj->GetFaceCount();
	for (int fi = 0; fi < nf; ++fi){
		int nv = obj->GetFacePointCount(fi);
		for (int ci = 0; ci < nv; ++ci){
			BYTE flag = 0; MQPoint np(0,0,0);
			obj->GetFaceVertexNormal(fi, ci, flag, np);
			if (flag == MQOBJECT_NORMAL_FIX) return true;
		}
	}
	return false;
}
static void BuildAutoObjectFilter(MQDocument doc, std::vector<char> &filter, int &eligible, int &authored, int &nomask)
{
	filter.assign((size_t)doc->GetObjectCount(), 0);
	eligible = authored = nomask = 0;
	int fuid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
	int auid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME);
	for (int oi = 0; oi < doc->GetObjectCount(); ++oi){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || obj->GetFaceCount() <= 0) continue;
		bool hasMask = ObjectHasSGMaskData(obj, fuid);
		bool authoredObj = ObjectHasAuthorMarker(obj, auid);
		if (authoredObj){ ++authored; continue; }
		if (!hasMask){ ++nomask; continue; }
		filter[(size_t)oi] = 1;
		++eligible;
	}
}

void SmoothingGroupPlugin::FlushPreview(MQDocument doc)
{
	if (doc == NULL || !m_PreviewDirty || m_InternalEdit) return;
	// An auto-adopted preview belongs to the document content it was adopted
	// for. If the current content carries authored normals (e.g. a Locked /
	// Max-default file imported into a document where SG preview was already
	// active), do not overwrite them; the user can still press a preview mode.
	std::vector<char> autoObjs;
	std::vector<char> onlyObjs;
	const std::vector<char> *filter = NULL;
	if (m_PreviewAutoAdopted){
		int eligible = 0, authored = 0, nomask = 0;
		BuildAutoObjectFilter(doc, autoObjs, eligible, authored, nomask);
		if (eligible == 0){
			m_PreviewDirty = false;
			m_PreviewAllObjects = false;
			m_PreviewObjectUID = 0;
			SGLog("auto preview skipped: no eligible SG mask objects (authored=%d nomask=%d)", authored, nomask);
			return;
		}
		SGLog("auto preview per-object: eligible=%d authored=%d nomask=%d", eligible, authored, nomask);
		filter = &autoObjs;
	}
	if (!m_PreviewAllObjects && m_PreviewObjectUID != 0){
		onlyObjs.resize((size_t)doc->GetObjectCount(), 0);
		for (int oi = 0; oi < doc->GetObjectCount(); oi++){
			MQObject obj = doc->GetObject(oi);
			if (obj != NULL && obj->GetUniqueID() == m_PreviewObjectUID){
				onlyObjs[(size_t)oi] = 1;
				if (filter){ for (size_t k = 0; k < autoObjs.size(); ++k) if (!onlyObjs[k]) autoObjs[k] = 0; }
				else filter = &onlyObjs;
				break;
			}
		}
	}
	m_PreviewDirty = false;
	m_PreviewAllObjects = false;
	m_PreviewObjectUID = 0;
	bool redraw = false;
	if (m_ColorEnabled){
		Colorize(doc, true, filter, false);
		redraw = true;
	}
	if (m_PreviewMode > SG_NORMAL_BUILTIN){
		CreasePreview(doc, m_PreviewMode, m_Angle, filter, false);
		redraw = true;
	}
	if (redraw) RedrawAllScene();
}

//---------------------------------------------------------------------------
// Author/custom normal rotation policy (N_custom)
//   - Derived normals (SG preview / auto-adopt) are recomputed on edit/rotation
//     through FlushPreview -> CreasePreview.
//   - Authored normals (author_normals marker) are never overwritten by the
//     preview. If the user rotates the geometry (vertices rewritten by native
//     Rotate), MQ leaves MQOBJECT_NORMAL_FIX pointing in the old direction; we
//     fit the rigid rotation from a vertex sample and rotate the FIX normals,
//     so custom shading stays attached to the geometry. Non-rigid edits
//     (scale/vertex tweaks) are left alone; only the snapshot is refreshed.
//---------------------------------------------------------------------------
static bool Mat3Inverse(const double a[3][3], double inv[3][3])
{
	double det = a[0][0]*(a[1][1]*a[2][2]-a[1][2]*a[2][1])
	           - a[0][1]*(a[1][0]*a[2][2]-a[1][2]*a[2][0])
	           + a[0][2]*(a[1][0]*a[2][1]-a[1][1]*a[2][0]);
	if (fabs(det) < 1e-12) return false;
	double id = 1.0 / det;
	inv[0][0] = (a[1][1]*a[2][2]-a[1][2]*a[2][1])*id;
	inv[0][1] = (a[0][2]*a[2][1]-a[0][1]*a[2][2])*id;
	inv[0][2] = (a[0][1]*a[1][2]-a[0][2]*a[1][1])*id;
	inv[1][0] = (a[1][2]*a[2][0]-a[1][0]*a[2][2])*id;
	inv[1][1] = (a[0][0]*a[2][2]-a[0][2]*a[2][0])*id;
	inv[1][2] = (a[0][2]*a[1][0]-a[0][0]*a[1][2])*id;
	inv[2][0] = (a[1][0]*a[2][1]-a[1][1]*a[2][0])*id;
	inv[2][1] = (a[0][1]*a[2][0]-a[0][0]*a[2][1])*id;
	inv[2][2] = (a[0][0]*a[1][1]-a[0][1]*a[1][0])*id;
	return true;
}

void SmoothingGroupPlugin::EnsureAuthorSnapshots(MQDocument doc)
{
	if (doc == NULL) return;
	int auid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME);
	if (auid <= 0) return;
	for (int oi = 0; oi < doc->GetObjectCount(); ++oi){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !ObjectHasAuthorMarker(obj, auid)) continue;
		UINT uid = obj->GetUniqueID();
		if (m_AuthorSnapshots.find(uid) != m_AuthorSnapshots.end()) continue;
		int nv = obj->GetVertexCount();
		if (nv <= 0) continue;
		AuthorSnapshot snap;
		int step = nv > 256 ? (nv + 255) / 256 : 1;
		for (int v = 0; v < nv; v += step){ snap.vids.push_back(v); snap.vpos.push_back(obj->GetVertex(v)); }
		m_AuthorSnapshots[uid] = snap;
	}
}

void SmoothingGroupPlugin::RotateAuthorNormalsOnModify(MQDocument doc)
{
	if (doc == NULL || m_InternalEdit) return;
	EnsureAuthorSnapshots(doc);
	int auid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME);
	if (auid <= 0) return;
	for (auto &kv : m_AuthorSnapshots){
		MQObject obj = doc->GetObjectFromUniqueID((int)kv.first);
		if (obj == NULL) continue;
		if (!ObjectHasAuthorMarker(obj, auid)) continue;
		AuthorSnapshot &snap = kv.second;
		size_t n = snap.vids.size();
		int nv = obj->GetVertexCount();
		if (n < 4 || n > (size_t)nv){ // topology changed: recapture, do nothing
			snap.vids.clear(); snap.vpos.clear();
			int step = nv > 256 ? (nv + 255) / 256 : 1;
			for (int v = 0; v < nv; v += step){ snap.vids.push_back(v); snap.vpos.push_back(obj->GetVertex(v)); }
			continue;
		}
		std::vector<MQPoint> cur(n);
		for (size_t i = 0; i < n; ++i) cur[i] = obj->GetVertex(snap.vids[i]);
		// Centroids.
		double c0[3] = {0,0,0}, c1[3] = {0,0,0};
		for (size_t i = 0; i < n; ++i){
			c0[0] += snap.vpos[i].x; c0[1] += snap.vpos[i].y; c0[2] += snap.vpos[i].z;
			c1[0] += cur[i].x; c1[1] += cur[i].y; c1[2] += cur[i].z;
		}
		for (int k = 0; k < 3; ++k){ c0[k] /= (double)n; c1[k] /= (double)n; }
		// R ~= B * A^-1 with A=sum(o o^T), B=sum(n o^T).
		double A[3][3] = {{0}}, B[3][3] = {{0}};
		double oo[3][3] = {{0}}, nn[3][3] = {{0}};
		for (size_t i = 0; i < n; ++i){
			double o[3] = {snap.vpos[i].x-c0[0], snap.vpos[i].y-c0[1], snap.vpos[i].z-c0[2]};
			double q[3] = {cur[i].x-c1[0], cur[i].y-c1[1], cur[i].z-c1[2]};
			for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c){ A[r][c] += o[r]*o[c]; B[r][c] += q[r]*o[c]; }
		}
		double Ainv[3][3];
		if (!Mat3Inverse(A, Ainv)){ for (size_t i=0;i<n;++i) snap.vpos[i]=cur[i]; continue; }
		double R[3][3] = {{0}};
		for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) for (int k = 0; k < 3; ++k) R[r][c] += B[r][k]*Ainv[k][c];
		// Orthonormalize columns (Gram-Schmidt), force right-handed.
		double e0[3] = {R[0][0], R[1][0], R[2][0]};
		double l0 = sqrt(e0[0]*e0[0]+e0[1]*e0[1]+e0[2]*e0[2]); if (l0 < 1e-12){ for (size_t i=0;i<n;++i) snap.vpos[i]=cur[i]; continue; }
		for (int k=0;k<3;++k) e0[k]/=l0;
		double e1[3] = {R[0][1], R[1][1], R[2][1]};
		double d01 = e0[0]*e1[0]+e0[1]*e1[1]+e0[2]*e1[2];
		for (int k=0;k<3;++k) e1[k]-=d01*e0[k];
		double l1 = sqrt(e1[0]*e1[0]+e1[1]*e1[1]+e1[2]*e1[2]); if (l1 < 1e-12){ for (size_t i=0;i<n;++i) snap.vpos[i]=cur[i]; continue; }
		for (int k=0;k<3;++k) e1[k]/=l1;
		double e2[3] = {e0[1]*e1[2]-e0[2]*e1[1], e0[2]*e1[0]-e0[0]*e1[2], e0[0]*e1[1]-e0[1]*e1[0]};
		for (int r=0;r<3;++r){ R[r][0]=e0[r]; R[r][1]=e1[r]; R[r][2]=e2[r]; }
		// Rigid check: residual of the fitted transform; non-rigid edits are skipped.
		double maxErr = 0.0, diag = 0.0;
		double mn[3] = {1e30,1e30,1e30}, mx[3] = {-1e30,-1e30,-1e30};
		for (size_t i = 0; i < n; ++i){
			double o[3] = {snap.vpos[i].x-c0[0], snap.vpos[i].y-c0[1], snap.vpos[i].z-c0[2]};
			double p[3] = {c1[0]+R[0][0]*o[0]+R[0][1]*o[1]+R[0][2]*o[2],
			               c1[1]+R[1][0]*o[0]+R[1][1]*o[1]+R[1][2]*o[2],
			               c1[2]+R[2][0]*o[0]+R[2][1]*o[1]+R[2][2]*o[2]};
			double dx=p[0]-cur[i].x, dy=p[1]-cur[i].y, dz=p[2]-cur[i].z;
			double e=sqrt(dx*dx+dy*dy+dz*dz); if (e>maxErr) maxErr=e;
			for (int k=0;k<3;++k){ double v=snap.vpos[i].x; (void)v; }
			double ov[3]={snap.vpos[i].x,snap.vpos[i].y,snap.vpos[i].z};
			for (int k=0;k<3;++k){ if (ov[k]<mn[k]) mn[k]=ov[k]; if (ov[k]>mx[k]) mx[k]=ov[k]; }
		}
		diag = sqrt((mx[0]-mn[0])*(mx[0]-mn[0])+(mx[1]-mn[1])*(mx[1]-mn[1])+(mx[2]-mn[2])*(mx[2]-mn[2]));
		bool rigid = (maxErr <= 0.002*diag + 1e-4);
		bool identity = true;
		for (int r=0;r<3;++r) for (int c=0;c<3;++c){ double want=(r==c)?1.0:0.0; if (fabs(R[r][c]-want)>1e-4) identity=false; }
		for (size_t i = 0; i < n; ++i) snap.vpos[i] = cur[i];
		if (!rigid || identity) continue;
		int nf = obj->GetFaceCount(), rotated = 0;
		bool prevInternal = m_InternalEdit;
		m_InternalEdit = true;
		for (int fi = 0; fi < nf; ++fi){
			int nvf = obj->GetFacePointCount(fi);
			for (int ci = 0; ci < nvf; ++ci){
				BYTE flag = 0; MQPoint np(0,0,0);
				obj->GetFaceVertexNormal(fi, ci, flag, np);
				if (flag != MQOBJECT_NORMAL_FIX) continue;
				double x = R[0][0]*np.x + R[0][1]*np.y + R[0][2]*np.z;
				double y = R[1][0]*np.x + R[1][1]*np.y + R[1][2]*np.z;
				double z = R[2][0]*np.x + R[2][1]*np.y + R[2][2]*np.z;
				double len = sqrt(x*x+y*y+z*z);
				if (len < 1e-12) continue;
				obj->SetFaceVertexNormal(fi, ci, MQOBJECT_NORMAL_FIX, MQPoint((float)(x/len),(float)(y/len),(float)(z/len)));
				++rotated;
			}
		}
		if (rotated > 0){ obj->UpdateNormal(); SGLog("author normals rotated: object=%d rotated=%d residual=%.6g diag=%.4g", (int)obj->GetUniqueID(), rotated, maxErr, diag); }
		m_InternalEdit = prevInternal;
	}
}

void SmoothingGroupPlugin::OnObjectModified(MQDocument doc)
{
#ifdef SG_AUTOTEST
	SGLog("AUTOTEST OnObjectModified active=%d mode=%d", m_Active ? 1 : 0, m_PreviewMode);
#endif
	// Author/custom normals: rotate FIX with a rigid geometry rotation.
	if (doc != NULL && !m_InternalEdit) RotateAuthorNormalsOnModify(doc);
	// A transform can move child objects too, so refresh the whole preview.
	MarkPreviewDirty(doc, true);
}

void SmoothingGroupPlugin::OnUpdateObjectList(MQDocument doc)
{
	if (doc == NULL || m_InternalEdit) return;
	RecoverAuthorMarkers(doc);
	EnsureAuthorSnapshots(doc);
	std::vector<UINT> current;
	current.reserve((size_t)doc->GetObjectCount());
	for (int oi = 0; oi < doc->GetObjectCount(); oi++){
		MQObject obj = doc->GetObject(oi);
		current.push_back(obj != NULL ? obj->GetUniqueID() : 0);
	}
	bool structureChanged = current != m_KnownObjectUIDs;
	m_KnownObjectUIDs.swap(current);
	MarkPreviewDirty(doc, structureChanged);
}

BOOL SmoothingGroupPlugin::OnUndo(MQDocument doc, int)
{
#ifdef SG_AUTOTEST
	SGLog("AUTOTEST OnUndo active=%d", m_Active ? 1 : 0);
#endif
	MarkPreviewDirty(doc, true);
	return FALSE;
}

BOOL SmoothingGroupPlugin::OnRedo(MQDocument doc, int)
{
#ifdef SG_AUTOTEST
	SGLog("AUTOTEST OnRedo active=%d", m_Active ? 1 : 0);
#endif
	MarkPreviewDirty(doc, true);
	return FALSE;
}

//---------------------------------------------------------------------------
// operations
//---------------------------------------------------------------------------
void SmoothingGroupPlugin::AssignGroup(MQDocument doc, int group, bool add)
{
	DWORD t0 = GetTickCount();
	int uid = EnsureUserData(doc);
	if (uid <= 0) return;
	unsigned int bit = 1u << (group - 1);
	int n = 0;
	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		obj->AllocFaceUserData(uid);
		int nf = obj->GetFaceCount();
		for (int fi = 0; fi < nf; fi++){
			if (obj->GetFacePointCount(fi) == 0) continue;
			if (!FaceSelected(doc, oi, obj, fi)) continue;
			unsigned int mask = 0;
			if (add) obj->GetFaceUserData(uid, fi, &mask);
			mask |= bit;
			obj->SetFaceUserData(uid, fi, &mask);
			if (oi >= (int)m_ObjDirty.size()) m_ObjDirty.resize(oi + 1, 0);
			m_ObjDirty[oi] = 1;
			n++;
		}
	}
	SGLog("AssignGroup took %u ms", GetTickCount() - t0);
	wchar_t buf[128];
	swprintf(buf, 128, L"%d 个面归入组 %d", n, group);
	SetStatusString(buf);
	RefreshGroupList();
	if (m_ColorEnabled) Colorize(doc, true, &m_ObjDirty, false);
	if (m_PreviewMode > SG_NORMAL_BUILTIN) CreasePreview(doc, m_PreviewMode, m_Angle, &m_ObjDirty, false);
	m_ObjDirty.clear();
	RedrawAllScene();
}

void SmoothingGroupPlugin::ToggleAssignGroup(MQDocument doc, int group)
{
	// 若选中面已全部属于该组 -> 再点一次取消归入；否则归入
	int uid = EnsureUserData(doc);
	if (uid <= 0) return;
	unsigned int bit = 1u << (group - 1);
	bool allHave = true;
	bool anySel = false;
	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		int nf = obj->GetFaceCount();
		for (int fi = 0; fi < nf; fi++){
			if (obj->GetFacePointCount(fi) == 0) continue;
			if (!FaceSelected(doc, oi, obj, fi)) continue;
			anySel = true;
			unsigned int mask = 0;
			obj->GetFaceUserData(uid, fi, &mask);
			if (!(mask & bit)) { allHave = false; break; }
		}
	}
	if (!anySel){
		SetStatusString(L"未选中面");
		return;
	}
	if (allHave){
		for (int oi = 0; oi < numObj; oi++){
			MQObject obj = doc->GetObject(oi);
			if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
			obj->AllocFaceUserData(uid);
			int nf = obj->GetFaceCount();
			for (int fi = 0; fi < nf; fi++){
				if (obj->GetFacePointCount(fi) == 0) continue;
				if (!FaceSelected(doc, oi, obj, fi)) continue;
				unsigned int mask = 0;
				obj->GetFaceUserData(uid, fi, &mask);
				mask &= ~bit;
				obj->SetFaceUserData(uid, fi, &mask);
				if (oi >= (int)m_ObjDirty.size()) m_ObjDirty.resize(oi + 1, 0);
				m_ObjDirty[oi] = 1;
			}
		}
		wchar_t buf[64];
		swprintf(buf, 64, L"选中面已移出组 %d", group);
		SetStatusString(buf);
		RefreshGroupList();
		if (m_ColorEnabled) Colorize(doc, true, &m_ObjDirty, false);
		if (m_PreviewMode > SG_NORMAL_BUILTIN) CreasePreview(doc, m_PreviewMode, m_Angle, &m_ObjDirty, false);
		m_ObjDirty.clear();
		RedrawAllScene();
	}else{
		AssignGroup(doc, group, true);
	}
}

void SmoothingGroupPlugin::ClearGroup(MQDocument doc, bool selectedOnly)
{
	int uid = EnsureUserData(doc);
	if (uid <= 0) return;
	unsigned int zero = 0;
	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		obj->AllocFaceUserData(uid);
		int nf = obj->GetFaceCount();
		for (int fi = 0; fi < nf; fi++){
			if (obj->GetFacePointCount(fi) == 0) continue;
			if (selectedOnly && !FaceSelected(doc, oi, obj, fi)) continue;
			obj->SetFaceUserData(uid, fi, &zero);
			if (oi >= (int)m_ObjDirty.size()) m_ObjDirty.resize(oi + 1, 0);
			m_ObjDirty[oi] = 1;
		}
	}
	RefreshGroupList();
	if (m_ColorEnabled) Colorize(doc, true, &m_ObjDirty, false);
	if (m_PreviewMode > SG_NORMAL_BUILTIN) CreasePreview(doc, m_PreviewMode, m_Angle, &m_ObjDirty, false);
	m_ObjDirty.clear();
	RedrawAllScene();
}

void SmoothingGroupPlugin::SelectByGroup(MQDocument doc, int group)
{
	int uid = EnsureUserData(doc);
	if (uid <= 0) return;
	unsigned int bit = 1u << (group - 1);
	doc->ClearSelect(MQDOC_CLEARSELECT_FACE);
	int n = 0;
	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		int nf = obj->GetFaceCount();
		for (int fi = 0; fi < nf; fi++){
			if (obj->GetFacePointCount(fi) == 0) continue;
			unsigned int mask = 0;
			obj->GetFaceUserData(uid, fi, &mask);
			if (mask & bit){
				doc->AddSelectFace(oi, fi);
				n++;
			}
		}
	}
	wchar_t buf[128];
	swprintf(buf, 128, L"组 %d 共 %d 个面", group, n);
	SetStatusString(buf);
	RefreshGroupList();
	RedrawAllScene();
}

void SmoothingGroupPlugin::AutoGroup(MQDocument doc, float angleDeg, bool selectedOnly)
{
	DWORD t0 = GetTickCount();
	int uid = EnsureUserData(doc);
	if (uid <= 0) return;
	float cosT = cosf(angleDeg * 3.14159265f / 180.0f);
	int totalIslands = 0, maxGroupUsed = 0, overflowRegions = 0, candidateFaces = 0;

	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		obj->AllocFaceUserData(uid);
		ObjInfo info;
		AnalyzeObject(obj, uid, info);
		int nf = (int)info.fverts.size();
		if (nf == 0) continue;

		// 候选面集合：全对象或仅选中面
		std::vector<char> cand(nf, 0);
		int ncand = 0;
		for (int fi = 0; fi < nf; fi++){
			if (info.fverts[fi].empty()) continue;
			if (selectedOnly && !FaceSelected(doc, oi, obj, fi)) continue;
			cand[fi] = 1;
			ncand++;
		}
		if (ncand == 0) continue;
		candidateFaces += ncand;

		// 1) 洪泛成岛（只在候选面之间，按角度阈值合并）
		std::vector<int> faceIsland(nf, -1);
		std::vector< std::vector<int> > islands;
		for (int start = 0; start < nf; start++){
			if (!cand[start] || faceIsland[start] >= 0) continue;
			int id = (int)islands.size();
			islands.push_back(std::vector<int>());
			std::vector<int> stack(1, start);
			faceIsland[start] = id;
			while (!stack.empty()){
				int f = stack.back(); stack.pop_back();
				islands[id].push_back(f);
				int nv = (int)info.fverts[f].size();
				for (int i = 0; i < nv; i++){
					int a = info.fverts[f][i], b = info.fverts[f][(i + 1) % nv];
					for (auto &fc : info.edgeFaces[EdgeKey(a, b)]){
						int g = fc.first;
						if (!cand[g] || faceIsland[g] >= 0) continue;
						float d = info.fnorm[f][0] * info.fnorm[g][0] + info.fnorm[f][1] * info.fnorm[g][1] + info.fnorm[f][2] * info.fnorm[g][2];
						if (d >= cosT){
							faceIsland[g] = id;
							stack.push_back(g);
						}
					}
				}
			}
		}
		int ni = (int)islands.size();
		totalIslands += ni;

		// 2) 岛间冲突图（共边即冲突）+ 非候选邻面已有组作为禁用位
		std::vector< std::set<int> > conf(ni);
		std::vector<unsigned int> forbid(ni, 0);
		for (int f = 0; f < nf; f++){
			if (!cand[f]) continue;
			int nv = (int)info.fverts[f].size();
			for (int i = 0; i < nv; i++){
				int a = info.fverts[f][i], b = info.fverts[f][(i + 1) % nv];
				for (auto &fc : info.edgeFaces[EdgeKey(a, b)]){
					int g = fc.first;
					if (g == f || info.fverts[g].empty()) continue;
					if (cand[g]){
						int i1 = faceIsland[f], i2 = faceIsland[g];
						if (i1 != i2 && i1 >= 0 && i2 >= 0){
							conf[i1].insert(i2);
							conf[i2].insert(i1);
						}
					}else{
						// 选区模式：边界外的面保持原样，其已占用的组不能
						// 分配给相邻的岛，否则边界边会被意外平滑
						unsigned int m = 0;
						obj->GetFaceUserData(uid, g, &m);
						if (faceIsland[f] >= 0) forbid[faceIsland[f]] |= m;
					}
				}
			}
		}

		// 3) 贪心着色：大岛优先，分配编号最小且不与冲突岛/禁用位撞车的组
		std::vector<int> order(ni);
		for (int i = 0; i < ni; i++) order[i] = i;
		std::sort(order.begin(), order.end(), [&](int x, int y){
			return islands[x].size() > islands[y].size();
		});
		std::vector<int> assign(ni, -1); // 组序号 0..31；-1 = 未分配
		for (int oi2 = 0; oi2 < ni; oi2++){
			int id = order[oi2];
			unsigned int used = forbid[id];
			for (int other : conf[id])
				if (assign[other] >= 0) used |= 1u << assign[other];
			int g = 0;
			while (g < SG_MAX_GROUP && (used & (1u << g))) g++;
			if (g < SG_MAX_GROUP){
				assign[id] = g;
				if (g + 1 > maxGroupUsed) maxGroupUsed = g + 1;
			}else{
				overflowRegions++;
			}
		}

		// 4) 写回掩码（未分配的面写 0）
		for (int id = 0; id < ni; id++){
			unsigned int bit = assign[id] >= 0 ? (1u << assign[id]) : 0u;
			for (int f : islands[id])
				obj->SetFaceUserData(uid, f, &bit);
		}
	}
	wchar_t buf[192];
	if (selectedOnly){
		if (candidateFaces == 0)
			swprintf(buf, 192, L"选区自动分组：没有选中的面");
		else if (overflowRegions > 0)
			swprintf(buf, 192, L"选区自动分组完成：%d 个区域，占用 %d 组；%d 个区域超出 32 组上限，未分配", totalIslands, maxGroupUsed, overflowRegions);
		else
			swprintf(buf, 192, L"选区自动分组完成：%d 个区域，占用 %d 组", totalIslands, maxGroupUsed);
	}else{
		if (overflowRegions > 0)
			swprintf(buf, 192, L"自动分组完成：%d 个区域，占用 %d 组；%d 个区域超出 32 组上限，未分配", totalIslands, maxGroupUsed, overflowRegions);
		else
			swprintf(buf, 192, L"自动分组完成：%d 个区域，占用 %d 组", totalIslands, maxGroupUsed);
	}
	SetStatusString(buf);
	RefreshGroupList();
	Colorize(doc, true, nullptr, false);
	if (m_PreviewMode > SG_NORMAL_BUILTIN) CreasePreview(doc, m_PreviewMode, m_Angle, nullptr, false);
	SGLog("AutoGroup total took %u ms, selectedOnly=%d, faces=%d, islands=%d",
	      GetTickCount() - t0, selectedOnly ? 1 : 0, candidateFaces, totalIslands);
	RedrawAllScene();
}

void SmoothingGroupPlugin::ResetColorState()
{
	m_ColorStateDoc = NULL;
	m_ColorMaterialModes.clear();
	m_ColorObjects.clear();
	m_PreviewMaterialDoc = NULL;
	m_PreviewMaterialIndex = -1;
}

void SmoothingGroupPlugin::CaptureColorObject(MQDocument doc, int oi, MQObject obj)
{
	if (m_ColorStateDoc != doc){
		ResetColorState();
		m_ColorStateDoc = doc;
	}
	UINT objectUid = obj->GetUniqueID();
	if (objectUid == 0) return;
	ColorObjectBackup &backup = m_ColorObjects[objectUid];
	if (backup.captured) return;
	backup.objectUid = objectUid;
	int nf = obj->GetFaceCount();
	backup.faceUids.resize((size_t)nf, 0);
	backup.offsets.resize((size_t)nf + 1, 0);
	for (int fi = 0; fi < nf; fi++){
		backup.faceUids[(size_t)fi] = obj->GetFaceUniqueID(fi);
		int nv = obj->GetFacePointCount(fi);
		backup.offsets[(size_t)fi + 1] = backup.offsets[(size_t)fi] + nv;
		for (int i = 0; i < nv; i++)
			backup.colors.push_back(obj->GetFaceVertexColor(fi, i));
	}
	backup.captured = true;
}

void SmoothingGroupPlugin::Colorize(MQDocument doc, bool enable, const std::vector<char>* onlyObjs, bool redraw)
{
	DWORD t0 = GetTickCount();
	bool previousInternalEdit = m_InternalEdit;
	m_InternalEdit = true;
	m_ColorEnabled = enable;

	if (!enable){
		if (m_ColorStateDoc != doc){
			m_InternalEdit = previousInternalEdit;
			if (redraw) RedrawAllScene();
			return;
		}
		int restoredFaces = 0;
		int previewIndex = m_PreviewMaterialDoc == doc ? m_PreviewMaterialIndex : -1;
		for (auto &entry : m_ColorObjects){
			ColorObjectBackup &backup = entry.second;
			if (!backup.captured) continue;
			MQObject obj = doc->GetObjectFromUniqueID((int)backup.objectUid);
			if (obj == NULL) continue;
			obj->RemoveRenderFlag(MQOBJECT_RENDER_VERTEXCOLOR);
			int nf = obj->GetFaceCount();
			for (int fi = 0; fi < nf; fi++)
				if (previewIndex >= 0 && obj->GetFaceMaterial(fi) == previewIndex)
					obj->SetFaceMaterial(fi, -1);
			for (int originalFace = 0; originalFace + 1 < (int)backup.offsets.size(); originalFace++){
				if (originalFace >= (int)backup.faceUids.size()) break;
				int fi = obj->GetFaceIndexFromUniqueID(backup.faceUids[(size_t)originalFace]);
				if (fi < 0 || fi >= nf) continue;
				int begin = backup.offsets[(size_t)originalFace];
				int end = backup.offsets[(size_t)originalFace + 1];
				int nv = obj->GetFacePointCount(fi);
				if (nv != end - begin || end > (int)backup.colors.size()) continue;
				for (int i = 0; i < nv; i++)
					obj->SetFaceVertexColor(fi, i, backup.colors[(size_t)begin + i]);
				restoredFaces++;
			}
		}
		int numMat = doc->GetMaterialCount();
		for (int mi = 0; mi < numMat && mi < (int)m_ColorMaterialModes.size(); mi++){
			if (mi == previewIndex || m_ColorMaterialModes[mi] < 0) continue;
			MQMaterial mat = doc->GetMaterial(mi);
			if (mat) mat->SetVertexColor(m_ColorMaterialModes[mi]);
		}
		if (previewIndex >= 0 && doc->GetMaterial(previewIndex) != NULL)
			doc->DeleteMaterial(previewIndex);
		ResetColorState();
		m_InternalEdit = previousInternalEdit;
		SGLog("Colorize off took %u ms, restoredFaces=%d", GetTickCount() - t0, restoredFaces);
		if (redraw) RedrawAllScene();
		return;
	}

	if (m_ColorStateDoc != doc){
		ResetColorState();
		m_ColorStateDoc = doc;
	}
	int uid = EnsureUserData(doc);
	int numMat = doc->GetMaterialCount();
	if ((int)m_ColorMaterialModes.size() < numMat) m_ColorMaterialModes.resize(numMat, -1);
	for (int mi = 0; mi < numMat; mi++){
		if (m_PreviewMaterialDoc == doc && mi == m_PreviewMaterialIndex) continue;
		MQMaterial mat = doc->GetMaterial(mi);
		if (!mat) continue;
		if (m_ColorMaterialModes[mi] < 0) m_ColorMaterialModes[mi] = mat->GetVertexColor();
		if (mat->GetVertexColor() != MQMATERIAL_VERTEXCOLOR_DIFFUSE)
			mat->SetVertexColor(MQMATERIAL_VERTEXCOLOR_DIFFUSE);
	}

	int stalePreview = -1;
	if (m_PreviewMaterialDoc == doc && m_PreviewMaterialIndex >= 0 &&
	    doc->GetMaterial(m_PreviewMaterialIndex) == NULL){
		stalePreview = m_PreviewMaterialIndex;
		m_PreviewMaterialIndex = -1;
	}
	int coloredFaces = 0, previewFaces = 0;
	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		if (onlyObjs && (oi >= (int)onlyObjs->size() || !(*onlyObjs)[oi])) continue;
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		CaptureColorObject(doc, oi, obj);
		obj->AddRenderFlag(MQOBJECT_RENDER_VERTEXCOLOR);
		int nf = obj->GetFaceCount();
		for (int fi = 0; fi < nf; fi++){
			int nv = obj->GetFacePointCount(fi);
			if (nv == 0) continue;
			int faceMaterial = obj->GetFaceMaterial(fi);
			if (faceMaterial < 0 || faceMaterial == stalePreview){
				if (m_PreviewMaterialIndex < 0){
					MQMaterial preview = MQ_CreateMaterial();
					if (preview){
						preview->SetName("SG Preview (temporary)");
						preview->SetColor(MQColor(1.0f, 1.0f, 1.0f));
						preview->SetVertexColor(MQMATERIAL_VERTEXCOLOR_DIFFUSE);
						m_PreviewMaterialIndex = doc->AddMaterial(preview);
						if (m_PreviewMaterialIndex < 0) preview->DeleteThis();
					}
					if (m_PreviewMaterialIndex >= 0) m_PreviewMaterialDoc = doc;
					else SGLog("Colorize: failed to create preview material");
				}
				if (m_PreviewMaterialIndex >= 0){
					obj->SetFaceMaterial(fi, m_PreviewMaterialIndex);
					previewFaces++;
				}
			}
			unsigned int color = 0xFFFFFFFF;
			if (uid > 0){
				unsigned int mask = 0;
				obj->GetFaceUserData(uid, fi, &mask);
				if (mask){
					int g = 0;
					while (g < 31 && !(mask & (1u << g))) g++;
					color = GroupColor(g + 1);
				}
			}
			for (int i = 0; i < nv; i++)
				obj->SetFaceVertexColor(fi, i, color);
			coloredFaces++;
		}
	}
	SGLog("Colorize on took %u ms, faces=%d, previewFaces=%d, previewMat=%d",
	      GetTickCount() - t0, coloredFaces, previewFaces, m_PreviewMaterialIndex);
	m_InternalEdit = previousInternalEdit;
	if (redraw) RedrawAllScene();
}

//---------------------------------------------------------------------------
// crease preview (native-smoothing compatible)
//
// Preview normals are stored as MQOBJECT_NORMAL_FIX on the object itself, so
// they replace the native normals. A native Rotate (or any edit that rewrites
// vertices without recomputing fixed normals) therefore leaves them pointing
// the old way. Two rules keep this safe:
//   1. snapshot the per-corner state before the first preview overwrite and
//      restore it when the preview ends (deactivate / exit / native mode);
//   2. never leave a preview snapshot behind while another tool is active.
//---------------------------------------------------------------------------
void SmoothingGroupPlugin::CapturePreviewObject(MQObject obj)
{
	if (obj == NULL) return;
	UINT objectUID = obj->GetUniqueID();
	if (m_PreviewSnapshot.find(objectUID) != m_PreviewSnapshot.end()) return;
	PreviewObjectNormals snap;
	int nf = obj->GetFaceCount();
	snap.faceCount = nf;
	for (int fi = 0; fi < nf; ++fi){
		int n = obj->GetFacePointCount(fi);
		for (int ci = 0; ci < n; ++ci){
			BYTE flag = 0; MQPoint normal(0, 0, 0);
			obj->GetFaceVertexNormal(fi, ci, flag, normal);
			snap.flags.push_back((unsigned char)flag);
			snap.normals.push_back(normal);
		}
	}
	m_PreviewSnapshot[objectUID] = snap;
}

void SmoothingGroupPlugin::ClearFixedNormalsForObject(MQObject obj)
{
	if (obj == NULL) return;
	MQPoint zero(0, 0, 0);
	bool changed = false;
	int nf = obj->GetFaceCount();
	for (int fi = 0; fi < nf; ++fi){
		int n = obj->GetFacePointCount(fi);
		for (int ci = 0; ci < n; ++ci){
			BYTE flag = 0; MQPoint normal(0, 0, 0);
			obj->GetFaceVertexNormal(fi, ci, flag, normal);
			if (flag == MQOBJECT_NORMAL_FIX){
				obj->SetFaceVertexNormal(fi, ci, MQOBJECT_NORMAL_NONE, zero);
				changed = true;
			}
		}
	}
	if (changed) obj->UpdateNormal();
}

bool SmoothingGroupPlugin::RestorePreviewNormals(MQDocument doc, bool clearAllWhenNoSnapshot)
{
	if (doc == NULL){
		m_PreviewSnapshot.clear();
		return false;
	}
	bool changed = false;
	if (m_PreviewSnapshot.empty()){
		// No preview snapshot: "native normals" means clear fixed normals on
		// every object, including hidden and locked ones.
		if (clearAllWhenNoSnapshot){
			for (int oi = 0; oi < doc->GetObjectCount(); ++oi)
				ClearFixedNormalsForObject(doc->GetObject(oi));
			changed = true;
		}
		return changed;
	}
	MQPoint zero(0, 0, 0);
	for (std::map<UINT, PreviewObjectNormals>::iterator it = m_PreviewSnapshot.begin(); it != m_PreviewSnapshot.end(); ++it){
		MQObject obj = NULL;
		for (int oi = 0; oi < doc->GetObjectCount(); ++oi){
			MQObject candidate = doc->GetObject(oi);
			if (candidate != NULL && candidate->GetUniqueID() == it->first){ obj = candidate; break; }
		}
		if (obj == NULL) continue;
		const PreviewObjectNormals &snap = it->second;
		int nf = obj->GetFaceCount();
		size_t total = 0;
		for (int fi = 0; fi < nf; ++fi) total += (size_t)obj->GetFacePointCount(fi);
		if (nf != snap.faceCount || total != snap.flags.size()){
			// Topology changed while the preview was active: fall back to
			// auto normals rather than writing a mismatched snapshot.
			ClearFixedNormalsForObject(obj);
			continue;
		}
		size_t idx = 0;
		for (int fi = 0; fi < nf; ++fi){
			int n = obj->GetFacePointCount(fi);
			for (int ci = 0; ci < n; ++ci, ++idx){
				if (snap.flags[idx] == MQOBJECT_NORMAL_FIX)
					obj->SetFaceVertexNormal(fi, ci, MQOBJECT_NORMAL_FIX, snap.normals[idx]);
				else
					obj->SetFaceVertexNormal(fi, ci, MQOBJECT_NORMAL_NONE, zero);
			}
		}
		obj->UpdateNormal();
		changed = true;
	}
	m_PreviewSnapshot.clear();
	return changed;
}

void SmoothingGroupPlugin::CreasePreview(MQDocument doc, int mode, float angleDeg, const std::vector<char>* onlyObjs, bool redraw)
{
	// Auto-adopted preview only touches eligible objects (real masks, no author
	// marker); authored/maskless objects are left untouched. Explicit user
	// preview choices clear m_PreviewAutoAdopted and apply as requested.
	std::vector<char> autoObjs;
	if (m_PreviewAutoAdopted){
		int eligible = 0, authored = 0, nomask = 0;
		BuildAutoObjectFilter(doc, autoObjs, eligible, authored, nomask);
		if (eligible == 0){
			SGLog("auto preview skipped (CreasePreview): no eligible SG mask objects (authored=%d nomask=%d)", authored, nomask);
			return;
		}
		if (onlyObjs){
			for (size_t k = 0; k < autoObjs.size(); ++k) if (k >= onlyObjs->size() || !(*onlyObjs)[k]) autoObjs[k] = 0;
		}
		onlyObjs = &autoObjs;
	}
	DWORD t0 = GetTickCount();
	bool previousInternalEdit = m_InternalEdit;
	m_InternalEdit = true;
	int uid = EnsureUserData(doc);
	int numObj = doc->GetObjectCount();
	static const wchar_t *names[] = {L"自带法线（原生自动）", L"平滑组（显式折痕优先）", L"组合（显式折痕优先）", L"显式边（无数据用 SG）"};
	wchar_t buf[128];

	if (mode == SG_NORMAL_BUILTIN){
		// 原生自动法线：清除所有固定法线（含隐藏/锁定对象）。
		m_PreviewSnapshot.clear();
		for (int oi = 0; oi < numObj; ++oi)
			ClearFixedNormalsForObject(doc->GetObject(oi));
		SGLog("CreasePreview native took %u ms", GetTickCount() - t0);
		swprintf(buf, 128, L"法线预览：%s", names[mode]);
		SetStatusString(buf);
		m_InternalEdit = previousInternalEdit;
		if (redraw) RedrawAllScene();
		return;
	}

	float cosT = cosf(angleDeg * 3.14159265f / 180.0f);
	int edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
	for (int oi = 0; oi < numObj; oi++){
		if (onlyObjs && (oi >= (int)onlyObjs->size() || !(*onlyObjs)[oi])) continue;
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		// Snapshot the pre-preview normals before the first overwrite of this object.
		CapturePreviewObject(obj);
		ObjInfo info;
		AnalyzeObject(obj, uid, info, edgeUid);
		int nf = (int)info.fverts.size();
		if (nf == 0) continue;

		// SG/BOTH：写固定法线做组效果预览
		std::vector<MQPoint> cornerNormals = ComputeCornerNormals(info, mode, cosT, m_WeightMode);
		int normalIndex = 0;
		for (int fi = 0; fi < nf; fi++){
			int nvf = (int)info.fverts[fi].size();
			for (int i = 0; i < nvf; i++)
				obj->SetFaceVertexNormal(fi, i, MQOBJECT_NORMAL_FIX, cornerNormals[normalIndex++]);
		}
		obj->UpdateNormal();  // 通知渲染器法线已变（否则 GPU 缓存不更新）
	}
	SGLog("CreasePreview took %u ms", GetTickCount() - t0);
	swprintf(buf, 128, L"法线预览：%s", names[mode]);
	SetStatusString(buf);
	m_InternalEdit = previousInternalEdit;
	if (redraw) RedrawAllScene();
}

//---------------------------------------------------------------------------
// OBJ export (normals computed from mode, not written into the document)
//---------------------------------------------------------------------------
void SmoothingGroupPlugin::ExportOBJ(MQDocument doc, int mode, float angleDeg)
{
	wchar_t path[MAX_PATH] = {0};
	OPENFILENAMEW ofn = {0};
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = MQ_GetWindowHandle();
	ofn.lpstrFilter = L"OBJ (*.obj)\0*.obj\0\0";
	ofn.lpstrFile = path;
	ofn.nMaxFile = MAX_PATH;
	ofn.lpstrDefExt = L"obj";
	ofn.Flags = OFN_OVERWRITEPROMPT;
	if (!GetSaveFileNameW(&ofn)) return;
	if (WriteOBJ(doc, mode, angleDeg, path)){
		wchar_t buf[MAX_PATH + 32];
		swprintf(buf, MAX_PATH + 32, L"已导出：%s", path);
		SetStatusString(buf);
	}else SetStatusString(L"无法写入文件");
}

bool SmoothingGroupPlugin::WriteOBJ(MQDocument doc, int mode, float angleDeg, const wchar_t *path)
{
	float cosT = cosf(angleDeg * 3.14159265f / 180.0f);
	int uid = EnsureUserData(doc);
	int edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
	FILE *fp = _wfopen(path, L"w");
	if (!fp) return false;
	fprintf(fp, "# SmoothingGroup OBJ export (mode=%d)\n", mode);

	int vOffset = 1, vtOffset = 1, vnOffset = 1;
	for (int oi = 0; oi < doc->GetObjectCount(); oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible()) continue;
		int nv = obj->GetVertexCount();
		ObjInfo info;
		AnalyzeObject(obj, uid, info, edgeUid);
		int nf = (int)info.fverts.size();
		std::string name = MQEncoding::WideToUtf8(obj->GetNameW().c_str());
		fprintf(fp, "o %s\n", name.empty() ? "object" : name.c_str());
		for (int vi = 0; vi < nv; vi++){
			MQPoint p = obj->GetVertex(vi);
			fprintf(fp, "v %.6f %.6f %.6f\n", p.x, p.y, p.z);
		}

		int cornerCount = 0;
		for (int fi = 0; fi < nf; fi++) cornerCount += (int)info.fverts[fi].size();
		std::vector<MQCoordinate> cornerUV((size_t)cornerCount);
		int uvIndex = 0;
		for (int fi = 0; fi < nf; fi++)
			for (int ci = 0; ci < (int)info.fverts[fi].size(); ci++)
				obj->GetFaceCoordinate(fi, ci, cornerUV[uvIndex++]);
		for (size_t i = 0; i < cornerUV.size(); i++)
			fprintf(fp, "vt %.6f %.6f\n", cornerUV[i].u, cornerUV[i].v);

		std::vector<MQPoint> cornerNormals;
		if (mode == SG_NORMAL_BUILTIN){
			MQObjNormal nativeNormals(obj);
			cornerNormals.reserve((size_t)cornerCount);
			for (int fi = 0; fi < nf; ++fi)
				for (int ci = 0; ci < (int)info.fverts[fi].size(); ++ci)
					cornerNormals.push_back(nativeNormals.Get(fi, ci));
		}else cornerNormals = ComputeCornerNormals(info, mode, cosT, m_WeightMode);
		for (size_t i = 0; i < cornerNormals.size(); i++){
			const MQPoint &n = cornerNormals[i];
			fprintf(fp, "vn %.6f %.6f %.6f\n", n.x, n.y, n.z);
		}

		int vtCur = vtOffset, vnCur = vnOffset;
		std::vector<int> objSmoothing;
		if (mode != SG_NORMAL_BUILTIN) objSmoothing = BuildOBJFaceSmoothing(info, mode, cosT);
		for (int fi = 0; fi < nf; fi++){
			int nvf = (int)info.fverts[fi].size();
			if (nvf == 0) continue;
			const std::vector<int> &vidx = info.fverts[fi];
			unsigned int mask = info.fmask[fi];
			if (info.hasSGData) fprintf(fp, "# mq_sg_mask 0x%08X\n", mask);
			// BUILTIN exports the current MQ normals; omit s entirely rather than
			// contradicting those normals with an artificial `s off`.
			if (mode != SG_NORMAL_BUILTIN){
				if (objSmoothing[fi] > 0) fprintf(fp, "s %d\n", objSmoothing[fi]);
				else fprintf(fp, "s off\n");
			}
			if (info.explicitEdges){
				fprintf(fp, "# mq_edge_sharp");
				for (int i = 0; i < nvf; i++){
					auto sharp = info.edgeSharp.find(EdgeKey(vidx[i],vidx[(i+1)%nvf]));
					if (sharp != info.edgeSharp.end() && sharp->second) fprintf(fp, " %d", i);
				}
				fprintf(fp, "\n");
			}
			fprintf(fp, "f");
			for (int i = nvf - 1; i >= 0; i--)
				fprintf(fp, " %d/%d/%d", vidx[i] + vOffset, vtCur + i, vnCur + i);
			fprintf(fp, "\n");
			vtCur += nvf;
			vnCur += nvf;
		}
		vOffset += nv;
		vtOffset = vtCur;
		vnOffset = vnCur;
	}
	return fclose(fp) == 0;
}

//---------------------------------------------------------------------------
// 工具内选择
//---------------------------------------------------------------------------
bool SmoothingGroupPlugin::HitFace(MQScene scene, POINT pt, int& outObj, int& outFace)
{
	HIT_TEST_PARAM ht;
	ht.TestVertex = FALSE;
	ht.TestLine = FALSE;
	ht.TestFace = TRUE;
	if (!HitTest(scene, pt, ht)) return false;
	if (ht.FaceIndex < 0 || ht.ObjectIndex < 0) return false;
	outObj = ht.ObjectIndex;
	outFace = ht.FaceIndex;
	return true;
}

void SmoothingGroupPlugin::ToggleFace(MQDocument doc, int oi, int fi, int mode)
{
	bool sel = doc->IsSelectFace(oi, fi) != 0;
	if (mode == 1){
		if (!sel) doc->AddSelectFace(oi, fi);
	}else if (mode == 2){
		if (sel) doc->DeleteSelectFace(oi, fi);
	}else{
		if (!sel) doc->AddSelectFace(oi, fi);
	}
}

void SmoothingGroupPlugin::ApplyAreaSelection(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state)
{
	if (!state.Shift && !state.Ctrl) doc->ClearSelect(MQDOC_CLEARSELECT_FACE);
	if (!m_SelectOperation.IsValid()) return;
	EDIT_OPTION option;
	GetEditOption(option);
	int current = doc->GetCurrentObjectIndex();
	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		if (option.CurrentObjectOnly && oi != current) continue;
		int nf = obj->GetFaceCount();
		for (int fi = 0; fi < nf; fi++){
			int nv = obj->GetFacePointCount(fi);
			if (nv < 3) continue;
			std::vector<int> vertices(nv);
			obj->GetFacePointArray(fi, vertices.data());
			MQPoint center(0, 0, 0);
			for (int vi : vertices) center += obj->GetVertex(vi);
			center = center * (1.0f / nv);
			MQPoint screen = scene->Convert3DToScreen(center);
			if (screen == MQPoint(0, 0, 0) || !m_SelectOperation.IsInside(screen)) continue;
			if (state.Ctrl) doc->DeleteSelectFace(oi, fi);
			else doc->AddSelectFace(oi, fi);
		}
	}
}

bool SmoothingGroupPlugin::HitNative(MQScene scene, POINT pt, int& outObj, int& outFace, int& outLine)
{
	HIT_TEST_PARAM ht;
	ht.TestVertex = FALSE;
	ht.TestLine = TRUE;
	ht.TestFace = TRUE;
	if (!HitTest(scene, pt, ht) || ht.ObjectIndex < 0 || ht.FaceIndex < 0) return false;
	outObj = ht.ObjectIndex;
	outFace = ht.FaceIndex;
	outLine = ht.LineIndex;
	return true;
}

void SmoothingGroupPlugin::ClearBrushCache()
{
	m_BrushCacheValid = false;
	m_BrushCache.clear();
	m_BrushCacheDoc = NULL;
	m_BrushCacheScene = NULL;
	m_BrushCacheCurrent = -1;
}

void SmoothingGroupPlugin::ApplyBrush(MQDocument doc, MQScene scene, POINT pt, bool ctrl)
{
	EDIT_OPTION option;
	GetEditOption(option);
	bool currentOnly = option.CurrentObjectOnly != 0;
	bool frontOnly = m_NativeOptions.cullBackfaces;
	int current = doc->GetCurrentObjectIndex();
	float view[16], proj[16];
	scene->GetViewMatrix(view);
	scene->GetProjMatrix(proj);
	bool sameView = true;
	for (int i = 0; i < 16; i++){
		if (view[i] != m_BrushView[i] || proj[i] != m_BrushProj[i]){
			sameView = false;
			break;
		}
	}
	if (!m_BrushCacheValid || m_BrushCacheDoc != doc || m_BrushCacheScene != scene ||
	    m_BrushCacheCurrentOnly != currentOnly || m_BrushCacheFrontOnly != frontOnly ||
	    m_BrushCacheCurrent != current || !sameView){
		m_BrushCache.clear();
		int numObj = doc->GetObjectCount();
		for (int oi = 0; oi < numObj; oi++){
			MQObject obj = doc->GetObject(oi);
			if (!obj || !obj->GetVisible() || obj->GetLocking()) continue;
			if (currentOnly && oi != current) continue;
			int nf = obj->GetFaceCount();
			for (int fi = 0; fi < nf; fi++){
				if (obj->GetFacePointCount(fi) < 3) continue;
				if (frontOnly && !MizugiNative::FaceFront(scene, obj, fi)) continue;
				MQPoint screen = scene->Convert3DToScreen(MizugiNative::FaceCenter(obj, fi));
				if (screen == MQPoint(0, 0, 0) || screen.z <= 0) continue;
				m_BrushCache.push_back(BrushCacheEntry{oi, fi, screen});
			}
		}
		m_BrushCacheDoc = doc;
		m_BrushCacheScene = scene;
		m_BrushCacheCurrentOnly = currentOnly;
		m_BrushCacheFrontOnly = frontOnly;
		m_BrushCacheCurrent = current;
		for (int i = 0; i < 16; i++){
			m_BrushView[i] = view[i];
			m_BrushProj[i] = proj[i];
		}
		m_BrushCacheValid = true;
		m_BrushBuilds++;
	}

	std::vector<MizugiNative::Face> faces;
	float radius = m_NativeOptions.brushRadius;
	double radius2 = double(radius) * radius;
	for (const BrushCacheEntry &entry : m_BrushCache){
		double dx = entry.screen.x - pt.x;
		double dy = entry.screen.y - pt.y;
		if (dx * dx + dy * dy <= radius2)
			faces.push_back(MizugiNative::Face{entry.object, entry.face});
	}
	m_BrushChanged += ApplyNativeFaces(doc, faces, ctrl, false);
	m_BrushQueries++;
	m_BrushLastApply = GetTickCount();
}

int SmoothingGroupPlugin::ApplyNativeFaces(MQDocument doc, const std::vector<MizugiNative::Face>& faces, bool ctrl, bool clear)
{
	if (clear){
		doc->ClearSelect(MQDOC_CLEARSELECT_FACE);
		m_ListDirty = true;
	}
	int changed = 0;
	for (const MizugiNative::Face &face : faces){
		bool selected = doc->IsSelectFace(face.object, face.face) != 0;
		if (ctrl){
			if (!selected) continue;
			doc->DeleteSelectFace(face.object, face.face);
		}else{
			if (selected) continue;
			doc->AddSelectFace(face.object, face.face);
		}
		changed++;
	}
	if (changed > 0) m_ListDirty = true;
	return changed;
}

BOOL SmoothingGroupPlugin::OnLeftButtonDown(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state)
{
	m_SelectOperation.Clear();
	m_DragObject = m_DragFace = -1;
	m_DragMode = state.Shift ? 1 : (state.Ctrl ? 2 : 0);
	m_BrushActive = false;
	ClearBrushCache();
	m_BrushQueries = m_BrushBuilds = m_BrushChanged = 0;
	m_BrushGestureStart = m_BrushLastApply = GetTickCount();
	int oi, fi, line;
	if (HitNative(scene, state.MousePos, oi, fi, line)){
		bool shift = state.Shift != 0, ctrl = state.Ctrl != 0;
		switch (m_NativeMode){
		case 0:
			if (m_DragMode == 0) doc->ClearSelect(MQDOC_CLEARSELECT_FACE);
			m_DragObject = oi;
			m_DragFace = fi;
			ToggleFace(doc, oi, fi, m_DragMode);
			m_ListDirty = true;
			RedrawScene(scene);
			break;
		case 1:
			ApplyNativeFaces(doc, MizugiNative::JoinFaces(doc, oi, fi, m_NativeOptions), ctrl, !shift && !ctrl);
			break;
		case 2: {
			std::vector<MizugiNative::Face> faces;
			std::vector<MizugiNative::Edge> edges;
			MizugiNative::BeltStrip(doc, oi, fi, line, faces, edges);
			ApplyNativeFaces(doc, faces, ctrl, !shift && !ctrl);
			break;
		}
		case 3: {
			std::vector<MizugiNative::Face> faces;
			std::vector<MizugiNative::Edge> edges;
			MizugiNative::BeltStrip(doc, oi, fi, line, faces, edges);
			if (!shift && !ctrl) doc->ClearSelect(MQDOC_CLEARSELECT_LINE);
			for (const MizugiNative::Edge &edge : edges){
				if (ctrl) doc->DeleteSelectLine(edge.object, edge.face, edge.line);
				else doc->AddSelectLine(edge.object, edge.face, edge.line);
			}
			m_ListDirty = true;
			break;
		}
		case 4: {
			std::vector<MizugiNative::Face> faces;
			faces.push_back(MizugiNative::Face{oi, fi});
			std::vector<MizugiNative::Face> grow = MizugiNative::GrowFaces(doc, oi, fi, m_NativeOptions);
			faces.insert(faces.end(), grow.begin(), grow.end());
			ApplyNativeFaces(doc, faces, ctrl, false);
			break;
		}
		case 5:
			if (m_RouteObject != oi || m_RouteFace < 0){
				m_RouteObject = oi;
				m_RouteFace = fi;
				ApplyNativeFaces(doc, std::vector<MizugiNative::Face>(1, MizugiNative::Face{oi, fi}), ctrl, !shift && !ctrl);
				SetStatusString(L"路径起点已设置，点击终点；右键结束");
			}else{
				std::vector<MizugiNative::Face> path = MizugiNative::RouteFaces(doc, oi, m_RouteFace, fi, m_NativeOptions);
				if (path.empty()) SetStatusString(L"两个面之间没有符合限制的路径");
				else ApplyNativeFaces(doc, path, ctrl, false);
				m_RouteObject = -1;
				m_RouteFace = -1;
			}
			break;
		case 6:
			doc->SetCurrentObjectIndex(oi);
			if (!shift && !ctrl) doc->ClearSelect(MQDOC_CLEARSELECT_FACE);
			ToggleFace(doc, oi, fi, m_DragMode);
			m_ListDirty = true;
			break;
		case 7: {
			m_BrushActive = true;
			if (!shift && !ctrl) doc->ClearSelect(MQDOC_CLEARSELECT_FACE);
			ApplyBrush(doc, scene, state.MousePos, ctrl);
			RedrawScene(scene);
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
	else if (m_DragMode == 0){
		doc->ClearSelect(MQDOC_CLEARSELECT_FACE);
		m_ListDirty = true;
	}
	return TRUE;
}

BOOL SmoothingGroupPlugin::OnLeftButtonMove(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state)
{
	if (m_BrushActive){
		DWORD now = GetTickCount();
		if (now - m_BrushLastApply < 33) return TRUE;
		ApplyBrush(doc, scene, state.MousePos, state.Ctrl != 0);
		RedrawScene(scene);
		return TRUE;
	}
	if (m_SelectOperation.GetType() != MQSelectOperation::SELECT_NONE){
		m_SelectOperation.Move(state.MousePos);
		RedrawScene(scene);
		return TRUE;
	}
	if (m_DragObject < 0) return TRUE;
	int oi, fi;
	if (!HitFace(scene, state.MousePos, oi, fi)) return TRUE;
	if (oi == m_DragObject && fi == m_DragFace) return TRUE;
	m_DragObject = oi;
	m_DragFace = fi;
	ToggleFace(doc, oi, fi, m_DragMode);
	m_ListDirty = true;
	RedrawScene(scene);
	return TRUE;
}

BOOL SmoothingGroupPlugin::OnLeftButtonUp(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state)
{
	if (m_BrushActive){
		// 节流不能丢掉最后一段轨迹；释放时始终按最终坐标补算一次。
		ApplyBrush(doc, scene, state.MousePos, state.Ctrl != 0);
		m_BrushActive = false;
		SGLog("Brush gesture took %u ms, queries=%d, builds=%d, cacheFaces=%u, changed=%d",
		      GetTickCount() - m_BrushGestureStart, m_BrushQueries, m_BrushBuilds,
		      (unsigned int)m_BrushCache.size(), m_BrushChanged);
		ClearBrushCache();
		RedrawScene(scene);
	}
	if (m_SelectOperation.GetType() != MQSelectOperation::SELECT_NONE){
		ApplyAreaSelection(doc, scene, state);
		m_SelectOperation.Finish();
		m_ListDirty = true;
	}
	m_DragObject = m_DragFace = -1;
	if (m_ListDirty){
		m_ListDirty = false;
		m_SelDirty = true;
		RedrawAllScene();
	}
	return TRUE;
}

BOOL SmoothingGroupPlugin::OnRightButtonDown(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state)
{
	if (m_NativeMode == 5){
		m_RouteObject = -1;
		m_RouteFace = -1;
		SetStatusString(L"路径选择已结束");
		return TRUE;
	}
	return FALSE;
}

BOOL SmoothingGroupPlugin::OnMouseMove(MQDocument doc, MQScene scene, MOUSE_BUTTON_STATE& state)
{
	int oi, fi;
	bool hit = HitFace(scene, state.MousePos, oi, fi);
	int no = hit ? oi : -1, nf = hit ? fi : -1;
	if (no != m_HoverObject || nf != m_HoverFace){
		m_HoverObject = no;
		m_HoverFace = nf;
		RedrawScene(scene);
	}
	return FALSE;
}

static bool DocumentHasFixedNormals(MQDocument doc)
{
	if (doc == NULL) return false;
	for (int oi = 0; oi < doc->GetObjectCount(); ++oi){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || obj->GetFaceCount() <= 0) continue;
		if (obj->GetFacePointCount(0) <= 0) continue;
		BYTE flag = 0; MQPoint normal(0, 0, 0);
		obj->GetFaceVertexNormal(0, 0, flag, normal);
		if (flag == MQOBJECT_NORMAL_FIX) return true;
	}
	return false;
}

// A face-userdata UID can exist with every mask still zero (the plugin creates
// it as soon as it is activated), so auto-adopt must look for real mask data,
// not merely for the UID.
static bool DocumentHasSGMasks(MQDocument doc)
{
	if (doc == NULL) return false;
	int uid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
	if (uid <= 0) return false;
	for (int oi = 0; oi < doc->GetObjectCount(); ++oi){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL) continue;
		int nf = obj->GetFaceCount();
		for (int fi = 0; fi < nf; ++fi){
			unsigned int mask = 0;
			if (obj->GetFaceUserData(uid, fi, &mask) && mask) return true;
		}
	}
	return false;
}

// ImportFBX marks objects whose fixed normals are authored normals from the
// FBX file. Those must not be silently replaced by SG preview on open.
static bool DocumentHasAuthorNormals(MQDocument doc)
{
	if (doc == NULL) return false;
	int uid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME);
	if (uid <= 0) return false;
	for (int oi = 0; oi < doc->GetObjectCount(); ++oi){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL) continue;
		char enabled = 0;
		if (obj->GetUserData(uid, &enabled) && enabled) return true;
	}
	return false;
}

// Compare saved FIX normals with what the SG preview would compute. Used only
// to avoid silently replacing a saved normal set that does not correspond to
// the current masks. A tiny fraction (<=1% of FIX corners beyond 2 degrees) is
// tolerated for numeric/weighting differences.
static bool FixedNormalsMatchPreview(MQDocument doc, int mode, float angleDeg, int weightMode = 0)
{
	if (doc == NULL || mode <= SG_NORMAL_BUILTIN) return true;
	int uid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
	if (uid <= 0) return false;
	int edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
	int auid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME);
	float cosT = cosf(angleDeg * 3.14159265f / 180.0f);
	const float cos2 = cosf(2.0f * 3.14159265f / 180.0f);
	long long total = 0, bad = 0;
	for (int oi = 0; oi < doc->GetObjectCount(); ++oi){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || obj->GetFaceCount() <= 0) continue;
		if (ObjectHasAuthorMarker(obj, auid) || !ObjectHasSGMaskData(obj, uid)) continue;
		ObjInfo info;
		AnalyzeObject(obj, uid, info, edgeUid);
		std::vector<MQPoint> corners = ComputeCornerNormals(info, mode, cosT, weightMode);
		size_t idx = 0;
		int nf = (int)info.fverts.size();
		for (int fi = 0; fi < nf; ++fi){
			int nv = (int)info.fverts[fi].size();
			for (int ci = 0; ci < nv; ++ci){
				if (idx < corners.size()){
					BYTE flag = 0; MQPoint stored(0, 0, 0);
					obj->GetFaceVertexNormal(fi, ci, flag, stored);
					if (flag == MQOBJECT_NORMAL_FIX){
						++total;
						const MQPoint &c = corners[idx];
						if (c.x * stored.x + c.y * stored.y + c.z * stored.z < cos2) ++bad;
					}
				}
				++idx;
			}
		}
	}
	if (total == 0) return true; // nothing saved to overwrite
	return bad * 100 <= total;   // <=1% corners beyond 2 degrees
}


// Per-object version of the FIX-vs-preview check, used to recover the
// author_normals marker when MQ drops object userdata created during
// InsertDocument (import into an existing document). N-only FIX objects are
// clearly authored; mask objects whose saved FIX do not match the SG preview
// are treated as authored too, so auto-adopt/preview will not overwrite them.
static bool ObjectFixedMatchesPreview(MQObject obj, int uid, int edgeUid, int mode, float angleDeg, int weightMode)
{
	if (obj == NULL || mode <= SG_NORMAL_BUILTIN) return true;
	if (uid <= 0) return true;
	float cosT = cosf(angleDeg * 3.14159265f / 180.0f);
	const float cos2 = cosf(2.0f * 3.14159265f / 180.0f);
	ObjInfo info;
	AnalyzeObject(obj, uid, info, edgeUid);
	std::vector<MQPoint> corners = ComputeCornerNormals(info, mode, cosT, weightMode);
	size_t idx = 0; long long total = 0, bad = 0;
	int nf = (int)info.fverts.size();
	for (int fi = 0; fi < nf; ++fi){
		int nv = (int)info.fverts[fi].size();
		for (int ci = 0; ci < nv; ++ci){
			if (idx < corners.size()){
				BYTE flag = 0; MQPoint stored(0,0,0);
				obj->GetFaceVertexNormal(fi, ci, flag, stored);
				if (flag == MQOBJECT_NORMAL_FIX){
					++total;
					const MQPoint &c = corners[idx];
					if (c.x*stored.x + c.y*stored.y + c.z*stored.z < cos2) ++bad;
				}
			}
			++idx;
		}
	}
	if (total == 0) return true;
	return bad * 100 <= total;
}

void SmoothingGroupPlugin::RecoverAuthorMarkers(MQDocument doc)
{
	if (doc == NULL || m_InternalEdit) return;
	int fuid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
	int edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
	int auid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME);
	int recovered = 0;
	for (int oi = 0; oi < doc->GetObjectCount(); ++oi){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || obj->GetFaceCount() <= 0) continue;
		if (ObjectHasAuthorMarker(obj, auid)) continue;
		if (!ObjectHasFixedNormals(obj)) continue;
		bool hasMask = ObjectHasSGMaskData(obj, fuid);
		bool authored = false;
		if (!hasMask) authored = true; // N-only FIX normals are authored/custom
		else authored = !ObjectFixedMatchesPreview(obj, fuid, edgeUid, SG_NORMAL_SG, m_Angle, m_WeightMode);
		if (!authored) continue;
		if (auid <= 0){
			auid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME, 1);
			if (auid <= 0) break;
		}
		obj->AllocUserData(auid);
		char enabled = 1;
		obj->SetUserData(auid, &enabled);
		++recovered;
	}
	if (recovered > 0) SGLog("author markers recovered: %d", recovered);
}

#ifdef SG_AUTOTEST
void SmoothingGroupPlugin::AutoTestHook(MQDocument doc)
{
	const char *mode = std::getenv("SG_AUTOTEST");
	if (mode == NULL || doc == NULL || doc->GetObjectCount() <= 0) return;
	static int step = 0;
	if (step == 0){
		step = 1;
		SGLog("AUTOTEST begin mode=%s", mode);
		Activate(doc, TRUE);
		if (std::strcmp(mode, "native") == 0){
			m_PreviewMode = SG_NORMAL_BUILTIN;
			CreasePreview(doc, SG_NORMAL_BUILTIN, m_Angle, nullptr, true);
			SGLog("AUTOTEST native clear done");
			return;
		}
		if (std::strcmp(mode, "auto") == 0){
			// Leave m_PreviewMode at -1: OnDraw auto-adopts the preview from
			// the document's SG masks + fixed normals.
			SGLog("AUTOTEST auto: waiting for auto-adopt");
			return;
		}
		if (std::strcmp(mode, "userflow") == 0){
			m_PreviewMode = SG_NORMAL_BUILTIN;
			CreasePreview(doc, SG_NORMAL_BUILTIN, m_Angle, nullptr, false);
			SGLog("AUTOTEST userflow native cleared");
			m_PreviewMode = SG_NORMAL_SG;
			m_PreviewAutoAdopted = false;
			m_PreviewDirty = true;
			m_PreviewAllObjects = true;
			m_PreviewObjectUID = 0;
			RedrawAllScene();
			return;
		}
		m_PreviewMode = SG_NORMAL_SG;
		m_PreviewDirty = true;
		m_PreviewAllObjects = true;
		m_PreviewObjectUID = 0;
		RedrawAllScene();
		return;
	}
	if (step == 1 && !m_PreviewDirty && !m_PreviewSnapshot.empty()){
		SGLog("AUTOTEST preview applied, snapshot objects=%u", (unsigned)m_PreviewSnapshot.size());
		if (std::strcmp(mode, "persist") == 0){
			step = 2;
			SGLog("AUTOTEST persist: deactivate, preview must stay applied");
			Activate(doc, FALSE);
		}else if (std::strcmp(mode, "restore") == 0 || std::strcmp(mode, "reapply") == 0 || std::strcmp(mode, "userflow") == 0){
			step = 2;
			SGLog("AUTOTEST deactivate");
			Activate(doc, FALSE);
			if (std::strcmp(mode, "reapply") == 0){
				step = 3;
				SGLog("AUTOTEST reactivate");
				Activate(doc, TRUE);
			}
		}else if (std::strcmp(mode, "save") == 0){
			step = 3;
			SGLog("AUTOTEST save");
			SAVE_DOCUMENT_PARAM param;
			OnSaveDocument(doc, "autotest", param);
		}else if (std::strcmp(mode, "data") == 0){
			step = 2;
			int uid = EnsureUserData(doc);
			SGLog("AUTOTEST write face userdata uid=%d", uid);
			for (int oi = 0; oi < doc->GetObjectCount(); ++oi){
				MQObject obj = doc->GetObject(oi);
				if (obj == NULL) continue;
				obj->AllocFaceUserData(uid);
				for (int fi = 0; fi < obj->GetFaceCount(); ++fi){
					unsigned int mask = 1u;
					obj->SetFaceUserData(uid, fi, &mask);
				}
			}
			RedrawAllScene();
		}
		return;
	}
	if (step == 3 && !m_PreviewDirty && !m_PreviewSnapshot.empty()){
		step = 4;
		SGLog("AUTOTEST preview reapplied, snapshot objects=%u", (unsigned)m_PreviewSnapshot.size());
	}
}
#endif

void SmoothingGroupPlugin::OnDraw(MQDocument doc, MQScene scene, int width, int height)
{
#ifdef SG_AUTOTEST
	AutoTestHook(doc);
	{
		static int inactiveDraws = 0;
		if (!m_Active && inactiveDraws < 3){
			++inactiveDraws;
			SGLog("AUTOTEST OnDraw while inactive count=%d", inactiveDraws);
		}
	}
#endif
	// Auto-adopt: a document that has real SG mask data (and no authored
	// normals) gets the SG preview when it is opened, so rotating it keeps the
	// SG look instead of leaving stale fixed normals behind. When the file has no
	// fixed normals yet (e.g. an imported FBX from the Universal/MaxSG preset),
	// the preview is applied too: MQ auto normals ignore SG masks and ByEdge
	// creases and would otherwise show a smooth model.
	// The preview is NOT applied when:
	//  - there are no real masks (the plugin may have created an empty sgmask
	//    user-data slot on activation; that must not trigger a preview),
	//  - ImportFBX marked the fixed normals as authored data, or
	//  - the saved fixed normals do not match what the SG preview would compute
	//    (e.g. 轮子6.mqoz, whose FIX came from an older/author normal set):
	//    silently changing the saved appearance on open is worse than asking
	//    the user to press "平滑组".
	// Pressing "native normals" switches to auto normals; it is not re-adopted.
	// Marker recovery only until the first auto-adopt decision (or after a
	// content change in OnUpdateObjectList); avoids recomputing previews on
	// every draw once markers are established.
	if (!m_AutoAdoptChecked) RecoverAuthorMarkers(doc);
	EnsureAuthorSnapshots(doc);
	if (m_PreviewMode == -1 && !m_AutoAdoptChecked && doc != NULL && doc->GetObjectCount() > 0){
		m_AutoAdoptChecked = true;
		if (DocumentHasSGMasks(doc)){
			std::vector<char> autoObjs; int eligible = 0, authored = 0, nomask = 0;
			BuildAutoObjectFilter(doc, autoObjs, eligible, authored, nomask);
			if (eligible == 0){
				SGLog("auto-adopt skipped: no eligible mask objects (authored=%d nomask=%d)", authored, nomask);
			}else if (!DocumentHasFixedNormals(doc) || FixedNormalsMatchPreview(doc, SG_NORMAL_SG, m_Angle, m_WeightMode)){
				m_PreviewMode = SG_NORMAL_SG;
				m_PreviewAutoAdopted = true;
				m_PreviewDirty = true;
				m_PreviewAllObjects = true;
				m_PreviewObjectUID = 0;
				SGLog("auto-adopt SG preview per-object (eligible=%d authored=%d nomask=%d fixed=%d)", eligible, authored, nomask, DocumentHasFixedNormals(doc) ? 1 : 0);
			}else{
				SGLog("auto-adopt skipped: fixed normals differ from current SG preview");
			}
		}
	}
	FlushPreview(doc);
	if (m_SelDirty){
		m_SelDirty = false;
		RefreshGroupList();
	}
	if (m_SelectOperation.GetType() != MQSelectOperation::SELECT_NONE){
		m_SelectOperation.Draw(this, doc, scene);
	}
	if (m_HoverObject < 0 || m_HoverFace < 0) return;
	MQObject obj = doc->GetObject(m_HoverObject);
	if (obj == NULL) return;
	int nv = obj->GetFacePointCount(m_HoverFace);
	if (nv < 3) return;

	std::vector<int> vidx(nv);
	obj->GetFacePointArray(m_HoverFace, vidx.data());
	MQObject draw = CreateDrawingObject(doc, DRAW_OBJECT_LINE);
	if (draw == NULL) return;
	draw->SetColor(MQColor(1.0f, 0.85f, 0.0f));
	draw->SetColorValid(TRUE);
	for (int i = 0; i < nv; i++){
		int a = draw->AddVertex(obj->GetVertex(vidx[i]));
		int b = draw->AddVertex(obj->GetVertex(vidx[(i + 1) % nv]));
		int seg[2] = {a, b};
		draw->AddFace(2, seg);
	}
}


//---------------------------------------------------------------------------
// NordLicht workflow: explicit sharp-edge tools
//---------------------------------------------------------------------------
void SmoothingGroupPlugin::SelectSharpEdges(MQDocument doc, bool byAngle, float angleDeg)
{
	int uid = EnsureUserData(doc);
	float cosT = cosf(angleDeg * 3.14159265f / 180.0f);
	int edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
	doc->ClearSelect(MQDOC_CLEARSELECT_LINE);
	int n = 0, nCrease = 0, nSG = 0;
	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		// 与导出器一致：显式边状态存在时优先；否则使用平滑组掩码
		char edgeState = 0;
		bool explicitMode = (edgeUid > 0 && obj->GetUserData(edgeUid, &edgeState) && edgeState);
		bool sgMode = (uid > 0);
		ObjInfo info;
		AnalyzeObject(obj, uid, info, edgeUid);
		for (auto &kv : info.edgeFaces){
			auto &list = kv.second;
			bool sharp = false;
			bool creaseSharp = false, sgSharp = false;
			if (byAngle){
				// 角度启发式：仅用于发现候选锐边（非导出语义）
				if (list.size() == 2){
					float d = info.fnorm[list[0].first][0] * info.fnorm[list[1].first][0]
					        + info.fnorm[list[0].first][1] * info.fnorm[list[1].first][1]
					        + info.fnorm[list[0].first][2] * info.fnorm[list[1].first][2];
					sharp = (d < cosT);
				}
			}else if (list.size() >= 2){
				if (explicitMode){
					for (auto &fc : list)
						if (obj->GetFaceEdgeCrease(fc.first, fc.second) >= 0.5f){ creaseSharp = true; break; }
					sharp = creaseSharp;
					if (creaseSharp) nCrease++;
				}else if (sgMode){
					size_t cnt = list.size();
					for (size_t a = 0; a < cnt && !sgSharp; a++)
						for (size_t b = a + 1; b < cnt; b++)
							if ((info.fmask[list[a].first] & info.fmask[list[b].first]) == 0){ sgSharp = true; break; }
					sharp = sgSharp;
					if (sgSharp) nSG++;
				}
			}
			if (sharp){
				for (auto &fc : list){
					if (doc->AddSelectLine(oi, fc.first, fc.second)) n++;
				}
			}
		}
	}
	wchar_t buf[128];
	if (byAngle)
		swprintf(buf, 128, L"已选中 %d 条锐边（按角度 %.0f°）", n, angleDeg);
	else
		swprintf(buf, 128, L"已选中 %d 条锐边（显式 %d，SG %d；显式优先）", n, nCrease, nSG);
	SetStatusString(buf);
	RedrawAllScene();
}

void SmoothingGroupPlugin::SetCreaseSelected(MQDocument doc, bool mark)
{
	int n = 0, edgeUid = -1;
	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		int nf = obj->GetFaceCount();
		for (int fi = 0; fi < nf; fi++){
			int nv = obj->GetFacePointCount(fi);
			for (int i = 0; i < nv; i++){
				if (doc->IsSelectLine(oi, fi, i)){
					if (edgeUid <= 0) edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
					if (edgeUid <= 0) edgeUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME, 1);
					if (edgeUid > 0){
						obj->AllocUserData(edgeUid);
						char enabled = 1;
						obj->SetUserData(edgeUid, &enabled);
					}
					obj->SetFaceEdgeCrease(fi, i, mark ? 1.0f : 0.0f);
					n++;
				}
			}
		}
	}
	wchar_t buf[96];
	swprintf(buf, 96, L"%s %d 条折痕", mark ? L"已标记" : L"已清除", n);
	SetStatusString(buf);
	RedrawAllScene();
}

void SmoothingGroupPlugin::ClearEdgeOverride(MQDocument doc)
{
	int edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
	if (edgeUid <= 0){ SetStatusString(L"没有显式边覆盖"); return; }
	int count = 0;
	for (int oi = 0; oi < doc->GetObjectCount(); oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL) continue;
		char enabled = 0;
		if (obj->GetUserData(edgeUid, &enabled) && enabled){
			enabled = 0;
			obj->SetUserData(edgeUid, &enabled);
			// Drop the crease values too: otherwise re-enabling explicit edges
			// later would silently resurrect the old (imported) sharp edges.
			int nf = obj->GetFaceCount();
			for (int fi = 0; fi < nf; ++fi){
				int nv = obj->GetFacePointCount(fi);
				for (int ci = 0; ci < nv; ++ci) obj->SetFaceEdgeCrease(fi, ci, 0.0f);
			}
			if (oi >= (int)m_ObjDirty.size()) m_ObjDirty.resize(oi + 1, 0);
			m_ObjDirty[oi] = 1;
			count++;
		}
	}
	SetStatusString(count ? L"已清除显式边覆盖与折痕，恢复 SG" : L"没有显式边覆盖");
	if (m_PreviewMode > SG_NORMAL_BUILTIN) CreasePreview(doc, m_PreviewMode, m_Angle, &m_ObjDirty, false);
	m_ObjDirty.clear();
	RedrawAllScene();
}

void SmoothingGroupPlugin::GroupByCrease(MQDocument doc)
{
	// 折痕驱动的分组：显式、无间接平滑（NordLicht 方案）
	int uid = EnsureUserData(doc);
	if (uid <= 0) return;
	int totalGroups = 0, overflowRegions = 0;
	int numObj = doc->GetObjectCount();
	for (int oi = 0; oi < numObj; oi++){
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL || !obj->GetVisible() || obj->GetLocking()) continue;
		obj->AllocFaceUserData(uid);
		ObjInfo info;
		AnalyzeObject(obj, uid, info);
		int nf = (int)info.fverts.size();
		if (nf == 0) continue;

		// creased adjacency map: face -> neighboring faces (crease < 0.5 = connected)
		std::vector< std::vector<int> > adj(nf);
		for (auto &kv : info.edgeFaces){
			auto &list = kv.second;
			if (list.size() != 2) continue;
			int f1 = list[0].first, e1 = list[0].second;
			int f2 = list[1].first, e2 = list[1].second;
			float c1 = obj->GetFaceEdgeCrease(f1, e1);
			float c2 = obj->GetFaceEdgeCrease(f2, e2);
			if (c1 < 0.5f && c2 < 0.5f){
				adj[f1].push_back(f2);
				adj[f2].push_back(f1);
			}
		}

		std::vector<char> visited(nf, 0);
		int group = 0;
		for (int start = 0; start < nf; start++){
			if (visited[start] || info.fverts[start].empty()) continue;
			unsigned int bit = 0;
			if (group < SG_MAX_GROUP) bit = 1u << group++;
			else overflowRegions++;
			std::vector<int> stack(1, start);
			visited[start] = 1;
			while (!stack.empty()){
				int f = stack.back(); stack.pop_back();
				obj->SetFaceUserData(uid, f, &bit);
				for (int g : adj[f]){
					if (!visited[g] && !info.fverts[g].empty()){
						visited[g] = 1;
						stack.push_back(g);
					}
				}
			}
		}
		totalGroups += group;
	}
	wchar_t buf[160];
	if (overflowRegions > 0)
		swprintf(buf, 160, L"按折痕分组完成：共 %d 组；%d 个区域超出 32 组上限，未分配", totalGroups, overflowRegions);
	else
		swprintf(buf, 160, L"按折痕分组完成：共 %d 组", totalGroups);
	SetStatusString(buf);
	RefreshGroupList();
	if (m_ColorEnabled) Colorize(doc, true, nullptr, false);
	if (m_PreviewMode > SG_NORMAL_BUILTIN) CreasePreview(doc, m_PreviewMode, m_Angle, nullptr, false);
	RedrawAllScene();
}

void SmoothingGroupPlugin::OnSaveDocument(MQDocument doc, const char *filename, SAVE_DOCUMENT_PARAM& param)
{
	(void)doc; (void)filename; (void)param;
	// The SG preview normals are the object's current normals. They are saved
	// as-is; on the next open the preview is re-adopted and rebuilt from the
	// SG masks (see OnDraw), so the saved appearance keeps matching the groups.
}

//---------------------------------------------------------------------------
// Legacy E1 persistence reader. New writes are owned by SmoothingGroupIO (E2).
//---------------------------------------------------------------------------
void SmoothingGroupPlugin::OnNewDocument(MQDocument doc, const char *filename, NEW_DOCUMENT_PARAM& param)
{
	m_SelectOperation.Clear();
	m_DragObject = m_DragFace = -1;
	m_RouteObject = -1;
	m_RouteFace = -1;
	m_BrushActive = false;
	ClearBrushCache();
	ResetColorState();
	m_ColorEnabled = false;
	m_PreviewDirty = false;
	m_PreviewAllObjects = false;
	m_PreviewObjectUID = 0;
	m_KnownObjectUIDs.clear();
	m_PreviewMode = -1;          // a new document always starts with native normals
	m_AutoAdoptChecked = false;
	m_PreviewAutoAdopted = false;
	m_PreviewSnapshot.clear();
	m_AuthorSnapshots.clear();
	m_UserDataID = -1;
	m_UserDataDoc = NULL;
	int uid = EnsureUserData(doc);
	m_Doc = doc;
	if (param.elem == NULL) return;
	int numObj = doc->GetObjectCount();
	int edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
	if (edgeUid <= 0)
		edgeUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME, 1);
	int e2EdgeMarkerUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_E2_EDGE_MARKER);
	int e2MaskMarkerUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_E2_MASK_MARKER);
	if (edgeUid > 0){
		for (MQXmlElement child = param.elem->FirstChildElement("EdgeState");
		     child != NULL; child = param.elem->NextChildElement("EdgeState", child)){
			int oi = atoi(child->GetAttribute("obj").c_str());
			if (oi < 0 || oi >= numObj) continue;
			MQObject obj = doc->GetObject(oi);
			if (obj == NULL) continue;
			char e2Present = 0;
			if (e2EdgeMarkerUid > 0 && obj->GetUserData(e2EdgeMarkerUid, &e2Present) && e2Present) continue;
			obj->AllocUserData(edgeUid);
			char enabled = 1;
			obj->SetUserData(edgeUid, &enabled);
		}
	}
	if (uid <= 0) return;

	for (MQXmlElement child = param.elem->FirstChildElement("SG");
	     child != NULL; child = param.elem->NextChildElement("SG", child)){
		int oi = atoi(child->GetAttribute("obj").c_str());
		if (oi < 0 || oi >= numObj) continue;
		MQObject obj = doc->GetObject(oi);
		if (obj == NULL) continue;
		char e2Present = 0;
		if (e2MaskMarkerUid > 0 && obj->GetUserData(e2MaskMarkerUid, &e2Present) && e2Present) continue;
		std::string data = child->GetAttribute("data");
		int nf = obj->GetFaceCount();
		if (data.size() != (size_t)nf * 8){
			OutputDebugStringA("SmoothingGroup: legacy E1 SG size mismatch; existing masks preserved\n");
			continue;
		}
		std::vector<uint32_t> masks((size_t)nf, 0);
		bool valid = true;
		for (int fi = 0; fi < nf; fi++){
			std::string token = data.substr((size_t)fi * 8, 8);
			for (char c : token)
				if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) valid = false;
			if (valid) masks[(size_t)fi] = (uint32_t)strtoul(token.c_str(), NULL, 16);
		}
		if (!valid){
			OutputDebugStringA("SmoothingGroup: invalid legacy E1 SG hex; existing masks preserved\n");
			continue;
		}
		obj->AllocFaceUserData(uid);
		for (int fi = 0; fi < nf; fi++)
			if (obj->GetFacePointCount(fi) > 0) obj->SetFaceUserData(uid, fi, &masks[(size_t)fi]);
	}
}

void SmoothingGroupPlugin::OnEndDocument(MQDocument doc)
{
	m_SelectOperation.Clear();
	m_DragObject = m_DragFace = -1;
	m_RouteObject = -1;
	m_RouteFace = -1;
	m_BrushActive = false;
	ClearBrushCache();
	if (m_ColorStateDoc == doc || m_PreviewMaterialDoc == doc){
		ResetColorState();
		m_ColorEnabled = false;
	}
	m_UserDataID = -1;
	m_UserDataDoc = NULL;
	m_PreviewDirty = false;
	m_AutoAdoptChecked = false;
	m_PreviewAllObjects = false;
	m_PreviewObjectUID = 0;
	m_KnownObjectUIDs.clear();
	m_PreviewMode = -1;
	m_PreviewAutoAdopted = false;
	m_PreviewSnapshot.clear();
	m_AuthorSnapshots.clear();
}

int SmoothingGroupPlugin::OnReceiveUserMessage(MQDocument doc, DWORD, DWORD, const char *description, void *)
{
	if (doc == NULL || description == NULL) return 0;
	// Automation hooks for the author-normal rotation policy (no effect unless a
	// plugin explicitly sends these messages).
	if (std::strcmp(description, "sg_author_snapshot") == 0){
		EnsureAuthorSnapshots(doc);
		SGLog("selftest author snapshot: %d objects", (int)m_AuthorSnapshots.size());
		return 1;
	}
	if (std::strcmp(description, "sg_author_rotate") == 0){
		RotateAuthorNormalsOnModify(doc);
		SGLog("selftest author rotate done");
		return 1;
	}
	return 0;
}

//---------------------------------------------------------------------------
MQBasePlugin *GetPluginClass()
{
	static SmoothingGroupPlugin plugin;
	return &plugin;
}

BOOL APIENTRY DllMain(HINSTANCE hinstDLL, DWORD reason, LPVOID)
{
	if (reason == DLL_PROCESS_ATTACH){
		g_hInstance = hinstDLL;
	}
	return TRUE;
}
