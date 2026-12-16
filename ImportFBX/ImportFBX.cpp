//---------------------------------------------------------------------------
//
//   ImportFBX for Metasequoia  v1.9.9\n//   v1.9.9: raw masks for FBX 7.5+ (25-byte node header; Max 2023 writes\n//   7700 with zlib masks); inferred edges are derived, not explicit overrides.
//
//     FBX import via ufbx (https://github.com/ufbx/ufbx, MIT).
//     Meshes + scene hierarchy + all UV sets + materials with
//     diffuse/alpha/bump texture paths.
//     Original ByPolygon masks are read before ufbx normalization; ByEdge state
//     is restored independently; boolean smoothing is an approximate fallback.
//     Authored split normals are transformed with the inverse-transpose matrix.
//     Transforms: nodes retain local TRS and pivots; root unit/axis conversion
//     is preserved. MQ meshes use world-space vertices/normals; local TRS retains editable axes.
//     Install: Plugins\Import\ImportFBX.dll
//
//---------------------------------------------------------------------------
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <utility>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <algorithm>
#include "MQBasePlugin.h"
#include "MQWidget.h"
#include "ufbx.h"
#include "../ExportFBXNative/third_party/miniz/miniz.h"

#define SG_PRODUCT 0x53473031
#define SG_PLUGIN  0x7C49A2E1
#define SG_EDGE_STATE_NAME "edge_state"
#define SG_AUTHOR_NORMALS_NAME "author_normals"
#define SG_MASK_FALLBACK_NAME "sgmask_fallback"
#define SG_UDATA_NAME "sgmask"
#define SG_PRIVATE_UV_INFO "uvmeta"
#define SG_PRIMARY_UV_NAME "primaryuv"
#define SG_PRIVATE_UV_FACE_PREFIX "uvset:"
#define SG_PRIVATE_UV_MAX 16

struct PrivateUVInfo {
	uint32_t count;
	uint32_t maxCorners;
	wchar_t names[SG_PRIVATE_UV_MAX][64];
};

static void FBXLog(const char *fmt, ...)
{
	FILE *fp = fopen("D:\\Mizuho\\fbx_debug.log", "a");
	if (!fp) return;
	va_list ap;
	va_start(ap, fmt);
	vfprintf(fp, fmt, ap);
	va_end(ap);
	fputc('\n', fp);
	fclose(fp);
}

static std::wstring Utf8ToWide(const char *s)
{
	if (!s || !*s) return L"";
	int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
	if (n <= 1) return L"";
	std::wstring w((size_t)n, 0);
	MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
	w.resize((size_t)n - 1);
	return w;
}

class ImportFBXPlugin : public MQImportPlugin
{
public:
	virtual void GetPlugInID(DWORD *Product, DWORD *ID)
	{
		*Product = 0x46425849;
		*ID      = 0x4A3C1187;
	}
	virtual const char *GetPlugInName(void) { return "FBX Import (ufbx) v1.9.9 (scene, local TRS, multi-UV, textures, smoothing groups)"; }
	virtual const char *EnumFileType(int index) { return index == 0 ? "FBX" : NULL; }
	virtual const char *EnumFileExt(int index)
	{
		if (index == 0) return "fbx";
		if (index == 1) return "mqfbx";
		return NULL;
	}
	virtual BOOL ImportFile(int index, const wchar_t *filename, MQDocument doc);
};

struct FBXImportOptions {
	bool keepAuthorNormals = true;   // restore FBX corner normals as MQ FIX
	bool inferEdgesNOnly = true;     // N-only files: infer edge state from normals
	bool useExplicitByEdge = true;   // honour a genuine ByEdge layer as explicit override
	bool fallbackGroups = true;      // raw mask unavailable: rebuild boolean-island groups
};
struct FBXImportContext {
	FBXImportOptions options;
	MQDocument doc;
	std::map<ufbx_material*, int> materials;
	std::map<std::string, UINT> uvChannelByName; // FBX uv set name -> MQ channel ID
	std::string fbxDir;
	int edgeStateUid = -1;
	int authorNormalsUid = -1;
	int authorMarkerStored = 0;
	int maskFallbackUid = -1;
	int maskFallbackMeshCount = 0;
	int sgMaskUid = -1;
	int privateMetaUid = -1;
	int primaryNameUid = -1;
	uint32_t maxFaceCorners = 0;
	bool nativeMultiUV = false;
	int sgIslandCount = 0;
	int sgFaceCount = 0;
	int meshCount = 0;
	int nodeCount = 0;
	int uvChannelCount = 0;
	int textureCount = 0;
	int rawMaskHitCount = 0, rawMaskMissCount = 0;
	int edgeStateExplicitCount = 0, edgeStateDerivedCount = 0;
	int authorNormalMeshCount = 0;
	std::map<std::string, std::vector<std::vector<int32_t> > > rawSmoothingByGeometry;
	std::map<std::string, size_t> rawSmoothingCursor;
	// Shared Geometry (multiple Model nodes / instances) reuses the same ufbx
	// mesh; the raw mask lookup must reuse the same mask array instead of
	// consuming the per-geometry cursor once per instance.
	std::map<const ufbx_mesh*, const std::vector<int32_t>*> rawMaskCache;
};

