#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <string>
#include <vector>
#include <stdint.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include "MQBasePlugin.h"

#define SG_PRODUCT 0x53473031
#define SG_PLUGIN  0x7C49A2E1
#define SG_IO_PLUGIN 0x7C49A2E2
#define SG_UDATA_NAME "sgmask"
#define SG_CLIPBOARD_MAGIC 0x31434d47u
#define SG_CLIPBOARD_VERSION 1u
#define SG_EDGE_STATE_NAME "edge_state"
#define SG_AUTHOR_NORMALS_NAME "author_normals"
#define SG_MASK_FALLBACK_NAME "sgmask_fallback"
#define SG_E2_MASK_MARKER "sg_e2_mask_present"
#define SG_E2_EDGE_MARKER "sg_e2_edge_present"
#define SG_PRIVATE_UV_INFO "uvmeta"
#define SG_PRIMARY_UV_NAME "primaryuv"
#define SG_PRIVATE_UV_FACE_PREFIX "uvset:"
#define SG_PRIVATE_UV_MAX 16

struct PrivateUVInfo {
	uint32_t count;
	uint32_t maxCorners;
	wchar_t names[SG_PRIVATE_UV_MAX][64];
};

static char HexValue(unsigned int v) { return "0123456789abcdef"[v & 15]; }
static void SGIOLog(const char *fmt, ...)
{
	FILE *fp = fopen("D:\\Mizuho\\sg_io.log", "a");
	if (!fp) return;
	va_list ap; va_start(ap, fmt); vfprintf(fp, fmt, ap); va_end(ap);
	fputc('\n', fp); fclose(fp);
}

static bool ParseHexByte(const std::string &s, size_t offset, unsigned char &value)
{
	if (offset + 2 > s.size()) return false;
	auto digit = [](char c) -> int {
		if (c >= '0' && c <= '9') return c - '0';
		if (c >= 'a' && c <= 'f') return c - 'a' + 10;
		if (c >= 'A' && c <= 'F') return c - 'A' + 10;
		return -1;
	};
	int hi = digit(s[offset]), lo = digit(s[offset+1]);
	if (hi < 0 || lo < 0) return false;
	value = (unsigned char)((hi << 4) | lo);
	return true;
}

static bool ParseHexU32(const std::string &s, size_t offset, uint32_t &value)
{
	if (offset + 8 > s.size()) return false;
	uint32_t v = 0;
	for (size_t i = 0; i < 8; ++i){
		char c = s[offset+i]; int d = (c >= '0' && c <= '9') ? c-'0' :
			((c >= 'a' && c <= 'f') ? c-'a'+10 : ((c >= 'A' && c <= 'F') ? c-'A'+10 : -1));
		if (d < 0) return false;
		v = (v << 4) | (uint32_t)d;
	}
	value = v; return true;
}

class SmoothingGroupIOPlugin : public MQStationPlugin
{
public:
	virtual void GetPlugInID(DWORD *Product, DWORD *ID) { *Product = SG_PRODUCT; *ID = SG_IO_PLUGIN; }
	virtual const char *GetPlugInName(void) { return "SmoothingGroup IO v1.6"; }
	virtual const wchar_t *EnumString(void) { return L"平滑组数据"; }
	virtual BOOL Initialize() { return TRUE; }
	virtual void Exit() {}
	virtual BOOL Activate(MQDocument, BOOL) { return FALSE; }
	virtual BOOL IsActivated(MQDocument) { return FALSE; }
	virtual bool ExecuteCallback(MQDocument, void*) { return true; }

