#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <queue>
#include <set>
#include <vector>
#include "MQBasePlugin.h"

namespace MizugiNative {

struct Face {
    int object;
    int face;
    bool operator<(const Face &other) const { return object != other.object ? object < other.object : face < other.face; }
};

struct Edge {
    int object;
    int face;
    int line;
    bool operator<(const Edge &other) const
    {
        if (object != other.object) return object < other.object;
        return face != other.face ? face < other.face : line < other.line;
    }
};

struct Options {
    bool sameMaterial = false;
    bool alongCrease = false;
    bool cullBackfaces = false;
    float joinAngle = 0;
    float brushRadius = 24;
};

inline MQPoint FaceCenter(MQObject obj, int face)
{
    int count = obj->GetFacePointCount(face);
    MQPoint center(0, 0, 0);
    if (count <= 0) return center;
    std::vector<int> vertices(count);
    obj->GetFacePointArray(face, vertices.data());
    for (int vertex : vertices) center += obj->GetVertex(vertex);
    return center * (1.0f / count);
}

inline MQPoint FaceNormal(MQObject obj, int face)
{
    int count = obj->GetFacePointCount(face);
    if (count < 3) return MQPoint(0, 0, 0);
    std::vector<int> vertices(count);
    obj->GetFacePointArray(face, vertices.data());
    double x = 0, y = 0, z = 0;
    for (int i = 0; i < count; ++i) {
        MQPoint a = obj->GetVertex(vertices[i]);
        MQPoint b = obj->GetVertex(vertices[(i + 1) % count]);
        x += double(a.y - b.y) * (a.z + b.z);
        y += double(a.z - b.z) * (a.x + b.x);
        z += double(a.x - b.x) * (a.y + b.y);
    }
    double length = std::sqrt(x*x + y*y + z*z);
    return length > 1e-20 ? MQPoint(float(x/length), float(y/length), float(z/length)) : MQPoint(0, 0, 0);
}

inline bool FaceFront(MQScene scene, MQObject obj, int face)
{
    int count = obj->GetFacePointCount(face);
    if (count < 3) return false;
    std::vector<int> vertices(count);
    obj->GetFacePointArray(face, vertices.data());
    MQPoint first = scene->Convert3DToScreen(obj->GetVertex(vertices[0]));
    MQPoint second = scene->Convert3DToScreen(obj->GetVertex(vertices[1]));
    if (first.z <= 0 || second.z <= 0) return false;
    for (int i = 2; i < count; ++i) {
        MQPoint third = scene->Convert3DToScreen(obj->GetVertex(vertices[i]));
        if (third.z <= 0) return false;
        if ((second.x-first.x)*(third.y-second.y) - (second.y-first.y)*(third.x-second.x) > 0) return true;
    }
    return false;
}

inline float Dot(const MQPoint &a, const MQPoint &b)
{
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

inline bool SharesVertex(MQObject obj, int a, int b)
{
    int an = obj->GetFacePointCount(a), bn = obj->GetFacePointCount(b);
    std::vector<int> av(an), bv(bn);
    obj->GetFacePointArray(a, av.data());
    obj->GetFacePointArray(b, bv.data());
    std::set<int> vertices(av.begin(), av.end());
    for (int vertex : bv) if (vertices.count(vertex)) return true;
    return false;
}

inline bool SharesCrease(MQObject obj, int a, int b)
{
    int an = obj->GetFacePointCount(a), bn = obj->GetFacePointCount(b);
    std::vector<int> av(an), bv(bn);
    obj->GetFacePointArray(a, av.data());
    obj->GetFacePointArray(b, bv.data());
    std::map<std::pair<int,int>, bool> edges;
    for (int i = 0; i < an; ++i) {
        int x = av[i], y = av[(i+1)%an];
        if (x > y) std::swap(x, y);
        edges[std::make_pair(x,y)] = obj->GetFaceEdgeCrease(a, i) > 0;
    }
    for (int i = 0; i < bn; ++i) {
        int x = bv[i], y = bv[(i+1)%bn];
        if (x > y) std::swap(x, y);
        auto found = edges.find(std::make_pair(x,y));
        if (found != edges.end() && (found->second || obj->GetFaceEdgeCrease(b, i) > 0)) return true;
    }
    return false;
}

inline std::vector<Face> AdjacentFaces(MQDocument doc, int object, int face, const Options &options)
{
    std::vector<Face> result;
    MQObject obj = doc->GetObject(object);
    if (!obj) return result;
    int material = obj->GetFaceMaterial(face);
    MQPoint normal = options.joinAngle > 0 ? FaceNormal(obj, face) : MQPoint(0, 0, 0);
    float threshold = std::cos(options.joinAngle * 3.141592653589793f / 180.0f);
    int count = obj->GetFaceCount();
    for (int fi = 0; fi < count; ++fi) {
        if (fi == face || obj->GetFacePointCount(fi) < 3) continue;
        if (options.sameMaterial && obj->GetFaceMaterial(fi) != material) continue;
        if (!SharesVertex(obj, face, fi)) continue;
        if (options.joinAngle > 0 && Dot(normal, FaceNormal(obj, fi)) < threshold) continue;
        if (options.alongCrease && !SharesCrease(obj, face, fi)) continue;
        result.push_back(Face{object, fi});
    }
    return result;
}

inline std::vector<Face> JoinFaces(MQDocument doc, int object, int face, const Options &options)
{
    std::vector<Face> result;
    std::set<int> visited;
    std::queue<int> pending;
    visited.insert(face);
    pending.push(face);
    while (!pending.empty()) {
        int current = pending.front();
        pending.pop();
        result.push_back(Face{object, current});
        for (const Face &next : AdjacentFaces(doc, object, current, options)) {
            if (visited.insert(next.face).second) pending.push(next.face);
        }
    }
    return result;
}

inline std::vector<Face> GrowFaces(MQDocument doc, int object, int face, const Options &options)
{
    return AdjacentFaces(doc, object, face, options);
}

inline std::vector<Face> RouteFaces(MQDocument doc, int object, int start, int goal, const Options &options)
{
    std::vector<Face> result;
    if (start == goal) {
        result.push_back(Face{object, start});
        return result;
    }
    std::map<int,int> parent;
    std::queue<int> pending;
    parent[start] = -1;
    pending.push(start);
    bool found = false;
    while (!pending.empty() && !found) {
        int current = pending.front();
        pending.pop();
        for (const Face &next : AdjacentFaces(doc, object, current, options)) {
            if (parent.count(next.face)) continue;
            parent[next.face] = current;
            if (next.face == goal) {
                found = true;
                break;
            }
            pending.push(next.face);
        }
    }
    if (!found) return result;
    for (int current = goal; current >= 0; current = parent[current]) result.push_back(Face{object, current});
    std::reverse(result.begin(), result.end());
    return result;
}

inline bool OppositeFace(MQObject obj, int face, int line, int &other, int &otherLine)
{
    int count = obj->GetFacePointCount(face);
    if (line < 0 || line >= count) return false;
    std::vector<int> vertices(count);
    obj->GetFacePointArray(face, vertices.data());
    int a = vertices[line], b = vertices[(line+1)%count];
    int faceCount = obj->GetFaceCount();
    for (int fi = 0; fi < faceCount; ++fi) {
        if (fi == face) continue;
        int n = obj->GetFacePointCount(fi);
        if (n < 3) continue;
        std::vector<int> candidate(n);
        obj->GetFacePointArray(fi, candidate.data());
        for (int i = 0; i < n; ++i) {
            if ((candidate[i] == a && candidate[(i+1)%n] == b) || (candidate[i] == b && candidate[(i+1)%n] == a)) {
                other = fi;
                otherLine = i;
                return true;
            }
        }
    }
    return false;
}

inline void BeltStrip(MQDocument doc, int object, int face, int line, std::vector<Face> &faces, std::vector<Edge> &edges)
{
    MQObject obj = doc->GetObject(object);
    if (!obj) return;
    int count = obj->GetFacePointCount(face);
    if (count < 3 || line < 0 || line >= count) return;
    std::set<Face> faceSeen;
    std::set<Edge> edgeSeen;
    std::queue<Edge> pending;
    pending.push(Edge{object, face, line});
    if (count == 4) pending.push(Edge{object, face, (line+2)%4});
    while (!pending.empty()) {
        Edge current = pending.front();
        pending.pop();
        if (!edgeSeen.insert(current).second) continue;
        edges.push_back(current);
        if (faceSeen.insert(Face{object,current.face}).second) faces.push_back(Face{object,current.face});
        int next, nextLine;
        if (!OppositeFace(obj, current.face, current.line, next, nextLine)) continue;
        if (obj->GetFacePointCount(next) != 4) continue;
        pending.push(Edge{object, next, (nextLine+2)%4});
    }
}

inline std::vector<Face> BrushFaces(MQDocument doc, MQScene scene, POINT center, float radius, bool currentOnly, bool frontOnly = false)
{
    std::vector<Face> result;
    int current = doc->GetCurrentObjectIndex();
    int objects = doc->GetObjectCount();
    for (int oi = 0; oi < objects; ++oi) {
        MQObject obj = doc->GetObject(oi);
        if (!obj || !obj->GetVisible() || obj->GetLocking()) continue;
        if (currentOnly && oi != current) continue;
        int faces = obj->GetFaceCount();
        for (int fi = 0; fi < faces; ++fi) {
            if (obj->GetFacePointCount(fi) < 3) continue;
            if (frontOnly && !FaceFront(scene, obj, fi)) continue;
            MQPoint point = scene->Convert3DToScreen(FaceCenter(obj, fi));
            if (point == MQPoint(0, 0, 0) || point.z <= 0) continue;
            double dx = point.x-center.x, dy = point.y-center.y;
            if (dx*dx+dy*dy <= double(radius)*radius) result.push_back(Face{oi,fi});
        }
    }
    return result;
}

}