// ---------------------------------------------------------------------------
// Import options dialog + persisted choices. FBX_OPTIONS_SILENT=1,
// background loading and thumbnail mode skip the dialog.
// ---------------------------------------------------------------------------
static std::wstring ImportIniPath() {
	wchar_t appdata[MAX_PATH] = {0};
	DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
	if (n == 0 || n >= MAX_PATH) return L"";
	std::wstring dir = std::wstring(appdata) + L"\\tetraface\\Metasequoia4_x64";
	CreateDirectoryW(dir.c_str(), NULL);
	return dir + L"\\fbx_import.ini";
}
static int ImportIniGet(const wchar_t *key, int def) {
	std::wstring p = ImportIniPath();
	if (p.empty()) return def;
	return (int)GetPrivateProfileIntW(L"import", key, def, p.c_str());
}
static void ImportIniSet(const wchar_t *key, int value) {
	std::wstring p = ImportIniPath();
	if (p.empty()) return;
	std::wstring v = std::to_wstring(value);
	WritePrivateProfileStringW(L"import", key, v.c_str(), p.c_str());
}
class FBXImportDialog : public MQDialog {
public:
	MQCheckBox *author, *infer, *byedge, *fallback;
	FBXImportDialog(MQWindowBase &parent, const FBXImportOptions &init);
	BOOL OnRestoreDefault(MQWidgetBase *, MQDocument);
};
FBXImportDialog::FBXImportDialog(MQWindowBase &parent, const FBXImportOptions &init) : MQDialog(parent) {
	SetTitle(L"FBX 导入选项");
	MQFrame *root = CreateVerticalFrame(this);
	author = CreateCheckBox(root, L"保留作者法线 (FIX)");
	author->SetChecked(init.keepAuthorNormals);
	infer = CreateCheckBox(root, L"N-only 从法线推断锐边");
	infer->SetChecked(init.inferEdgesNOnly);
	byedge = CreateCheckBox(root, L"ByEdge 作为显式覆盖");
	byedge->SetChecked(init.useExplicitByEdge);
	fallback = CreateCheckBox(root, L"raw 组读取失败时回退");
	fallback->SetChecked(init.fallbackGroups);
	MQFrame *btns = CreateHorizontalFrame(root);
	MQButton *restore = CreateButton(btns, L"恢复默认");
	restore->AddClickEvent(this, &FBXImportDialog::OnRestoreDefault);
	MQButton *ok = CreateButton(btns, L"确定");
	ok->SetDefault(true);
	ok->SetModalResult(MQDialog::DIALOG_OK);
	MQButton *cancel = CreateButton(btns, L"取消");
	cancel->SetCancel(true);
	cancel->SetModalResult(MQDialog::DIALOG_CANCEL);
}
BOOL FBXImportDialog::OnRestoreDefault(MQWidgetBase *, MQDocument) {
	FBXImportOptions o;
	author->SetChecked(o.keepAuthorNormals);
	infer->SetChecked(o.inferEdgesNOnly);
	byedge->SetChecked(o.useExplicitByEdge);
	fallback->SetChecked(o.fallbackGroups);
	return TRUE;
}
static bool ResolveImportOptions(FBXImportOptions &out, bool silent) {
	out = FBXImportOptions();
	if (ImportIniPath().size() > 0) {
		out.keepAuthorNormals = ImportIniGet(L"author", out.keepAuthorNormals ? 1 : 0) != 0;
		out.inferEdgesNOnly = ImportIniGet(L"infer", out.inferEdgesNOnly ? 1 : 0) != 0;
		out.useExplicitByEdge = ImportIniGet(L"byedge", out.useExplicitByEdge ? 1 : 0) != 0;
		out.fallbackGroups = ImportIniGet(L"fallback", out.fallbackGroups ? 1 : 0) != 0;
	}
	if (silent) return true;
	MQWindow mainwin = MQWindow::GetMainWindow();
	FBXImportDialog dlg(mainwin, out);
	if (dlg.Execute() != MQDialog::DIALOG_OK) return false;
	out.keepAuthorNormals = dlg.author->GetChecked();
	out.inferEdgesNOnly = dlg.infer->GetChecked();
	out.useExplicitByEdge = dlg.byedge->GetChecked();
	out.fallbackGroups = dlg.fallback->GetChecked();
	ImportIniSet(L"author", out.keepAuthorNormals ? 1 : 0);
	ImportIniSet(L"infer", out.inferEdgesNOnly ? 1 : 0);
	ImportIniSet(L"byedge", out.useExplicitByEdge ? 1 : 0);
	ImportIniSet(L"fallback", out.fallbackGroups ? 1 : 0);
	return true;
}

struct RawFbxNode {
	std::string name;
	std::vector<std::string> strings;
	std::vector<int32_t> intArray;
	std::vector<RawFbxNode> children;
};
static uint32_t RawU32(const std::vector<unsigned char> &b, size_t p) {
	return (uint32_t)b[p] | ((uint32_t)b[p+1]<<8) | ((uint32_t)b[p+2]<<16) | ((uint32_t)b[p+3]<<24);
}
static uint64_t RawU64(const std::vector<unsigned char> &b, size_t p) {
	return (uint64_t)RawU32(b,p) | ((uint64_t)RawU32(b,p+4) << 32);
}
static bool ParseRawFbxProperty(const std::vector<unsigned char> &b, size_t &p, size_t end, RawFbxNode &node) {
	if (p >= end) return false;
	unsigned char t = b[p++];
	size_t n = 0;
	switch (t){
	case 'Y': n = 2; break;
	case 'C': case 'B': n = 1; break;
	case 'I': case 'F': n = 4; break;
	case 'D': case 'L': n = 8; break;
	case 'S': case 'R':
		if (p+4 > end) return false;
		n = RawU32(b,p); p += 4;
		if (n > end-p) return false;
		if (t == 'S') node.strings.emplace_back((const char*)&b[p], (size_t)n);
		p += (size_t)n; return true;
	case 'i': case 'f': case 'd': case 'l': case 'b': case 'c': {
		if (p+12 > end) return false;
		uint32_t count = RawU32(b,p), encoding = RawU32(b,p+4), bytes = RawU32(b,p+8); p += 12;
		if (bytes > end-p) return false;
		if (t == 'i' && node.name == "Smoothing" && (encoding == 0 || encoding == 1) && count < 10000000u){
			if (encoding == 0 && bytes == (uint64_t)count*4ull){
				node.intArray.reserve(count);
				for (uint32_t i = 0; i < count; i++) node.intArray.push_back((int32_t)RawU32(b,p+(size_t)i*4));
			}else if (encoding == 1){
				// Max/Blender and our own v2.10+ exports store FBX arrays as
				// zlib streams (encoding=1). Without this the original masks
				// were silently replaced by boolean-island fallback groups.
				std::vector<unsigned char> out((size_t)count*4ull);
				mz_ulong outLen = (mz_ulong)out.size();
				if (mz_uncompress(out.data(), &outLen, &b[p], (mz_ulong)bytes) == MZ_OK && outLen == (mz_ulong)out.size()){
					node.intArray.reserve(count);
					for (uint32_t i = 0; i < count; i++){
						uint32_t v = (uint32_t)out[(size_t)i*4]
						           | ((uint32_t)out[(size_t)i*4+1] << 8)
						           | ((uint32_t)out[(size_t)i*4+2] << 16)
						           | ((uint32_t)out[(size_t)i*4+3] << 24);
						node.intArray.push_back((int32_t)v);
					}
				}
			}
		}
		p += (size_t)bytes; return true;
	}
	default: return false;
	}
	if (n > end-p) return false; p += n; return true;
}
static bool ParseRawFbxNode(const std::vector<unsigned char> &b, size_t &p, size_t limit, RawFbxNode &out, bool wide, int depth = 0) {
	// FBX binary >= 7.5 uses 64-bit node header (25 bytes); 7.0-7.4 uses 13.
	const size_t hdr = wide ? 25 : 13;
	if (depth > 64 || p + hdr > limit) return false;
	uint64_t endOffset = 0, propCount = 0, propBytes = 0;
	uint8_t nameLen = 0;
	if (wide){
		endOffset = RawU64(b,p); propCount = RawU64(b,p+8); propBytes = RawU64(b,p+16);
		nameLen = b[p+24]; p += 25;
	}else{
		endOffset = RawU32(b,p); propCount = RawU32(b,p+4); propBytes = RawU32(b,p+8);
		nameLen = b[p+12]; p += 13;
	}
	if (propCount > propBytes || propCount > 10000000ull) return false;
	if (nameLen == 0 || p + nameLen > limit || endOffset > limit || endOffset <= p) return false;
	out.name.assign((const char*)&b[p], nameLen); p += nameLen;
	size_t propEnd = p + (size_t)propBytes;
	if (propEnd > limit || propEnd > endOffset) return false;
	for (uint64_t i = 0; i < propCount; i++) if (!ParseRawFbxProperty(b,p,propEnd,out)) return false;
	if (p != propEnd) return false;
	if (endOffset > (uint64_t)propEnd + hdr){
		size_t childLimit = (size_t)endOffset - hdr;
		while (p + hdr <= childLimit){
			bool zero = true; for (size_t z = 0; z < hdr; z++) if (b[p+z]){ zero = false; break; }
			if (zero){ p += hdr; break; }
			RawFbxNode child;
			if (!ParseRawFbxNode(b,p,childLimit,child,wide,depth+1)) return false;
			out.children.push_back(std::move(child));
		}
		p = (size_t)endOffset;
	}else p = (size_t)endOffset;
	return true;
}
static std::string GeometryBaseName(const std::string &s) {
	size_t p = s.find('\0'); return p == std::string::npos ? s : s.substr(0,p);
}
static void CollectRawSmoothing(const RawFbxNode &node, FBXImportContext &ctx) {
	if (node.name == "Geometry" && !node.strings.empty()){
		std::string geometryName = GeometryBaseName(node.strings[0]);
		for (const RawFbxNode &layer : node.children) if (layer.name == "LayerElementSmoothing"){
			bool byPolygon = false, direct = false; const std::vector<int32_t> *values = NULL;
			for (const RawFbxNode &child : layer.children){
				if (child.name == "MappingInformationType" && !child.strings.empty()) byPolygon = child.strings[0] == "ByPolygon";
				if (child.name == "ReferenceInformationType" && !child.strings.empty()) direct = child.strings[0] == "Direct";
				if (child.name == "Smoothing" && !child.intArray.empty()) values = &child.intArray;
			}
			if (byPolygon && direct && values) ctx.rawSmoothingByGeometry[geometryName].push_back(*values);
		}
	}
	for (const RawFbxNode &child : node.children) CollectRawSmoothing(child,ctx);
}
static void LoadRawFbxSmoothing(const wchar_t *path, FBXImportContext &ctx) {
	FILE *fp = _wfopen(path,L"rb"); if (!fp) return;
	_fseeki64(fp,0,SEEK_END); __int64 sz = _ftelli64(fp); _fseeki64(fp,0,SEEK_SET);
	if (sz < 27 || sz > 0xFFFFFFFFll){ fclose(fp); return; }
	std::vector<unsigned char> bytes((size_t)sz);
	if (fread(bytes.data(),1,bytes.size(),fp) != bytes.size()){ fclose(fp); return; }
	fclose(fp);
	static const unsigned char magic[20] = {'K','a','y','d','a','r','a',' ','F','B','X',' ','B','i','n','a','r','y',' ',' '};
	if (memcmp(bytes.data(),magic,sizeof(magic)) != 0) return;
	uint32_t version = RawU32(bytes,23);
	// FBX 7.0-7.4: 13-byte node header. FBX 7.5+ (7500/7700, e.g. 3ds Max
	// 2023 writes 7700): 25-byte node header with 64-bit offsets. Max SG-on
	// files are 7700, so rejecting >=7500 made every Max smoothing group fall
	// back to boolean islands.
	if (version < 7000) return;
	const bool wide = version >= 7500;
	const size_t hdr = wide ? 25 : 13;
	size_t pos = 27;
	while (pos + hdr <= bytes.size()){
		bool zero = true; for (size_t z = 0; z < hdr; z++) if (bytes[pos+z]){ zero = false; break; }
		if (zero) break;
		RawFbxNode node;
		if (!ParseRawFbxNode(bytes,pos,bytes.size(),node,wide)) break;
		CollectRawSmoothing(node,ctx);
	}
}
static const std::vector<int32_t> *RawMasksForMesh(FBXImportContext &ctx, const char *meshName, size_t faceCount) {
	std::string key = GeometryBaseName(meshName ? meshName : "");
	auto it = ctx.rawSmoothingByGeometry.find(key);
	if (it == ctx.rawSmoothingByGeometry.end()){ ctx.rawMaskMissCount++; return NULL; }
	size_t &cursor = ctx.rawSmoothingCursor[key];
	for (size_t i = cursor; i < it->second.size(); i++){
		if (it->second[i].size() == faceCount){ cursor = i+1; ctx.rawMaskHitCount++; return &it->second[i]; }
	}
	cursor = it->second.size(); ctx.rawMaskMissCount++; return NULL;
}