	virtual bool OnUseClipboard(MQDocument doc, MQObject obj, CLIPBOARD_METHOD method, CLIPBOARD_PARAM& param)
	{
		if (method == CLIPBOARD_QUERY_COPY) return param.SelectedFaceCount > 0;
		if (doc == NULL || obj == NULL) return false;

		if (method == CLIPBOARD_COPY){
			int uid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
			int faceCount = obj->GetFaceCount();
			if (uid <= 0 || faceCount <= 0) return false;

			std::vector<std::pair<UINT,UINT> > sourceIDs;
			if (param.OrgFaceID != NULL) sourceIDs = param.MakeOrgFaceIDTable();
			bool useSourceIDs = sourceIDs.size() == (size_t)faceCount;
			if (param.OrgFaceID != NULL && !useSourceIDs)
				SGIOLog("WARN: clipboard source-face table size=%u does not match copied faces=%d; using copied object data", (unsigned int)sourceIDs.size(), faceCount);

			std::vector<uint32_t> payload((size_t)faceCount + 3, 0);
			payload[0] = SG_CLIPBOARD_MAGIC;
			payload[1] = SG_CLIPBOARD_VERSION;
			payload[2] = (uint32_t)faceCount;
			bool hasData = false;
			for (int fi = 0; fi < faceCount; fi++){
				MQObject source = obj;
				int sourceFace = fi;
				if (useSourceIDs){
					source = doc->GetObjectFromUniqueID((int)sourceIDs[fi].first);
					sourceFace = source != NULL ? source->GetFaceIndexFromUniqueID(sourceIDs[fi].second) : -1;
				}
				uint32_t mask = 0;
				if (source != NULL && sourceFace >= 0 && sourceFace < source->GetFaceCount() &&
					source->GetFaceUserData(uid, sourceFace, &mask)){
					hasData = true;
				}else if (source != obj && obj->GetFaceUserData(uid, fi, &mask)){
					// Compatibility fallback for a host that already copied face UserData.
					hasData = true;
				}
				payload[(size_t)fi + 3] = mask;
			}
			if (!hasData) return false;
			void *buffer = param.AllocBuffer(payload.size() * sizeof(uint32_t));
			if (buffer == NULL) return false;
			std::memcpy(buffer, payload.data(), payload.size() * sizeof(uint32_t));
			return true;
		}

		if (method == CLIPBOARD_PASTE){
			if (param.Buffer == NULL || param.BufferSize < 3 * sizeof(uint32_t)) return false;
			uint32_t header[3];
			std::memcpy(header, param.Buffer, sizeof(header));
			if (header[0] != SG_CLIPBOARD_MAGIC || header[1] != SG_CLIPBOARD_VERSION) return false;
			size_t faceCount = (size_t)header[2];
			size_t expectedSize = (faceCount + 3) * sizeof(uint32_t);
			if (expectedSize != param.BufferSize || faceCount != (size_t)obj->GetFaceCount()){
				SGIOLog("WARN: clipboard SG payload mismatch: stored_faces=%u pasted_faces=%d stored_bytes=%u buffer_bytes=%u",
					(unsigned int)faceCount, obj->GetFaceCount(), (unsigned int)expectedSize, (unsigned int)param.BufferSize);
				return false;
			}

			int uid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
			if (uid <= 0) uid = doc->CreateFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME, sizeof(uint32_t));
			if (uid <= 0 || !obj->AllocFaceUserData(uid)) return false;
			const unsigned char *bytes = static_cast<const unsigned char *>(param.Buffer);
			for (size_t fi = 0; fi < faceCount; fi++){
				uint32_t mask = 0;
				std::memcpy(&mask, bytes + (fi + 3) * sizeof(uint32_t), sizeof(uint32_t));
				obj->SetFaceUserData(uid, (int)fi, &mask);
			}
			int markerUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_E2_MASK_MARKER);
			if (markerUid <= 0) markerUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_E2_MASK_MARKER, 1);
			if (markerUid > 0){
				char enabled = 1;
				obj->AllocUserData(markerUid);
				obj->SetUserData(markerUid, &enabled);
			}
			return true;
		}
		return false;
	}

	virtual bool OnQueryInterpolate(MQDocument doc, MQObject dstobj, MQObject srcobj, INTERPOLATE_TYPE type, INTERPOLATE_REASON reason)
	{
		if (type != INTERPOLATE_APEX) return false;
		if (reason != INTERPOLATE_BY_MIRROR && reason != INTERPOLATE_BY_CLONE_OBJECT &&
			reason != INTERPOLATE_BY_MERGE_OBJECT && reason != INTERPOLATE_BY_OTHER) return false;
		if (doc == NULL || dstobj == NULL || srcobj == NULL) return false;
		if (doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME) <= 0) return false;
		m_InterpolationReason = reason;
		SGIOLog("INTERPOLATE_BEGIN reason=%d dst_obj=%u src_obj=%u", (int)reason,
			dstobj->GetUniqueID(), srcobj->GetUniqueID());
		return true;
	}

	virtual void OnInterpolateApexData(MQDocument doc, MQObject obj, int face, int apex, INTERPOLATE_APEX_PARAM *valarray, int valnum)
	{
		// SG is face data, not a blendable corner attribute. Write once per face.
		if (doc == NULL || obj == NULL || apex != 0 || valarray == NULL || valnum <= 0) return;
		if (face < 0 || face >= obj->GetFaceCount()) return;
		int uid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
		if (uid <= 0) return;

		uint32_t oldMask = 0;
		bool hadOldMask = obj->GetFaceUserData(uid, face, &oldMask) != FALSE;
		uint32_t mask = 0;
		bool haveMask = false;
		UINT targetFaceUID = obj->GetFaceUniqueID(face);

		// Welding can provide corners from several faces. The target face's own
		// authoritative value wins; unrelated faces must not arbitrate its SG.
		for (int i = 0; i < valnum && !haveMask; i++){
			MQObject source = valarray[i].obj;
			int sourceFace = valarray[i].face;
			if (source == NULL || sourceFace < 0 || sourceFace >= source->GetFaceCount()) continue;
			bool sameFace = false;
			if (source == obj){
				sameFace = (sourceFace == face);
				if (!sameFace && targetFaceUID != 0)
					sameFace = (source->GetFaceUniqueID(sourceFace) == targetFaceUID);
			}
			if (sameFace && source->GetFaceUserData(uid, sourceFace, &mask)) haveMask = true;
		}

		if (!haveMask){
			bool conflict = false;
			for (int i = 0; i < valnum; i++){
				MQObject source = valarray[i].obj;
				if (source == NULL) continue;
				int sourceFace = valarray[i].face;
				if (sourceFace < 0 || sourceFace >= source->GetFaceCount()) continue;
				uint32_t sourceMask = 0;
				if (!source->GetFaceUserData(uid, sourceFace, &sourceMask)){
					SGIOLog("INTERPOLATE_ABORT missing_source reason=%d obj=%u face=%d old=%08x",
						(int)m_InterpolationReason, obj->GetUniqueID(), face, oldMask);
					return;
				}
				if (!haveMask){
					mask = sourceMask;
					haveMask = true;
				}else if (mask != sourceMask){
					conflict = true;
					break;
				}
			}
			if (conflict){
				SGIOLog("INTERPOLATE_ABORT conflict reason=%d obj=%u face=%d old=%08x",
					(int)m_InterpolationReason, obj->GetUniqueID(), face, oldMask);
				return;
			}
		}
		if (!haveMask || !obj->AllocFaceUserData(uid)) return;
		obj->SetFaceUserData(uid, face, &mask);
		if (!hadOldMask || oldMask != mask){
			SGIOLog("INTERPOLATE_WRITE reason=%d obj=%u face=%d old=%08x new=%08x",
				(int)m_InterpolationReason, obj->GetUniqueID(), face, oldMask, mask);
		}

		int markerUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_E2_MASK_MARKER);
		if (markerUid <= 0) markerUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_E2_MASK_MARKER, 1);
		if (markerUid > 0){
			char enabled = 1;
			obj->AllocUserData(markerUid);
			obj->SetUserData(markerUid, &enabled);
		}
	}

	virtual void OnNewDocument(MQDocument doc, const char *filename, NEW_DOCUMENT_PARAM& param)
	{
		Restore(doc, param.elem, NULL, NULL);
	}

	virtual void OnInsertDocument(MQDocument doc, const char *filename, INSERT_DOCUMENT_PARAM& param)
	{
		Restore(doc, param.elem, param.srcdoc, &param);
	}

	virtual void OnSaveDocument(MQDocument doc, const char *filename, SAVE_DOCUMENT_PARAM& param)
	{
		// Face UID payloads require the host to serialize its unique-ID tables.
		param.bSaveUniqueID = TRUE;
		if (param.elem == NULL) return;
		SavePrimaryUV(doc, param.elem);
		SavePrivateUV(doc, param.elem);
		int numObj = doc->GetObjectCount();
		int edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
		if (edgeUid > 0){
			for (int oi = 0; oi < numObj; oi++){
				MQObject obj = doc->GetObject(oi);
				if (obj == NULL) continue;
				char enabled = 0;
				if (!obj->GetUserData(edgeUid, &enabled) || !enabled) continue;
				MQXmlElement child = param.elem->AddChildElement("EdgeState");
				char numbuf[16];
				sprintf(numbuf, "%d", oi);
				child->SetAttribute("obj", numbuf);
			}
		}
		// Persist provenance markers so a reopen does not have to guess:
		// author_normals (FIX are authored, not SG-derived) and sgmask_fallback
		// (groups were synthesized by boolean-island fallback, not original).
		{
			int authorUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME);
			int fallbackUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_MASK_FALLBACK_NAME);
			for (int oi = 0; oi < numObj; oi++){
				MQObject obj = doc->GetObject(oi);
				if (obj == NULL) continue;
				char enabled = 0;
				if (authorUid > 0 && obj->GetUserData(authorUid, &enabled) && enabled){
					MQXmlElement child = param.elem->AddChildElement("AuthorNormals");
					char numbuf[16]; sprintf(numbuf, "%d", oi);
					child->SetAttribute("obj", numbuf);
				}
				enabled = 0;
				if (fallbackUid > 0 && obj->GetUserData(fallbackUid, &enabled) && enabled){
					MQXmlElement child = param.elem->AddChildElement("MaskFallback");
					char numbuf[16]; sprintf(numbuf, "%d", oi);
					child->SetAttribute("obj", numbuf);
				}
			}
		}

		int uid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
		if (uid <= 0) return;
		static const char *hex = "0123456789abcdef";
		for (int oi = 0; oi < numObj; oi++){
			MQObject obj = doc->GetObject(oi);
			if (obj == NULL) continue;
			int nf = obj->GetFaceCount();
			if (nf == 0) continue;
			bool anyData = false;
			std::string data, uidata;
			data.reserve((size_t)nf * 8);
			uidata.reserve((size_t)nf * 16);
			for (int fi = 0; fi < nf; fi++){
				uint32_t mask = 0;
				if (obj->GetFacePointCount(fi) > 0 && obj->GetFaceUserData(uid, fi, &mask)) anyData = true;
				uint32_t faceUID = (uint32_t)obj->GetFaceUniqueID(fi);
				for (int k = 7; k >= 0; k--){
					data += hex[(mask >> (k * 4)) & 0xF];
					uidata += hex[(faceUID >> (k * 4)) & 0xF];
				}
				for (int k = 7; k >= 0; k--) uidata += hex[(mask >> (k * 4)) & 0xF];
			}
			if (!anyData) continue;
			MQXmlElement child = param.elem->AddChildElement("SG");
			char numbuf[16];
			sprintf(numbuf, "%d", oi);
			child->SetAttribute("obj", numbuf);
			sprintf(numbuf, "%d", nf);
			child->SetAttribute("faces", numbuf);
			child->SetAttribute("version", "2");
			child->SetAttribute("data", data.c_str());
			child->SetAttribute("uidata", uidata.c_str());
		}
	}

	virtual void OnSavePastDocument(MQDocument doc, const char *filename, SAVE_DOCUMENT_PARAM& param)
	{
		OnSaveDocument(doc, filename, param);
	}

