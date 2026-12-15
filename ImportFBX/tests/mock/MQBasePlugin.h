#pragma once

#include <windows.h>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct MQPoint {
    float x, y, z;
    MQPoint(float x_ = 0, float y_ = 0, float z_ = 0) : x(x_), y(y_), z(z_) {}
};
struct MQAngle {
    float head, pich, bank;
    MQAngle(float h = 0, float p = 0, float b = 0) : head(h), pich(p), bank(b) {}
};
struct MQCoordinate {
    float u, v;
    MQCoordinate(float u_ = 0, float v_ = 0) : u(u_), v(v_) {}
};
struct MQColor {
    float r, g, b;
    MQColor(float r_ = 0, float g_ = 0, float b_ = 0) : r(r_), g(g_), b(b_) {}
};

#define MQOBJECT_NORMAL_FIX 1

class MQCObject {
public:
    std::string name;
    int depth = 0;
    int visible = 15;
    MQPoint translation;
    MQPoint scaling = MQPoint(1, 1, 1);
    MQAngle rotation;
    std::vector<MQPoint> vertices;
    std::vector<std::vector<int> > faces;
    std::map<std::pair<int, int>, MQPoint> fixedNormals;

    void SetName(const char *value) { name = value ? value : ""; }
    void SetDepth(int value) { depth = value; }
    void SetVisible(int value) { visible = value; }
    void SetTranslation(MQPoint value) { translation = value; }
    void SetScaling(MQPoint value) { scaling = value; }
    void SetRotation(MQAngle value) { rotation = value; }
    int AddVertex(MQPoint value) { vertices.push_back(value); return (int)vertices.size() - 1; }
    int AddFace(int count, const int *indices) {
        faces.push_back(std::vector<int>(indices, indices + count));
        return (int)faces.size() - 1;
    }
    void AllocFaceUserData(int) {}
    void SetFaceUserData(int, int, const void *) {}
    void SetFaceMaterial(int, int) {}
    void SetFaceCoordinate(int, int, MQCoordinate) {}
    void SetFaceEdgeCrease(int, int, float) {}
    void AllocUserData(int) {}
    void SetUserData(int, const void *) {}
    void UpdateNormal() {}
    void SetFaceVertexNormal(int face, int corner, int, MQPoint normal) {
        fixedNormals[std::make_pair(face, corner)] = normal;
    }
    bool ActivateUVChannel(UINT) { return false; }
    bool AddUVChannel(UINT) { return false; }
    void SetFaceChannelCoordinate(int, int, UINT, MQCoordinate) {}
};
typedef MQCObject *MQObject;

class MQCMaterial {
public:
    void SetName(const char *) {}
    void SetColor(MQColor) {}
    void SetAlpha(float) {}
    void SetTextureName(const wchar_t *) {}
    void SetMappingType(int) {}
    void SetTextureUVChannel(UINT) {}
    void SetAlphaName(const wchar_t *) {}
    void SetAlphaUVChannel(UINT) {}
    void SetBumpName(const wchar_t *) {}
    void SetBumpUVChannel(UINT) {}
};
typedef MQCMaterial *MQMaterial;

class MQCDocument {
public:
    std::vector<MQObject> objects;
    std::vector<MQMaterial> materials;
    int nextUserDataId = 1;

    UINT GetUVChannelID(const wchar_t *) { return 0; }
    int GetMaxUVChannelNum() { return 1; }
    int AddMaterial(MQMaterial material) { materials.push_back(material); return (int)materials.size() - 1; }
    int FindFaceUserData(DWORD, DWORD, const char *) { return -1; }
    int CreateFaceUserData(DWORD, DWORD, const char *, int) { return nextUserDataId++; }
    int FindObjectUserData(DWORD, DWORD, const char *) { return -1; }
    int CreateObjectUserData(DWORD, DWORD, const char *, int) { return nextUserDataId++; }
    int AddObject(MQObject object) { objects.push_back(object); return (int)objects.size() - 1; }
    int GetObjectCount() { return (int)objects.size(); }
    MQObject GetObject(int index) { return objects.at((size_t)index); }
};
typedef MQCDocument *MQDocument;

inline MQObject MQ_CreateObject() { return new MQCObject(); }
inline MQMaterial MQ_CreateMaterial() { return new MQCMaterial(); }

class MQBasePlugin {
public:
    virtual ~MQBasePlugin() {}
};
class MQImportPlugin : public MQBasePlugin {
public:
    virtual void GetPlugInID(DWORD *, DWORD *) = 0;
    virtual const char *GetPlugInName() = 0;
    virtual const char *EnumFileType(int) = 0;
    virtual const char *EnumFileExt(int) = 0;
    virtual BOOL ImportFile(int, const wchar_t *, MQDocument) = 0;
};