static const std::vector<int32_t> *RawMasksForMeshCached(FBXImportContext &ctx, const ufbx_mesh *mesh) {
	if (mesh == NULL) return NULL;
	std::map<const ufbx_mesh*, const std::vector<int32_t>*>::const_iterator it = ctx.rawMaskCache.find(mesh);
	if (it != ctx.rawMaskCache.end()){
		if (it->second) ctx.rawMaskHitCount++; else ctx.rawMaskMissCount++;
		return it->second;
	}
	const std::vector<int32_t> *result = RawMasksForMesh(ctx, mesh->name.data, mesh->faces.count);
	ctx.rawMaskCache[mesh] = result;
	return result;
}

struct FBXEdgeImport {
	int face, edge, fbxFace;
	uint32_t a, b, mask;
	ufbx_vec3 normalA, normalB;
};
struct FBXPendingNormal { int face, corner; MQPoint normal; };

struct UVImportChannel {
	const ufbx_uv_set *set;
	UINT channel;
	bool nativeAdded = false;
};

static double NormalDot(ufbx_vec3 a, ufbx_vec3 b)
{
	double al = sqrt(a.x*a.x + a.y*a.y + a.z*a.z);
	double bl = sqrt(b.x*b.x + b.y*b.y + b.z*b.z);
	// A zero/invalid normal carries no evidence of smoothness.
	if (al < 1e-12 || bl < 1e-12) return -1.0;
	return (a.x*b.x + a.y*b.y + a.z*b.z) / (al*bl);
}

// Shared with ExportFBXNative: mask/ByEdge differences on edges whose incident
// faces are coplanar within 0.5 degrees are not an explicit override (the
// exporter writes those edges smooth as "coplanar softening").
static const double COPLANAR_SOFT_COS = 0.9999619230641713;

// Map an FBX uv set name to a document UV channel ID. Channel 0 is the
// default channel written with classic SetFaceCoordinate.
static UINT ChannelForUvSet(FBXImportContext &ctx, const char *name)
{
	std::string key = name ? name : "";
	auto found = ctx.uvChannelByName.find(key);
	if (found != ctx.uvChannelByName.end()) return found->second;
	std::wstring wname = Utf8ToWide(key.c_str());
	UINT id = wname.empty() ? 0 : ctx.doc->GetUVChannelID(wname.c_str());
	if (id == 0 && !wname.empty())
		id = 1000 + (UINT)ctx.uvChannelByName.size(); // fallback if lookup fails
	ctx.uvChannelByName[key] = id;
	return id;
}

