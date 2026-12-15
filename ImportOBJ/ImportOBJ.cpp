#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#include <vector>
#include <map>
#include <fstream>
#include <stdio.h>
#include <sstream>
#include <algorithm>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include <stdarg.h>
#include "MQBasePlugin.h"

#define SG_PRODUCT 0x53473031
#define SG_PLUGIN  0x7C49A2E1
#define SG_UDATA_NAME "sgmask"
#define SG_EDGE_STATE_NAME "edge_state"

static void OBJImportLog(const char *fmt, ...)
{
	FILE *fp = fopen("D:\\Mizuho\\obj_import.log", "a");
	if (!fp) return;
	va_list ap; va_start(ap, fmt); vfprintf(fp, fmt, ap); va_end(ap);
	fputc('\n', fp); fclose(fp);
}

static bool ParseObjInt(const std::string &s, int &value)
{
	if (s.empty()) return false;
	char *end = NULL;
	long v = strtol(s.c_str(), &end, 10);
	if (!end || *end != 0 || v < -2147483647L || v > 2147483647L) return false;
	value = (int)v;
	return value != 0;
}

static bool ParseStrictInt(const std::string &s, int &value)
{
	if (s.empty()) return false;
	char *end = NULL; long v = strtol(s.c_str(), &end, 10);
	if (!end || *end != 0 || v < -2147483647L || v > 2147483647L) return false;
	value = (int)v; return true;
}

static int ObjIndex(int index, int count)
{
	if (index > 0) return index - 1;
	if (index < 0) return count + index;
	return -1;
}

struct ObjCorner { int vertex, uv, normal; bool hasUV, hasNormal; };

static bool ParseCorner(const std::string &text, ObjCorner &out)
{
	std::string fields[3];
	size_t a = text.find('/');
	if (a == std::string::npos) fields[0] = text;
	else {
		fields[0] = text.substr(0, a);
		size_t b = text.find('/', a + 1);
		if (b == std::string::npos) fields[1] = text.substr(a + 1);
		else {
			fields[1] = text.substr(a + 1, b - a - 1);
			fields[2] = text.substr(b + 1);
			if (fields[2].find('/') != std::string::npos) return false;
		}
	}
	out.vertex = out.uv = out.normal = 0;
	out.hasUV = !fields[1].empty();
	out.hasNormal = !fields[2].empty();
	if (!ParseObjInt(fields[0], out.vertex)) return false;
	if (out.hasUV && !ParseObjInt(fields[1], out.uv)) return false;
	if (out.hasNormal && !ParseObjInt(fields[2], out.normal)) return false;
	return true;
}

static MQPoint NormalizeObjNormal(const MQPoint &p)
{
	float len = sqrtf(p.x*p.x + p.y*p.y + p.z*p.z);
	if (len > 1e-20f) return MQPoint(p.x/len,p.y/len,p.z/len);
	return MQPoint(0,0,0);
}

class ImportOBJPlugin : public MQImportPlugin
{
public:
	virtual void GetPlugInID(DWORD *Product, DWORD *ID) { *Product = 0x4F424A49; *ID = 0x3C5A1107; }
	virtual const char *GetPlugInName(void) { return "OBJ Import (SG masks, sharp edges, corner normals) v1.1"; }
	virtual const char *EnumFileType(int index) { return index == 0 ? "OBJ" : NULL; }
	virtual const char *EnumFileExt(int index) { return index == 0 ? "obj" : NULL; }
	virtual BOOL ImportFile(int index, const wchar_t *filename, MQDocument doc);
};

struct OBJFaceNormals {
	int face;
	std::vector<MQPoint> values;
	std::vector<char> valid;
};