private:
	INTERPOLATE_REASON m_InterpolationReason = INTERPOLATE_BY_OTHER;

	MQObject DestObject(MQDocument doc, MQDocument srcdoc, INSERT_DOCUMENT_PARAM *param, int index)
	{
		if (srcdoc == NULL || param == NULL) return doc->GetObject(index);
		MQObject src = srcdoc->GetObject(index);
		if (src == NULL) return NULL;
		return doc->GetObjectFromUniqueID((int)param->GetDestObjectID(src->GetUniqueID()));
	}

	void SavePrimaryUV(MQDocument doc, MQXmlElement elem)
	{
		int uid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_PRIMARY_UV_NAME);
		if (uid <= 0) return;
		for (int oi = 0; oi < doc->GetObjectCount(); oi++){
			MQObject obj = doc->GetObject(oi);
			wchar_t name[64] = {};
			if (obj == NULL || !obj->GetUserData(uid, name)) continue;
			name[63] = 0;
			if (!name[0]) continue;
			MQXmlElement child = elem->AddChildElement("PrimaryUV");
			char number[16]; sprintf(number, "%d", oi); child->SetAttribute("obj", number);
			std::string utf8 = MQEncoding::WideToUtf8(name);
			child->SetAttribute("name", utf8.c_str());
		}
	}

	void SavePrivateUV(MQDocument doc, MQXmlElement elem)
	{
		int metaUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_PRIVATE_UV_INFO);
		if (metaUid <= 0) return;
		for (int oi = 0; oi < doc->GetObjectCount(); oi++){
			MQObject obj = doc->GetObject(oi);
			PrivateUVInfo info = {};
			if (obj == NULL || !obj->GetUserData(metaUid, &info)) continue;
			if (info.count == 0 || info.count > SG_PRIVATE_UV_MAX || info.maxCorners == 0 || info.maxCorners > 4096){
				SGIOLog("WARN: skip invalid private UV metadata on object %d (count=%u maxCorners=%u)", oi, info.count, info.maxCorners);
				continue;
			}
			MQXmlElement objectElem = elem->AddChildElement("PrivateUV");
			char number[16]; sprintf(number, "%d", oi); objectElem->SetAttribute("obj", number);
			sprintf(number, "%u", info.maxCorners); objectElem->SetAttribute("maxCorners", number);
			size_t bytesPerFace = (size_t)info.maxCorners * 2 * sizeof(float);
			for (uint32_t pi = 0; pi < info.count && pi < SG_PRIVATE_UV_MAX; pi++){
				std::string name = MQEncoding::WideToUtf8(info.names[pi]);
				std::string identifier = SG_PRIVATE_UV_FACE_PREFIX + name;
				int uid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, identifier.c_str());
				if (uid <= 0) continue;
				std::vector<unsigned char> bytes(bytesPerFace, 0);
				std::string data;
				data.reserve(obj->GetFaceCount() * bytesPerFace * 2);
				for (int fi = 0; fi < obj->GetFaceCount(); fi++){
					std::fill(bytes.begin(), bytes.end(), 0);
					obj->GetFaceUserData(uid, fi, bytes.data());
					for (size_t bi = 0; bi < bytesPerFace; bi++){
						data += HexValue(bytes[bi] >> 4);
						data += HexValue(bytes[bi]);
					}
				}
				MQXmlElement uvElem = objectElem->AddChildElement("UVSet");
				uvElem->SetAttribute("name", name.c_str());
				uvElem->SetAttribute("data", data.c_str());
			}
		}
	}

	void RestorePrivateUV(MQDocument doc, MQXmlElement elem, MQDocument srcdoc, INSERT_DOCUMENT_PARAM *param)
	{
		int metaUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_PRIVATE_UV_INFO);
		if (metaUid <= 0) metaUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_PRIVATE_UV_INFO, sizeof(PrivateUVInfo));
		if (metaUid <= 0) return;
		for (MQXmlElement objectElem = elem->FirstChildElement("PrivateUV"); objectElem != NULL; objectElem = elem->NextChildElement("PrivateUV", objectElem)){
			int oi = atoi(objectElem->GetAttribute("obj").c_str());
			MQObject obj = DestObject(doc, srcdoc, param, oi);
			char *end = NULL;
			unsigned long parsedCorners = strtoul(objectElem->GetAttribute("maxCorners").c_str(), &end, 10);
			uint32_t maxCorners = (uint32_t)parsedCorners;
			if (obj == NULL || !end || *end != 0 || parsedCorners == 0 || parsedCorners > 4096) continue;
			PrivateUVInfo info = {}; info.maxCorners = maxCorners;
			size_t bytesPerFace = (size_t)maxCorners * 2 * sizeof(float);
			for (MQXmlElement uvElem = objectElem->FirstChildElement("UVSet"); uvElem != NULL && info.count < SG_PRIVATE_UV_MAX; uvElem = objectElem->NextChildElement("UVSet", uvElem)){
				std::string name = uvElem->GetAttribute("name");
				std::wstring wname = MQEncoding::Utf8ToWide(name.c_str());
				wcsncpy(info.names[info.count], wname.c_str(), 63);
				std::string identifier = SG_PRIVATE_UV_FACE_PREFIX + name;
				int uid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, identifier.c_str());
				if (uid <= 0) uid = doc->CreateFaceUserData(SG_PRODUCT, SG_PLUGIN, identifier.c_str(), (int)bytesPerFace);
				if (uid <= 0) continue;
				obj->AllocFaceUserData(uid);
				std::string data = uvElem->GetAttribute("data");
				std::vector<unsigned char> bytes(bytesPerFace, 0);
				int invalidFacePayloads = 0;
				int validFacePayloads = 0;
				for (int fi = 0; fi < obj->GetFaceCount(); fi++){
					std::fill(bytes.begin(), bytes.end(), 0);
					size_t offset = (size_t)fi * bytesPerFace * 2;
					bool valid = offset + bytesPerFace * 2 <= data.size();
					if (valid){
						for (size_t bi = 0; bi < bytesPerFace; bi++)
							if (!ParseHexByte(data, offset + bi*2, bytes[bi])) { valid = false; break; }
					}
					if (valid){
						obj->SetFaceUserData(uid, fi, bytes.data());
						validFacePayloads++;
					}else invalidFacePayloads++;
				}
				if (invalidFacePayloads) SGIOLog("WARN: private UV payload '%s' object %d has %d invalid/truncated faces; existing values preserved", name.c_str(), oi, invalidFacePayloads);
				if (validFacePayloads > 0) info.count++;
			}
			if (info.count > 0){ obj->AllocUserData(metaUid); obj->SetUserData(metaUid, &info); }
		}
	}

	bool RestoreSGMasks(MQObject obj, int uid, MQXmlElement child, int oi)
	{
		if (obj == NULL || uid <= 0 || child == NULL) return false;
		int nf = obj->GetFaceCount();
		if (nf <= 0) return false;
		std::string data = child->GetAttribute("data");
		std::string uidata = child->GetAttribute("uidata");
		std::string facesText = child->GetAttribute("faces");
		int storedFaces = -1;
		if (!facesText.empty()){
			char *end = NULL;
			unsigned long parsed = strtoul(facesText.c_str(), &end, 10);
			if (end != NULL && *end == 0 && parsed <= 0x7fffffffUL) storedFaces = (int)parsed;
		}else if (!uidata.empty() && uidata.size() % 16 == 0){
			storedFaces = (int)(uidata.size() / 16);
		}else if (!data.empty() && data.size() % 8 == 0){
			storedFaces = (int)(data.size() / 8);
		}

		std::vector<std::pair<int,uint32_t>> writes;
		std::vector<char> restored((size_t)nf, 0);
		int unmatchedUIDs = 0;
		bool uidValid = !uidata.empty() && storedFaces >= 0 && uidata.size() == (size_t)storedFaces * 16;
		if (!uidata.empty() && !uidValid)
			SGIOLog("WARN: SG object %d has invalid UID payload length; existing unmatched masks are preserved", oi);
		if (uidValid){
			std::vector<std::pair<uint32_t,uint32_t>> records((size_t)storedFaces);
			for (int i = 0; i < storedFaces && uidValid; i++){
				if (!ParseHexU32(uidata, (size_t)i * 16, records[i].first) ||
					!ParseHexU32(uidata, (size_t)i * 16 + 8, records[i].second)) uidValid = false;
			}
			if (!uidValid){
				SGIOLog("WARN: SG object %d has non-hex UID payload; existing unmatched masks are preserved", oi);
			}else{
				for (int i = 0; i < storedFaces; i++){
					int fi = obj->GetFaceIndexFromUniqueID((UINT)records[i].first);
					if (fi < 0 || fi >= nf || obj->GetFacePointCount(fi) == 0){
						unmatchedUIDs++;
						continue;
					}
					if (!restored[fi]){
						writes.push_back(std::make_pair(fi, records[i].second));
						restored[fi] = 1;
					}
				}
			}
		}

		// Legacy index data is a fallback only when the topology count matches.
		// Validate the complete payload before writing anything; never substitute zero.
		if (storedFaces == nf && data.size() == (size_t)nf * 8 && (uidata.empty() || writes.empty())){
			std::vector<uint32_t> masks((size_t)nf, 0);
			bool dataValid = true;
			for (int fi = 0; fi < nf; fi++)
				if (!ParseHexU32(data, (size_t)fi * 8, masks[fi])){ dataValid = false; break; }
			if (dataValid){
				for (int fi = 0; fi < nf; fi++){
					if (restored[fi] || obj->GetFacePointCount(fi) == 0) continue;
					writes.push_back(std::make_pair(fi, masks[fi]));
					restored[fi] = 1;
				}
			}else SGIOLog("WARN: SG object %d has invalid legacy masks; existing values are preserved", oi);
		}else if (writes.empty() || unmatchedUIDs > 0){
			SGIOLog("WARN: SG object %d payload/topology mismatch (stored=%d current=%d); unmatched values are preserved",
				oi, storedFaces, nf);
		}
		if (unmatchedUIDs > 0)
			SGIOLog("WARN: SG object %d has %d unmatched face UIDs; existing values are preserved", oi, unmatchedUIDs);
		if (writes.empty() || !obj->AllocFaceUserData(uid)) return false;
		for (const auto &write : writes)
			obj->SetFaceUserData(uid, write.first, &write.second);
		return true;
	}

	void Restore(MQDocument doc, MQXmlElement elem, MQDocument srcdoc, INSERT_DOCUMENT_PARAM *param)
	{
		int uid = doc->FindFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME);
		if (uid <= 0) uid = doc->CreateFaceUserData(SG_PRODUCT, SG_PLUGIN, SG_UDATA_NAME, sizeof(unsigned int));
		int edgeUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME);
		if (edgeUid <= 0) edgeUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_EDGE_STATE_NAME, 1);
		int maskMarkerUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_E2_MASK_MARKER);
		if (maskMarkerUid <= 0) maskMarkerUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_E2_MASK_MARKER, 1);
		int edgeMarkerUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_E2_EDGE_MARKER);
		if (edgeMarkerUid <= 0) edgeMarkerUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_E2_EDGE_MARKER, 1);
		if (elem == NULL) return;

		int primaryUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_PRIMARY_UV_NAME);
		if (primaryUid <= 0) primaryUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_PRIMARY_UV_NAME, sizeof(wchar_t) * 64);
		for (MQXmlElement child = elem->FirstChildElement("PrimaryUV"); child != NULL; child = elem->NextChildElement("PrimaryUV", child)){
			int oi = atoi(child->GetAttribute("obj").c_str());
			MQObject obj = DestObject(doc, srcdoc, param, oi);
			if (obj == NULL || primaryUid <= 0) continue;
			std::wstring name = MQEncoding::Utf8ToWide(child->GetAttribute("name").c_str());
			wchar_t storedName[64] = {};
			wcsncpy(storedName, name.c_str(), 63);
			obj->AllocUserData(primaryUid);
			obj->SetUserData(primaryUid, storedName);
		}
		for (MQXmlElement child = elem->FirstChildElement("EdgeState"); child != NULL; child = elem->NextChildElement("EdgeState", child)){
			int oi = atoi(child->GetAttribute("obj").c_str());
			MQObject obj = DestObject(doc, srcdoc, param, oi);
			if (obj == NULL || edgeUid <= 0) continue;
			obj->AllocUserData(edgeUid);
			char enabled = 1;
			obj->SetUserData(edgeUid, &enabled);
			if (edgeMarkerUid > 0){ obj->AllocUserData(edgeMarkerUid); obj->SetUserData(edgeMarkerUid, &enabled); }
		}
		{
			int authorUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME);
			if (authorUid <= 0) authorUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_AUTHOR_NORMALS_NAME, 1);
			int fallbackUid = doc->FindObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_MASK_FALLBACK_NAME);
			if (fallbackUid <= 0) fallbackUid = doc->CreateObjectUserData(SG_PRODUCT, SG_PLUGIN, SG_MASK_FALLBACK_NAME, 1);
			for (MQXmlElement child = elem->FirstChildElement("AuthorNormals"); child != NULL; child = elem->NextChildElement("AuthorNormals", child)){
				int oi = atoi(child->GetAttribute("obj").c_str());
				MQObject obj = DestObject(doc, srcdoc, param, oi);
				if (obj == NULL || authorUid <= 0) continue;
				obj->AllocUserData(authorUid);
				char enabled = 1; obj->SetUserData(authorUid, &enabled);
			}
			for (MQXmlElement child = elem->FirstChildElement("MaskFallback"); child != NULL; child = elem->NextChildElement("MaskFallback", child)){
				int oi = atoi(child->GetAttribute("obj").c_str());
				MQObject obj = DestObject(doc, srcdoc, param, oi);
				if (obj == NULL || fallbackUid <= 0) continue;
				obj->AllocUserData(fallbackUid);
				char enabled = 1; obj->SetUserData(fallbackUid, &enabled);
			}
		}
		for (MQXmlElement child = elem->FirstChildElement("SG"); child != NULL; child = elem->NextChildElement("SG", child)){
			int oi = atoi(child->GetAttribute("obj").c_str());
			MQObject obj = DestObject(doc, srcdoc, param, oi);
			if (obj == NULL || uid <= 0) continue;
			if (RestoreSGMasks(obj, uid, child, oi) && maskMarkerUid > 0){
				char enabled = 1;
				obj->AllocUserData(maskMarkerUid);
				obj->SetUserData(maskMarkerUid, &enabled);
			}
		}
		RestorePrivateUV(doc, elem, srcdoc, param);
	}
};

MQBasePlugin *GetPluginClass()
{
	static SmoothingGroupIOPlugin plugin;
	return &plugin;
}

BOOL APIENTRY DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