static std::wstring TexturePathW(FBXImportContext &ctx, ufbx_texture *tex)
{
	if (!tex) return L"";
	if (tex->absolute_filename.length) return Utf8ToWide(tex->absolute_filename.data);
	if (tex->relative_filename.length){
		std::string rel = tex->relative_filename.data;
		if (rel.size() > 1 && (rel[1] == ':' || rel[0] == '/' || rel[0] == '\\'))
			return Utf8ToWide(rel.c_str());
		return Utf8ToWide((ctx.fbxDir + "\\" + rel).c_str());
	}
	if (tex->filename.length) return Utf8ToWide(tex->filename.data);
	return L"";
}

static int StorePrivateUVs(FBXImportContext &ctx, MQObject obj, ufbx_mesh *mesh, std::vector<UVImportChannel> &uvSets, const std::vector<std::pair<int,size_t> > &mqFaces)
{
	if (ctx.privateMetaUid <= 0 || ctx.maxFaceCorners == 0) return 0;
	if (ctx.maxFaceCorners > 4096){ FBXLog("private UV skipped: max face corners %u exceeds persistence limit 4096", ctx.maxFaceCorners); return 0; }
	PrivateUVInfo info = {};
	std::vector<UVImportChannel*> privateSets;
	for (size_t ui = 0; ui < uvSets.size() && privateSets.size() < SG_PRIVATE_UV_MAX; ui++)
		if (uvSets[ui].channel != 0 && !uvSets[ui].nativeAdded) privateSets.push_back(&uvSets[ui]);
	if (privateSets.empty()) return 0;
	info.maxCorners = ctx.maxFaceCorners;
	size_t faceBytes = (size_t)ctx.maxFaceCorners * 2 * sizeof(float);
	for (size_t pi = 0; pi < privateSets.size(); pi++){
		UVImportChannel &ch = *privateSets[pi];
		std::string name = ch.set->name.data ? ch.set->name.data : ("UVSet" + std::to_string(ch.channel));
		std::string identifier = SG_PRIVATE_UV_FACE_PREFIX + name;
		int uid = ctx.doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, identifier.c_str());
		if (uid <= 0) uid = ctx.doc->CreateFaceUserData(SG_PRODUCT, SG_PLUGIN, identifier.c_str(), (int)faceBytes);
		if (uid <= 0) continue;
		wcsncpy(info.names[info.count], Utf8ToWide(name.c_str()).c_str(), 63);
		obj->AllocFaceUserData(uid);
		for (size_t mi = 0; mi < mqFaces.size(); mi++){
			ufbx_face f = mesh->faces.data[mqFaces[mi].second];
			std::vector<float> values((size_t)ctx.maxFaceCorners * 2, 0.0f);
			for (int k = 0; k < (int)f.num_indices; k++){
				size_t corner = f.index_begin + (size_t)(f.num_indices - 1 - k);
				ufbx_vec2 uv = ufbx_get_vertex_vec2(&ch.set->vertex_uv, corner);
				values[(size_t)k*2] = (float)uv.x;
				values[(size_t)k*2+1] = (float)uv.y;
			}
			obj->SetFaceUserData(uid, mqFaces[mi].first, values.data());
		}
		info.count++;
	}
	if (info.count > 0){ obj->AllocUserData(ctx.privateMetaUid); obj->SetUserData(ctx.privateMetaUid, &info); }
	FBXLog("private UV layers=%u max_corners=%u", info.count, ctx.maxFaceCorners);
	return (int)info.count;
}

static int ImportMaterial(FBXImportContext &ctx, ufbx_material *mat)
{
	if (!mat) return -1;
	auto found = ctx.materials.find(mat);
	if (found != ctx.materials.end()) return found->second;
	MQMaterial m = MQ_CreateMaterial();
	if (!m) return -1;
	m->SetName(Utf8ToWide(mat->name.data).c_str());
	ufbx_vec4 c = mat->pbr.base_color.value_vec4;
	m->SetColor(MQColor(c.x, c.y, c.z));
	m->SetAlpha(c.w);

	ufbx_texture *diffTex = mat->fbx.diffuse_color.texture;
	if (!diffTex) diffTex = mat->pbr.base_color.texture;
	if (diffTex){
		std::wstring p = TexturePathW(ctx, diffTex);
		if (!p.empty()){
			m->SetTextureName(p.c_str());
			m->SetMappingType(0);
			ctx.textureCount++;
			if (diffTex->uv_set.length)
				m->SetTextureUVChannel(ChannelForUvSet(ctx, diffTex->uv_set.data));
		}
	}
	ufbx_texture *alphaTex = mat->fbx.transparency_color.texture;
	if (!alphaTex) alphaTex = mat->fbx.transparency_factor.texture;
	if (alphaTex){
		std::wstring p = TexturePathW(ctx, alphaTex);
		if (!p.empty()){
			m->SetAlphaName(p.c_str());
			ctx.textureCount++;
			if (alphaTex->uv_set.length)
				m->SetAlphaUVChannel(ChannelForUvSet(ctx, alphaTex->uv_set.data));
		}
	}
	ufbx_texture *bumpTex = mat->fbx.bump.texture;
	if (!bumpTex) bumpTex = mat->fbx.normal_map.texture;
	if (bumpTex){
		std::wstring p = TexturePathW(ctx, bumpTex);
		if (!p.empty()){
			m->SetBumpName(p.c_str());
			ctx.textureCount++;
			if (bumpTex->uv_set.length)
				m->SetBumpUVChannel(ChannelForUvSet(ctx, bumpTex->uv_set.data));
		}
	}

	int index = ctx.doc->AddMaterial(m);
	ctx.materials[mat] = index;
	return index;
}