BOOL ImportOBJPlugin::ImportFile(int, const wchar_t *filename, MQDocument doc)
{
	std::ifstream input(filename, std::ios::in | std::ios::binary);
	if (!input || !doc) return FALSE;
	std::vector<MQPoint> positions;
	std::vector<MQCoordinate> texcoords;
	std::vector<MQPoint> normals;
	int sgUid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
	if (sgUid <= 0) sgUid = doc->CreateFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME, sizeof(unsigned int));
	int edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
	if (edgeUid <= 0) edgeUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME, 1);
	if (sgUid <= 0) return FALSE;

	MQObject obj = NULL;
	std::map<int,int> vertexMap;
	std::vector<OBJFaceNormals> explicitNormals;
	std::string objectName = "object", groupName;
	unsigned int currentMask = 0, pendingMask = 0;
	bool smoothingSpecified = false;
	bool pendingMaskValid = false, pendingSharpValid = false;
	std::vector<int> pendingSharp;
	std::map<std::string,unsigned int> smoothingBits;
	unsigned int usedSmoothingBits = 0;
	int importedObjects = 0, importedFaces = 0;
	int invalidFaces = 0, unsupportedGroups = 0, invalidSharpMetadata = 0;

	auto combinedName = [&]() -> std::string {
		if (groupName.empty()) return objectName;
		return objectName + "__" + groupName;
	};
	auto finishObject = [&]() {
		if (obj && obj->GetFaceCount() > 0){
			// Generate defaults first, then reapply explicit per-corner vn values.
			obj->UpdateNormal();
			for (const OBJFaceNormals &entry : explicitNormals)
				for (size_t ci = 0; ci < entry.values.size(); ++ci)
					if (entry.valid[ci]) obj->SetFaceVertexNormal(entry.face, (int)ci, MQOBJECT_NORMAL_FIX, entry.values[ci]);
			obj->UpdateNormal(); // notify MQ after applying fixed corner normals
			doc->AddObject(obj);
			importedObjects++;
		}else if (obj) obj->DeleteThis();
		obj = NULL; vertexMap.clear(); explicitNormals.clear();
	};
	auto startObject = [&]() {
		if (obj) finishObject();
		obj = MQ_CreateObject();
		if (obj){ std::string name = combinedName(); obj->SetName(name.c_str()); obj->SetVisible(15); }
	};
	auto ensureObject = [&]() { if (!obj) startObject(); };

	std::string line;
	bool firstLine = true;
	while (std::getline(input, line)){
		if (firstLine){
			firstLine = false;
			if (line.size() >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF) line.erase(0,3);
		}
		size_t first = line.find_first_not_of(" \t\r");
		if (first == std::string::npos) continue;
		std::string trimmed = line.substr(first);
		if (trimmed[0] == '#'){
			std::istringstream comment(trimmed.substr(1));
			std::string tag; comment >> tag;
			if (tag == "mq_sg_mask"){
				std::string value; comment >> value;
				try {
					size_t used = 0;
					unsigned long v = std::stoul(value, &used, 0);
					if (used == value.size() && v <= 0xFFFFFFFFul){ pendingMask = (uint32_t)v; pendingMaskValid = true; }
					else pendingMaskValid = false;
				} catch (...) { pendingMaskValid = false; }
			}else if (tag == "mq_edge_sharp"){
				pendingSharp.clear(); pendingSharpValid = true;
				std::string edgeToken;
				while (comment >> edgeToken){ int edge = -1; if (!ParseStrictInt(edgeToken, edge) || edge < 0){ pendingSharpValid = false; break; } pendingSharp.push_back(edge); }
				if (!pendingSharpValid){ pendingSharp.clear(); invalidSharpMetadata++; }
			}
			continue;
		}
		// Ordinary inline comments must not become bogus face corner tokens.
		size_t hash = line.find('#');
		if (hash != std::string::npos) line.erase(hash);
		std::istringstream stream(line);
		std::string keyword; stream >> keyword;
		if (keyword.empty()) continue;
		if (keyword == "v"){
			double x=0,y=0,z=0,w=1; if (!(stream>>x>>y>>z)) continue;
			if (stream>>w){ if (fabs(w)>1e-20){ x/=w; y/=w; z/=w; } }
			positions.push_back(MQPoint((float)x,(float)y,(float)z)); continue;
		}
		if (keyword == "vt"){
			double u=0,v=0; if (!(stream>>u)) continue;
			if (!(stream>>v)) v=0.0; // OBJ permits a one-component vt
			texcoords.push_back(MQCoordinate((float)u,(float)v)); continue;
		}
		if (keyword == "vn"){
			double x=0,y=0,z=0; if (!(stream>>x>>y>>z)) continue;
			normals.push_back(NormalizeObjNormal(MQPoint((float)x,(float)y,(float)z))); continue;
		}
		if (keyword == "o"){
			std::getline(stream, objectName);
			while (!objectName.empty() && (objectName[0]==' '||objectName[0]=='\t')) objectName.erase(0,1);
			if (objectName.empty()) objectName = "object";
			groupName.clear(); if (obj) finishObject();
			pendingMaskValid = false; pendingSharpValid = false; pendingSharp.clear(); continue;
		}
		if (keyword == "g"){
			std::string part, joined;
			while (stream >> part){ if (!joined.empty()) joined += "+"; joined += part; }
			if (joined != groupName){
				if (obj && obj->GetFaceCount() > 0) finishObject();
				pendingMaskValid = false; pendingSharpValid = false; pendingSharp.clear();
				groupName = joined;
				if (obj){ std::string name=combinedName(); obj->SetName(name.c_str()); }
			}
			continue;
		}
		if (keyword == "s"){
			smoothingSpecified = true;
			std::string value; stream >> value;
			if (value.empty() || value == "off" || value == "0") currentMask = 0;
			else {
				if (value == "on") value = "1";
				char *end = NULL; long numeric = strtol(value.c_str(), &end, 10);
				if (end && *end == 0){
					if (numeric >= 1 && numeric <= 32){ currentMask = (uint32_t)1u << (unsigned)(numeric - 1); usedSmoothingBits |= currentMask; }
					else { currentMask = 0; unsupportedGroups++; }
				}else{
					auto it = smoothingBits.find(value);
					if (it == smoothingBits.end()){
						unsigned int bit = 0;
						while (bit < 32 && (usedSmoothingBits & (1u << bit))) bit++;
						if (bit < 32){ unsigned int mask = 1u << bit; usedSmoothingBits |= mask; it = smoothingBits.insert(std::make_pair(value,mask)).first; }
					}
					currentMask = it == smoothingBits.end() ? 0u : it->second;
					if (it == smoothingBits.end()) unsupportedGroups++;
				}
			}
			continue;
		}
		if (keyword != "f") continue;
		const bool faceHasPendingMask = pendingMaskValid;
		const uint32_t facePendingMask = pendingMask;
		const bool faceHasPendingSharp = pendingSharpValid;
		const std::vector<int> facePendingSharp = pendingSharp;
		pendingMaskValid = false; pendingSharpValid = false; pendingSharp.clear();
		ensureObject(); if (!obj) { invalidFaces++; continue; }
		std::vector<ObjCorner> corners; std::string token; bool valid = true;
		while (stream >> token){
			ObjCorner c; if (!ParseCorner(token,c)){ valid=false; break; }
			c.vertex = ObjIndex(c.vertex,(int)positions.size());
			if (c.hasUV) c.uv = ObjIndex(c.uv,(int)texcoords.size()); else c.uv = -1;
			if (c.hasNormal) c.normal = ObjIndex(c.normal,(int)normals.size()); else c.normal = -1;
			if (c.vertex < 0 || c.vertex >= (int)positions.size() ||
				(c.hasUV && (c.uv < 0 || c.uv >= (int)texcoords.size())) ||
				(c.hasNormal && (c.normal < 0 || c.normal >= (int)normals.size()))){ valid=false; break; }
			corners.push_back(c);
		}
		if (!valid || corners.size() < 3) { invalidFaces++; continue; }
		std::vector<int> faceVertices; faceVertices.reserve(corners.size());
		for (const ObjCorner &c : corners){
			auto found = vertexMap.find(c.vertex);
			if (found == vertexMap.end()){
				int local = obj->AddVertex(positions[c.vertex]);
				if (local < 0){ valid = false; break; }
				found = vertexMap.insert(std::make_pair(c.vertex,local)).first;
			}
			faceVertices.push_back(found->second);
		}
		if (!valid || faceVertices.size() != corners.size()){ invalidFaces++; continue; }
		std::reverse(faceVertices.begin(),faceVertices.end());
		int face = obj->AddFace((int)faceVertices.size(),faceVertices.data());
		if (face < 0) { invalidFaces++; continue; }
		importedFaces++;
		bool hasMaskData = faceHasPendingMask || smoothingSpecified;
		if (hasMaskData){
			obj->AllocFaceUserData(sgUid);
			unsigned int mask = faceHasPendingMask ? facePendingMask : currentMask;
			obj->SetFaceUserData(sgUid,face,&mask);
		}
		OBJFaceNormals normalEntry; normalEntry.face=face;
		normalEntry.values.resize(corners.size(),MQPoint(0,0,0)); normalEntry.valid.resize(corners.size(),0);
		for (size_t i=0;i<corners.size();i++){
			const ObjCorner &c=corners[i]; int mqCorner=(int)corners.size()-1-(int)i;
			if (c.uv >= 0) obj->SetFaceCoordinate(face,mqCorner,texcoords[c.uv]);
			if (c.normal >= 0){
				const MQPoint &normal = normals[c.normal];
				float length2 = normal.x*normal.x + normal.y*normal.y + normal.z*normal.z;
				if (length2 > 1e-20f){ normalEntry.values[mqCorner]=normal; normalEntry.valid[mqCorner]=1; }
			}
		}
		explicitNormals.push_back(normalEntry);
		if (faceHasPendingSharp){
			int n=(int)corners.size(); bool allEdgesValid=true;
			for (int mqEdge : facePendingSharp) if (mqEdge < 0 || mqEdge >= n){ allEdgesValid=false; break; }
			if (!allEdgesValid) invalidSharpMetadata++;
			else{
				if (edgeUid > 0){ obj->AllocUserData(edgeUid); char enabled=1; obj->SetUserData(edgeUid,&enabled); }
				for (int mqEdge : facePendingSharp){
					// Legacy mq_edge_sharp numbers are Metasequoia source-face edge indices.
					// Do not reinterpret them as reversed OBJ edge indices.
					obj->SetFaceEdgeCrease(face,mqEdge,1.0f);
				}
			}
		}
	}
	finishObject();
	OBJImportLog("objects=%d faces=%d invalid_faces=%d unsupported_smoothing_groups=%d invalid_sharp_metadata=%d", importedObjects, importedFaces, invalidFaces, unsupportedGroups, invalidSharpMetadata);
	return importedObjects > 0 && importedFaces > 0 ? TRUE : FALSE;
}

MQBasePlugin *GetPluginClass() { static ImportOBJPlugin plugin; return &plugin; }
BOOL APIENTRY DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