// Keep node pivots and parent/child editing semantics in MQ's local axes.
// MQ draws raw vertices in world space; TRS is not a render-time scene graph.
// Bake geometry_to_world into this mesh and normals, never into its children.
static void ImportNode(FBXImportContext &ctx, ufbx_node *node, int depth)
{
	if (!node) return;
	MQObject obj = MQ_CreateObject();
	if (!obj){
		for (size_t ci = 0; ci < node->children.count; ++ci) ImportNode(ctx, node->children.data[ci], depth + 1);
		return;
	}
	obj->SetName(Utf8ToWide(node->name.data).c_str());
	obj->SetDepth(depth);
	obj->SetVisible(node->visible ? 15 : 0);

	ufbx_matrix local = node->node_depth < 2 ? node->node_to_world : node->node_to_parent;
	ufbx_transform tr = ufbx_matrix_to_transform(&local);
	ufbx_vec3 r = ufbx_quat_to_euler(tr.rotation, UFBX_ROTATION_ORDER_YXZ);
	obj->SetTranslation(MQPoint(tr.translation.x, tr.translation.y, tr.translation.z));
	obj->SetScaling(MQPoint(tr.scale.x, tr.scale.y, tr.scale.z));
	obj->SetRotation(MQAngle(r.y, r.x, r.z)); // MQ: head=Y, pitch=X, bank=Z

	ufbx_mesh *mesh = node->mesh;
	std::vector<UVImportChannel> uvSets;
	std::vector<std::pair<int,size_t> > mqFaces;
	std::vector<FBXPendingNormal> pendingNormals;
	bool maskFallback = false;
	ufbx_matrix normalMatrix = ufbx_matrix_for_normals(&node->geometry_to_world);
	if (mesh){
		// Register all UV sets before materials so texture UV bindings match.
		for (size_t ui = 0; ui < mesh->uv_sets.count; ui++){
			const ufbx_uv_set *set = &mesh->uv_sets.data[ui];
			if (!set->vertex_uv.exists) continue;
			UVImportChannel ch;
			ch.set = set;
			if (uvSets.empty()){
				ch.channel = 0; // default channel
				if (set->name.length)
					ctx.uvChannelByName[set->name.data] = 0; // first set name aliases default channel
			}else{
				ch.channel = ChannelForUvSet(ctx, set->name.data);
			}
			uvSets.push_back(ch);
			ctx.uvChannelCount++;
		}
		if (!uvSets.empty() && uvSets[0].set->name.length && ctx.primaryNameUid > 0){
			std::wstring primaryName = Utf8ToWide(uvSets[0].set->name.data);
			wchar_t storedName[64] = {};
			wcsncpy(storedName, primaryName.c_str(), 63);
			obj->AllocUserData(ctx.primaryNameUid);
			obj->SetUserData(ctx.primaryNameUid, storedName);
		}

		std::vector<int> matMap(mesh->materials.count, -1);
		for (size_t mi = 0; mi < mesh->materials.count; mi++)
			matMap[mi] = ImportMaterial(ctx, mesh->materials.data[mi]);

		bool hasExplicitSmoothing = ctx.options.useExplicitByEdge && mesh->edge_smoothing.count > 0 && mesh->edge_smoothing.count == mesh->edges.count;
		const std::vector<int32_t> *rawFaceMasks = RawMasksForMeshCached(ctx, mesh);
		bool hasRawFaceMasks = rawFaceMasks != NULL;
		// ByPolygon, ByEdge and normal-discontinuity inference are independent
		// sources. Raw masks always win over inferred creases; ByEdge is kept
		// independently even when ByPolygon is also present.
		bool hasFaceSmoothing = ctx.options.fallbackGroups && mesh->face_smoothing.count > 0 && mesh->face_smoothing.count == mesh->faces.count;
		bool inferEdgeState = ctx.options.inferEdgesNOnly && !hasRawFaceMasks && !hasExplicitSmoothing && !hasFaceSmoothing && mesh->vertex_normal.exists;
		if (!hasRawFaceMasks && mesh->face_smoothing.count > 0 && !ctx.options.fallbackGroups)
			FBXLog("WARN: raw ByPolygon masks unavailable for %s; fallback disabled by options (no groups imported)", mesh->name.data ? mesh->name.data : "?");
		if (hasRawFaceMasks) obj->AllocFaceUserData(ctx.sgMaskUid);
		std::map<std::pair<uint32_t,uint32_t>, size_t> edgeMap;
		std::map<std::pair<uint32_t,uint32_t>, std::vector<FBXEdgeImport> > edgeIncidents;
		if (hasExplicitSmoothing){
			for (size_t ei = 0; ei < mesh->edges.count; ei++){
				ufbx_edge edge = mesh->edges.data[ei];
				if (edge.a >= mesh->vertex_indices.count || edge.b >= mesh->vertex_indices.count) continue;
				uint32_t a = mesh->vertex_indices.data[edge.a], b = mesh->vertex_indices.data[edge.b];
				edgeMap[std::make_pair(std::min(a,b),std::max(a,b))] = ei;
			}
		}

		int numVerts = (int)mesh->vertices.count;
		for (int vi = 0; vi < numVerts; vi++){
			ufbx_vec3 p = ufbx_transform_position(&node->geometry_to_world, mesh->vertices.data[vi]);
			obj->AddVertex(MQPoint(p.x, p.y, p.z));
		}

		for (size_t fi = 0; fi < mesh->faces.count; fi++){
			ufbx_face f = mesh->faces.data[fi];
			int n = (int)f.num_indices;
			if (n < 3) continue;
			std::vector<int> idx(n);
			for (int k = 0; k < n; k++)
				idx[n - 1 - k] = (int)mesh->vertex_indices.data[f.index_begin + k];
			int face = obj->AddFace(n, idx.data());
			if (face < 0) continue;
			mqFaces.push_back(std::make_pair(face, fi));
			if (hasRawFaceMasks){
				obj->AllocFaceUserData(ctx.sgMaskUid);
				uint32_t rawMask = (uint32_t)(*rawFaceMasks)[fi];
				obj->SetFaceUserData(ctx.sgMaskUid, face, &rawMask);
				if (rawMask) ctx.sgFaceCount++;
			}

			if (fi < mesh->face_material.count){
				int mi = mesh->face_material.data[fi];
				if (mi >= 0 && mi < (int)matMap.size() && matMap[mi] >= 0)
					obj->SetFaceMaterial(face, matMap[mi]);
			}

			for (int k = 0; k < n; k++){
				size_t corner = f.index_begin + (size_t)(n - 1 - k);
				for (size_t ui = 0; ui < uvSets.size(); ui++){
					ufbx_vec2 uv = ufbx_get_vertex_vec2(&uvSets[ui].set->vertex_uv, corner);
					MQCoordinate coord(uv.x, uv.y);
					if (uvSets[ui].channel == 0)
						obj->SetFaceCoordinate(face, k, coord);
				}
				// Restore authored split normals after MQ has generated defaults.
				// Keep normals in world space; geometry_to_world uses inverse-transpose.
				if (ctx.options.keepAuthorNormals && mesh->vertex_normal.exists){
					ufbx_vec3 fn = ufbx_get_vertex_vec3(&mesh->vertex_normal, corner);
					fn = ufbx_transform_direction(&normalMatrix, fn);
					double fl = sqrt(fn.x*fn.x + fn.y*fn.y + fn.z*fn.z);
					if (fl > 1e-20){
						FBXPendingNormal pn; pn.face=face; pn.corner=k;
						pn.normal=MQPoint((float)(fn.x/fl),(float)(fn.y/fl),(float)(fn.z/fl));
						pendingNormals.push_back(pn);
					}
				}
				if (hasExplicitSmoothing || hasRawFaceMasks || hasFaceSmoothing || inferEdgeState){
					int mqEdge = (k - 1 + n) % n;
					uint32_t a = (uint32_t)idx[k];
					size_t nextCorner = f.index_begin + (size_t)((n - k) % n);
					uint32_t b = mesh->vertex_indices.data[nextCorner];
					std::pair<uint32_t,uint32_t> key = std::make_pair(std::min(a,b),std::max(a,b));
					FBXEdgeImport current;
					current.face = face; current.edge = mqEdge; current.fbxFace = (int)fi; current.a = a; current.b = b;
					current.mask = hasRawFaceMasks ? (uint32_t)(*rawFaceMasks)[fi] : 0u;
					current.normalA.x=current.normalA.y=current.normalA.z=0.0;
					current.normalB.x=current.normalB.y=current.normalB.z=0.0;
					if (mesh->vertex_normal.exists){
						current.normalA = ufbx_transform_direction(&normalMatrix, ufbx_get_vertex_vec3(&mesh->vertex_normal, corner));
						current.normalB = ufbx_transform_direction(&normalMatrix, ufbx_get_vertex_vec3(&mesh->vertex_normal, nextCorner));
					}
					auto &incidents = edgeIncidents[key];
					if (hasExplicitSmoothing){
							bool smooth = false; // missing topology mapping is conservatively hard
						auto edge = edgeMap.find(key);
						if (edge != edgeMap.end()) smooth = mesh->edge_smoothing.data[edge->second] != 0;
						obj->SetFaceEdgeCrease(face, mqEdge, smooth ? 0.0f : 1.0f);
					}else if (inferEdgeState){
						bool smooth = true;
						for (size_t pi = 0; pi < incidents.size(); ++pi){
							const FBXEdgeImport &prior = incidents[pi];
							double dotA = a == prior.a ? NormalDot(current.normalA, prior.normalA) : NormalDot(current.normalA, prior.normalB);
							double dotB = b == prior.b ? NormalDot(current.normalB, prior.normalB) : NormalDot(current.normalB, prior.normalA);
							if (dotA < 0.9999 || dotB < 0.9999){ smooth = false; break; }
						}
						if (!smooth) for (size_t pi = 0; pi < incidents.size(); ++pi)
							obj->SetFaceEdgeCrease(incidents[pi].face, incidents[pi].edge, 1.0f);
						obj->SetFaceEdgeCrease(face, mqEdge, smooth ? 0.0f : 1.0f);
					}
					incidents.push_back(current);
				}
			}
		}
		// A ByEdge layer that exactly equals the soft/hard state implied by the
		// raw ByPolygon masks carries no extra explicit-edge information (our
		// exporter derives ByEdge from the masks in this case). Do not turn such
		// a layer into an "explicit override": the SG preview gives explicit
		// edges priority, so SG group edits would silently stop affecting the
		// normals. Only a ByEdge layer that genuinely differs from the masks (or
		// a mesh without masks) is kept as explicit edge state.
		// Face normals (FBX space) for coplanarity checks below.
		std::vector<ufbx_vec3> faceNormals(mesh->faces.count);
		std::vector<unsigned char> faceNormalState(mesh->faces.count, 0); // 0 unknown, 1 invalid, 2 valid
		auto faceNormalAt = [&](int ffi, ufbx_vec3 &out)->bool {
			if (ffi < 0 || (size_t)ffi >= mesh->faces.count) return false;
			unsigned char &st = faceNormalState[(size_t)ffi];
			if (st == 0){
				st = 1;
				ufbx_face f = mesh->faces.data[ffi];
				if (f.num_indices >= 3){
					ufbx_vec3 p0 = mesh->vertices.data[mesh->vertex_indices.data[f.index_begin]];
					ufbx_vec3 p1 = mesh->vertices.data[mesh->vertex_indices.data[f.index_begin + 1]];
					ufbx_vec3 p2 = mesh->vertices.data[mesh->vertex_indices.data[f.index_begin + 2]];
					double ux = p1.x-p0.x, uy = p1.y-p0.y, uz = p1.z-p0.z;
					double vx = p2.x-p0.x, vy = p2.y-p0.y, vz = p2.z-p0.z;
					double nx = uy*vz - uz*vy, ny = uz*vx - ux*vz, nz = ux*vy - uy*vx;
					double l = sqrt(nx*nx + ny*ny + nz*nz);
					if (l > 1e-12){
						faceNormals[(size_t)ffi] = ufbx_vec3{(ufbx_real)(nx/l),(ufbx_real)(ny/l),(ufbx_real)(nz/l)};
						st = 2;
					}
				}
			}
			if (st != 2) return false;
			out = faceNormals[(size_t)ffi];
			return true;
		};
		bool derivedExplicitEdges = false;
		if (hasExplicitSmoothing && hasRawFaceMasks && !inferEdgeState){
			derivedExplicitEdges = true;
			for (std::map<std::pair<uint32_t,uint32_t>, std::vector<FBXEdgeImport> >::const_iterator kv = edgeIncidents.begin(); kv != edgeIncidents.end(); ++kv){
				bool storedSmooth = false;
				std::map<std::pair<uint32_t,uint32_t>, size_t>::const_iterator ei = edgeMap.find(kv->first);
				if (ei != edgeMap.end() && ei->second < mesh->edge_smoothing.count)
					storedSmooth = mesh->edge_smoothing.data[ei->second] != 0;
				bool expectedSmooth = true;
				const std::vector<FBXEdgeImport> &inc = kv->second;
				for (size_t i = 0; i < inc.size() && expectedSmooth; ++i)
					for (size_t j = i + 1; j < inc.size(); ++j)
						if ((inc[i].mask & inc[j].mask) == 0){ expectedSmooth = false; break; }
				if (storedSmooth != expectedSmooth){
					// Coplanar softening (shared rule with ExportFBXNative): on
					// edges whose incident faces are coplanar within 0.5 deg,
					// ByEdge/mask differences do not make the edge explicit.
					bool coplanar = true;
					for (size_t i = 0; i < inc.size() && coplanar; ++i){
						ufbx_vec3 na;
						if (!faceNormalAt(inc[i].fbxFace, na)){ coplanar = false; break; }
						for (size_t j = i + 1; j < inc.size(); ++j){
							ufbx_vec3 nb;
							if (!faceNormalAt(inc[j].fbxFace, nb)){ coplanar = false; break; }
							double d = na.x*nb.x + na.y*nb.y + na.z*nb.z;
							if (d < COPLANAR_SOFT_COS){ coplanar = false; break; }
						}
					}
					if (!coplanar){ derivedExplicitEdges = false; break; }
				}
			}
		}
		if (derivedExplicitEdges){
			// Drop the tentative creases written during the face loop and keep
			// the SG masks authoritative for this mesh.
			for (std::map<std::pair<uint32_t,uint32_t>, std::vector<FBXEdgeImport> >::const_iterator kv = edgeIncidents.begin(); kv != edgeIncidents.end(); ++kv)
				for (size_t i = 0; i < kv->second.size(); ++i)
					obj->SetFaceEdgeCrease(kv->second[i].face, kv->second[i].edge, 0.0f);
			hasExplicitSmoothing = false;
		}
		// `edge_state` means "explicit edge override" for SG. Edges inferred
		// from normals (N-only files) are derived, not authored overrides: do
		// not set the flag, otherwise SG group edits would be silently locked
		// out by creases we only guessed from normals.
		bool hasEdgeState = hasExplicitSmoothing;
		if (hasEdgeState){
			obj->AllocUserData(ctx.edgeStateUid);
			char enabled = 1;
			obj->SetUserData(ctx.edgeStateUid, &enabled);
			ctx.edgeStateExplicitCount++;
		}else if (derivedExplicitEdges || inferEdgeState){
			ctx.edgeStateDerivedCount++;
		}
		if (hasRawFaceMasks){
			// Exact original masks have already been restored above. Do not infer
			// extra hard edges from normals: that would overwrite SG semantics.
			// If a genuinely explicit ByEdge layer was present, its creases were
			// applied in the face loop and remain an independent override.
		}else if (hasFaceSmoothing && !mqFaces.empty()){
			// Boolean ByPolygon smoothing is only a fallback for original masks.
			// If ByEdge also exists, it remains the authoritative edge relation.
			std::map<std::pair<uint32_t,uint32_t>, bool> edgeSoft;
			for (std::map<std::pair<uint32_t,uint32_t>, std::vector<FBXEdgeImport> >::iterator kv = edgeIncidents.begin(); kv != edgeIncidents.end(); ++kv){
				bool soft = true;
				const std::vector<FBXEdgeImport> &inc = kv->second;
				if (hasExplicitSmoothing){
					auto edge = edgeMap.find(kv->first);
					if (edge != edgeMap.end()) soft = mesh->edge_smoothing.data[edge->second] != 0;
				}else if (mesh->vertex_normal.exists){
					for (size_t i = 0; i < inc.size() && soft; i++)
						for (size_t j = i + 1; j < inc.size(); j++){
							const FBXEdgeImport &A = inc[i], &B = inc[j];
							double dotA = A.a == B.a ? NormalDot(A.normalA, B.normalA) : NormalDot(A.normalA, B.normalB);
							double dotB = A.b == B.b ? NormalDot(A.normalB, B.normalB) : NormalDot(A.normalB, B.normalA);
							if (dotA < 0.9999 || dotB < 0.9999){ soft = false; break; }
						}
				}
				edgeSoft[kv->first] = soft;
			}
			// Union smoothing-true faces over soft edges into islands.
			std::map<int,int> parent;
			std::map<int,bool> faceGroupable;
			for (size_t i = 0; i < mqFaces.size(); i++){
				bool t = mqFaces[i].second < mesh->face_smoothing.count && mesh->face_smoothing.data[mqFaces[i].second];
				faceGroupable[mqFaces[i].first] = t;
				if (t) parent[mqFaces[i].first] = mqFaces[i].first;
			}
			for (std::map<std::pair<uint32_t,uint32_t>, std::vector<FBXEdgeImport> >::iterator kv = edgeIncidents.begin(); kv != edgeIncidents.end(); ++kv){
				if (!edgeSoft[kv->first]) continue;
				const std::vector<FBXEdgeImport> &inc = kv->second;
				for (size_t i = 0; i < inc.size(); i++)
					for (size_t j = i + 1; j < inc.size(); j++){
						int f0 = inc[i].face, f1 = inc[j].face;
						if (!faceGroupable[f0] || !faceGroupable[f1]) continue;
						int r0 = f0; while (parent[r0] != r0) r0 = parent[r0];
						int r1 = f1; while (parent[r1] != r1) r1 = parent[r1];
						if (r0 != r1) parent[r1] = r0;
					}
			}
			// Island list + adjacency (islands sharing any edge must differ).
			std::map<int,int> rootIsland;
			std::vector<std::vector<int> > islandFaces;
			for (std::map<int,int>::iterator kv = parent.begin(); kv != parent.end(); ++kv){
				int r = kv->first; while (parent[r] != r) r = parent[r];
				if (!rootIsland.count(r)){ rootIsland[r] = (int)islandFaces.size(); islandFaces.push_back(std::vector<int>()); }
				islandFaces[rootIsland[r]].push_back(kv->first);
			}
			std::vector<std::set<int> > adj(islandFaces.size());
			for (std::map<std::pair<uint32_t,uint32_t>, std::vector<FBXEdgeImport> >::iterator kv = edgeIncidents.begin(); kv != edgeIncidents.end(); ++kv){
				const std::vector<FBXEdgeImport> &inc = kv->second;
				for (size_t i = 0; i < inc.size(); i++)
					for (size_t j = i + 1; j < inc.size(); j++){
						int fi = inc[i].face, fj = inc[j].face;
						if (!parent.count(fi) || !parent.count(fj)) continue;
						int ri = fi; while (parent[ri] != ri) ri = parent[ri];
						int rj = fj; while (parent[rj] != rj) rj = parent[rj];
						if (ri != rj){ adj[rootIsland[ri]].insert(rootIsland[rj]); adj[rootIsland[rj]].insert(rootIsland[ri]); }
					}
			}
			// Greedy bit coloring, largest island first (reuses group numbers).
			std::vector<int> order(islandFaces.size());
			for (size_t i = 0; i < order.size(); i++) order[i] = (int)i;
			std::sort(order.begin(), order.end(), [&](int a, int b){ return islandFaces[a].size() > islandFaces[b].size(); });
			std::vector<int> islandBit(islandFaces.size(), -1);
			int overflowIslands = 0;
			for (size_t oi = 0; oi < order.size(); oi++){
				int isl = order[oi];
				unsigned int used = 0;
				for (std::set<int>::iterator nb = adj[isl].begin(); nb != adj[isl].end(); ++nb)
					if (islandBit[*nb] >= 0) used |= (1u << islandBit[*nb]);
				int bit = 0; while (bit < 32 && (used & (1u << bit))) bit++;
				islandBit[isl] = bit < 32 ? bit : -1;
				if (bit >= 32) overflowIslands++;
			}
			if (overflowIslands) FBXLog("WARN: boolean face-smoothing fallback has %d islands beyond the 32-group limit; those masks are zero", overflowIslands);
			// Write masks: smoothing-false faces stay 0 (Max faceted semantics).
			obj->AllocFaceUserData(ctx.sgMaskUid);
			for (size_t i = 0; i < mqFaces.size(); i++){
				int mf = mqFaces[i].first;
				unsigned int mask = 0;
				if (parent.count(mf)){
					int r = mf; while (parent[r] != r) r = parent[r];
					int bit = islandBit[rootIsland[r]];
					if (bit >= 0) mask = (1u << bit);
				}
				obj->SetFaceUserData(ctx.sgMaskUid, mf, &mask);
				if (mask) ctx.sgFaceCount++;
			}
			ctx.sgIslandCount += (int)islandFaces.size();
			FBXLog("WARN: raw ByPolygon masks unavailable for %s; rebuilt %d smoothing island(s) as groups (original group IDs/overlap not preserved)", mesh->name.data ? mesh->name.data : "?", (int)islandFaces.size());
			maskFallback = true;
		}
		obj->UpdateNormal();
		// Generate defaults first; then restore explicit FBX corner normals.
		for (const FBXPendingNormal &pn : pendingNormals)
			obj->SetFaceVertexNormal(pn.face, pn.corner, MQOBJECT_NORMAL_FIX, pn.normal);
		obj->UpdateNormal(); // notify MQ after fixed split normals are restored
		ctx.meshCount++;
	}

	ctx.doc->AddObject(obj);
	obj = ctx.doc->GetObject(ctx.doc->GetObjectCount() - 1);
	// Tell SmoothingGroup that these fixed normals are authored data, so its
	// auto-adopt/preview does not silently replace them with SG preview. Set
	// this after AddObject: object userdata set on a not-yet-attached MQObject
	// can be lost when the object is inserted (notably when re-importing into
	// a document whose objects were just cleared).
	if (obj != NULL && !pendingNormals.empty() && ctx.authorNormalsUid > 0){
		obj->AllocUserData(ctx.authorNormalsUid);
		char enabled = 1;
		obj->SetUserData(ctx.authorNormalsUid, &enabled);
		char readback = 0;
		bool storedOK = obj->GetUserData(ctx.authorNormalsUid, &readback) && readback != 0;
		if (storedOK) ctx.authorMarkerStored++;
		ctx.authorNormalMeshCount++;
	}
	if (obj != NULL && maskFallback && ctx.maskFallbackUid > 0){
		// Mark synthesized groups so later stages can tell them from original
		// ByPolygon masks (they must not be treated as authored groups).
		obj->AllocUserData(ctx.maskFallbackUid);
		char enabled = 1;
		obj->SetUserData(ctx.maskFallbackUid, &enabled);
		ctx.maskFallbackMeshCount++;
	}
	if (mesh){
		for (size_t ui = 0; ui < uvSets.size(); ui++){
			if (uvSets[ui].channel == 0 || !ctx.nativeMultiUV) continue;
			bool active = obj->ActivateUVChannel(uvSets[ui].channel);
			bool added = obj->AddUVChannel(uvSets[ui].channel);
			uvSets[ui].nativeAdded = added;
			FBXLog("uvset %s channel=%u activate=%d add_in_document=%d", uvSets[ui].set->name.data, uvSets[ui].channel, active ? 1 : 0, added ? 1 : 0);
			if (!added) continue;
			for (size_t mi = 0; mi < mqFaces.size(); mi++){
				int face = mqFaces[mi].first;
				ufbx_face f = mesh->faces.data[mqFaces[mi].second];
				for (int k = 0; k < (int)f.num_indices; k++){
					size_t corner = f.index_begin + (size_t)(f.num_indices - 1 - k);
					ufbx_vec2 uv = ufbx_get_vertex_vec2(&uvSets[ui].set->vertex_uv, corner);
					obj->SetFaceChannelCoordinate(face, k, uvSets[ui].channel, MQCoordinate(uv.x, uv.y));
				}
			}
		}
		StorePrivateUVs(ctx, obj, mesh, uvSets, mqFaces);
	}
	obj->SetDepth(depth);
	ctx.nodeCount++;
	for (size_t ci = 0; ci < node->children.count; ci++)
		ImportNode(ctx, node->children.data[ci], depth + 1);
}

BOOL ImportFBXPlugin::ImportFile(int index, const wchar_t *filename, MQDocument doc)
{
	FBXImportOptions importOptions;
	const bool silent = getenv("FBX_OPTIONS_SILENT") != NULL || IsBackground() || IsThumbnailMode();
	if (!ResolveImportOptions(importOptions, silent)) return FALSE;
	char path[MAX_PATH];
	WideCharToMultiByte(CP_UTF8, 0, filename, -1, path, MAX_PATH, NULL, NULL);

	ufbx_load_opts opts = {0};
	opts.target_unit_meters = 1.0f;
	opts.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
	opts.pivot_handling = UFBX_PIVOT_HANDLING_ADJUST_TO_ROTATION_PIVOT;
	opts.space_conversion = UFBX_SPACE_CONVERSION_ADJUST_TRANSFORMS;
	opts.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_HELPER_NODES;
	opts.generate_missing_normals = false; // keep authored normals distinct from MQ-generated defaults
	ufbx_error err;
	ufbx_scene *scene = ufbx_load_file(path, &opts, &err);
	FBXLog("load %s -> scene=%p", path, (void*)scene);
	if (!scene) return FALSE;
	FBXLog("nodes=%d", (int)scene->nodes.count);

	FBXImportContext ctx;
	ctx.options = importOptions;
	ctx.doc = doc;
	LoadRawFbxSmoothing(filename, ctx);
	ctx.nativeMultiUV = doc->GetMaxUVChannelNum() > 1;
	FBXLog("max UV channels reported=%d", doc->GetMaxUVChannelNum());
	{
		std::string p = path;
		size_t slash = p.find_last_of("\\/");
		ctx.fbxDir = (slash == std::string::npos) ? "." : p.substr(0, slash);
	}
	ctx.edgeStateUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
	if (ctx.edgeStateUid <= 0)
		ctx.edgeStateUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME, 1);
	ctx.authorNormalsUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME);
	if (ctx.authorNormalsUid <= 0)
		ctx.authorNormalsUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME, 1);
	ctx.maskFallbackUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_MASK_FALLBACK_NAME);
	if (ctx.maskFallbackUid <= 0)
		ctx.maskFallbackUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_MASK_FALLBACK_NAME, 1);
	ctx.sgMaskUid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
	if (ctx.sgMaskUid <= 0)
		ctx.sgMaskUid = doc->CreateFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME, sizeof(unsigned int));
	ctx.privateMetaUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_PRIVATE_UV_INFO);
	if (ctx.privateMetaUid <= 0)
		ctx.privateMetaUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_PRIVATE_UV_INFO, sizeof(PrivateUVInfo));
	ctx.primaryNameUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_PRIMARY_UV_NAME);
	if (ctx.primaryNameUid <= 0)
		ctx.primaryNameUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_PRIMARY_UV_NAME, sizeof(wchar_t) * 64);
	for (size_t mi = 0; mi < scene->meshes.count; mi++){
		ufbx_mesh *mesh = scene->meshes.data[mi];
		if (!mesh) continue;
		for (size_t fi = 0; fi < mesh->faces.count; fi++)
			ctx.maxFaceCorners = std::max(ctx.maxFaceCorners, mesh->faces.data[fi].num_indices);
	}
	if (scene->root_node){
		for (size_t ni = 0; ni < scene->root_node->children.count; ni++)
			ImportNode(ctx, scene->root_node->children.data[ni], 0);
	}
	FBXLog("imported_nodes=%d imported_meshes=%d docObjects=%d materials=%d uv_layers=%d textures=%d sg_islands=%d sg_faces=%d raw_mask_hits=%d raw_mask_misses=%d edge_state_explicit=%d edge_state_derived=%d author_normal_meshes=%d author_marker_stored=%d mask_fallback_meshes=%d",
	       ctx.nodeCount, ctx.meshCount, doc->GetObjectCount(), (int)ctx.materials.size(),
	       ctx.uvChannelCount, ctx.textureCount, ctx.sgIslandCount, ctx.sgFaceCount,
	       ctx.rawMaskHitCount, ctx.rawMaskMissCount,
	       ctx.edgeStateExplicitCount, ctx.edgeStateDerivedCount,
	       ctx.authorNormalMeshCount, ctx.authorMarkerStored, ctx.maskFallbackMeshCount);
	ufbx_free_scene(scene);
	return ctx.meshCount > 0 ? TRUE : FALSE;
}

//---------------------------------------------------------------------------
MQBasePlugin *GetPluginClass()
{
	static ImportFBXPlugin plugin;
	return &plugin;
}

BOOL APIENTRY DllMain(HINSTANCE hinstDLL, DWORD reason, LPVOID)
{
	return TRUE;
}
