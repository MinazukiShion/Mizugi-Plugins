#include "UVAlgorithms.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>

namespace MizugiUV {
namespace {

const double PI = 3.14159265358979323846;

struct EdgeUse {
    int face = -1;
    int corner = -1;
};

struct Placement {
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
    bool rotated = false;
};

struct PackItem {
    int island = -1;
    double width = 0;
    double height = 0;
    double area = 0;
    int firstFace = -1;
};

struct Rect {
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
};

using EdgeKey = std::pair<int, int>;

EdgeKey MakeEdge(int a, int b)
{
    return std::minmax(a, b);
}

bool Finite(const Vec2 &value)
{
    return std::isfinite(value.x) && std::isfinite(value.y);
}

bool ValidUVFace(const Face &face)
{
    return face.vertices.size() >= 3 && face.uv.size() == face.vertices.size() &&
        std::all_of(face.uv.begin(), face.uv.end(), Finite);
}

bool Selected(const Face &face, const std::set<int> &selection)
{
    return selection.empty() || selection.find(face.index) != selection.end();
}

bool SameUV(const Vec2 &a, const Vec2 &b, double weld)
{
    return std::abs(a.x - b.x) <= weld && std::abs(a.y - b.y) <= weld;
}

bool SameEdgeUV(const Face &a, int cornerA, const Face &b, int cornerB, double weld)
{
    int nextA = (cornerA + 1) % int(a.uv.size());
    int nextB = (cornerB + 1) % int(b.uv.size());
    return (SameUV(a.uv[cornerA], b.uv[cornerB], weld) && SameUV(a.uv[nextA], b.uv[nextB], weld)) ||
        (SameUV(a.uv[cornerA], b.uv[nextB], weld) && SameUV(a.uv[nextA], b.uv[cornerB], weld));
}

Vec2 Minimum(const Vec2 &a, const Vec2 &b)
{
    return Vec2{std::min(a.x, b.x), std::min(a.y, b.y)};
}

Vec2 Maximum(const Vec2 &a, const Vec2 &b)
{
    return Vec2{std::max(a.x, b.x), std::max(a.y, b.y)};
}

void Include(Island &island, const Face &face)
{
    for (const Vec2 &uv : face.uv) {
        island.minimum = Minimum(island.minimum, uv);
        island.maximum = Maximum(island.maximum, uv);
    }
}

Vec3 Subtract(const Vec3 &a, const Vec3 &b)
{
    return Vec3{a.x - b.x, a.y - b.y, a.z - b.z};
}

double Dot(const Vec3 &a, const Vec3 &b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Cross(const Vec3 &a, const Vec3 &b)
{
    return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 NormalizeVector(const Vec3 &value)
{
    double length = std::sqrt(Dot(value, value));
    if (length <= 1e-20) return Vec3{};
    return Vec3{value.x / length, value.y / length, value.z / length};
}

Vec3 FaceNormal(const Face &face)
{
    Vec3 normal;
    for (size_t i = 0; i < face.positions.size(); ++i) {
        const Vec3 &a = face.positions[i];
        const Vec3 &b = face.positions[(i + 1) % face.positions.size()];
        normal.x += (a.y - b.y) * (a.z + b.z);
        normal.y += (a.z - b.z) * (a.x + b.x);
        normal.z += (a.x - b.x) * (a.y + b.y);
    }
    return NormalizeVector(normal);
}

bool Intersects(const Rect &a, const Rect &b)
{
    return a.x < b.x + b.width && a.x + a.width > b.x &&
        a.y < b.y + b.height && a.y + a.height > b.y;
}

bool Contains(const Rect &outer, const Rect &inner)
{
    const double epsilon = 1e-12;
    return inner.x >= outer.x - epsilon && inner.y >= outer.y - epsilon &&
        inner.x + inner.width <= outer.x + outer.width + epsilon &&
        inner.y + inner.height <= outer.y + outer.height + epsilon;
}

void SplitFreeRects(std::vector<Rect> &freeRects, const Rect &placed)
{
    std::vector<Rect> split;
    for (const Rect &free : freeRects) {
        if (!Intersects(free, placed)) {
            split.push_back(free);
            continue;
        }
        double right = free.x + free.width;
        double top = free.y + free.height;
        double placedRight = placed.x + placed.width;
        double placedTop = placed.y + placed.height;
        if (placed.x > free.x) split.push_back(Rect{free.x, free.y, placed.x - free.x, free.height});
        if (placedRight < right) split.push_back(Rect{placedRight, free.y, right - placedRight, free.height});
        if (placed.y > free.y) split.push_back(Rect{free.x, free.y, free.width, placed.y - free.y});
        if (placedTop < top) split.push_back(Rect{free.x, placedTop, free.width, top - placedTop});
    }
    freeRects.swap(split);
    for (size_t i = 0; i < freeRects.size();) {
        if (freeRects[i].width <= 1e-14 || freeRects[i].height <= 1e-14) {
            freeRects.erase(freeRects.begin() + i);
            continue;
        }
        bool contained = false;
        for (size_t j = 0; j < freeRects.size() && !contained; ++j) {
            if (i != j && Contains(freeRects[j], freeRects[i])) contained = true;
        }
        if (contained) freeRects.erase(freeRects.begin() + i);
        else ++i;
    }
}

bool TryPack(const std::vector<PackItem> &items, const std::vector<Island> &islands,
    double scale, double margin, bool allowRotation, std::vector<Placement> &placements)
{
    std::vector<Rect> freeRects(1, Rect{0, 0, 1, 1});
    placements.assign(islands.size(), Placement());
    for (const PackItem &item : items) {
        double width = islands[item.island].maximum.x - islands[item.island].minimum.x;
        double height = islands[item.island].maximum.y - islands[item.island].minimum.y;
        bool found = false;
        double bestShort = std::numeric_limits<double>::infinity();
        double bestLong = std::numeric_limits<double>::infinity();
        double bestArea = std::numeric_limits<double>::infinity();
        Placement best;
        for (const Rect &free : freeRects) {
            for (int rotation = 0; rotation < (allowRotation ? 2 : 1); ++rotation) {
                double contentWidth = (rotation ? height : width) * scale;
                double contentHeight = (rotation ? width : height) * scale;
                double packedWidth = contentWidth + margin * 2;
                double packedHeight = contentHeight + margin * 2;
                if (packedWidth > free.width + 1e-12 || packedHeight > free.height + 1e-12) continue;
                double remainingWidth = free.width - packedWidth;
                double remainingHeight = free.height - packedHeight;
                double shortSide = std::min(remainingWidth, remainingHeight);
                double longSide = std::max(remainingWidth, remainingHeight);
                double area = free.width * free.height - packedWidth * packedHeight;
                if (!found || shortSide < bestShort - 1e-12 ||
                    (std::abs(shortSide - bestShort) <= 1e-12 && longSide < bestLong - 1e-12) ||
                    (std::abs(shortSide - bestShort) <= 1e-12 && std::abs(longSide - bestLong) <= 1e-12 && area < bestArea - 1e-12)) {
                    found = true;
                    bestShort = shortSide;
                    bestLong = longSide;
                    bestArea = area;
                    best = Placement{free.x, free.y, contentWidth, contentHeight, rotation != 0};
                }
            }
        }
        if (!found) return false;
        placements[item.island] = best;
        Rect occupied{best.x, best.y, best.width + margin * 2, best.height + margin * 2};
        SplitFreeRects(freeRects, occupied);
    }
    return true;
}

double SignedArea(const Face &face)
{
    double area = 0;
    for (size_t i = 0; i < face.uv.size(); ++i) {
        const Vec2 &a = face.uv[i];
        const Vec2 &b = face.uv[(i + 1) % face.uv.size()];
        area += a.x * b.y - b.x * a.y;
    }
    return area * 0.5;
}

}

std::vector<Island> FindIslands(const std::vector<Face> &faces, double weld)
{
    std::vector<int> parent(faces.size());
    std::vector<int> rank(faces.size(), 0);
    std::iota(parent.begin(), parent.end(), 0);
    auto root = [&](int value) {
        int current = value;
        while (parent[current] != current) current = parent[current];
        while (parent[value] != value) {
            int next = parent[value];
            parent[value] = current;
            value = next;
        }
        return current;
    };
    auto join = [&](int a, int b) {
        a = root(a);
        b = root(b);
        if (a == b) return;
        if (rank[a] < rank[b]) std::swap(a, b);
        parent[b] = a;
        if (rank[a] == rank[b]) ++rank[a];
    };
    std::map<EdgeKey, std::vector<EdgeUse>> edges;
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        if (!ValidUVFace(faces[fi])) continue;
        for (size_t corner = 0; corner < faces[fi].vertices.size(); ++corner) {
            int next = (corner + 1) % int(faces[fi].vertices.size());
            edges[MakeEdge(faces[fi].vertices[corner], faces[fi].vertices[next])].push_back(EdgeUse{int(fi), int(corner)});
        }
    }
    for (const auto &entry : edges) {
        const std::vector<EdgeUse> &uses = entry.second;
        for (size_t i = 0; i < uses.size(); ++i) {
            for (size_t j = i + 1; j < uses.size(); ++j) {
                const EdgeUse &a = uses[i];
                const EdgeUse &b = uses[j];
                if (SameEdgeUV(faces[a.face], a.corner, faces[b.face], b.corner, weld)) join(a.face, b.face);
            }
        }
    }
    std::map<int, int> groups;
    std::vector<Island> result;
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        if (!ValidUVFace(faces[fi])) continue;
        int group = root(int(fi));
        auto found = groups.find(group);
        if (found == groups.end()) {
            int index = int(result.size());
            groups[group] = index;
            Island island;
            island.minimum = Vec2{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
            island.maximum = Vec2{-std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
            result.push_back(island);
            found = groups.find(group);
        }
        Island &island = result[found->second];
        island.faces.push_back(int(fi));
        Include(island, faces[fi]);
    }
    std::sort(result.begin(), result.end(), [&](const Island &a, const Island &b) {
        return faces[a.faces.front()].index < faces[b.faces.front()].index;
    });
    return result;
}

std::vector<Seam> FindSeams(const std::vector<Face> &faces, double weld)
{
    std::map<EdgeKey, std::vector<EdgeUse>> edges;
    for (size_t fi = 0; fi < faces.size(); ++fi) {
        if (!ValidUVFace(faces[fi])) continue;
        for (size_t corner = 0; corner < faces[fi].vertices.size(); ++corner) {
            int next = (corner + 1) % int(faces[fi].vertices.size());
            edges[MakeEdge(faces[fi].vertices[corner], faces[fi].vertices[next])].push_back(EdgeUse{int(fi), int(corner)});
        }
    }
    std::vector<Seam> result;
    for (const auto &entry : edges) {
        const std::vector<EdgeUse> &uses = entry.second;
        bool seam = uses.size() == 1;
        for (size_t i = 0; i < uses.size() && !seam; ++i) {
            for (size_t j = i + 1; j < uses.size() && !seam; ++j) {
                const EdgeUse &a = uses[i];
                const EdgeUse &b = uses[j];
                if (!SameEdgeUV(faces[a.face], a.corner, faces[b.face], b.corner, weld)) seam = true;
            }
        }
        if (seam) {
            for (const EdgeUse &use : uses) result.push_back(Seam{faces[use.face].index, use.corner});
        }
    }
    return result;
}

PackResult PackIslands(std::vector<Face> &faces, const std::set<int> &selection, const PackOptions &options)
{
    PackResult result;
    std::vector<Island> islands = FindIslands(faces);
    std::vector<Island> chosen;
    for (const Island &island : islands) {
        bool include = selection.empty();
        for (int localFace : island.faces) {
            if (selection.find(faces[localFace].index) != selection.end()) include = true;
        }
        if (!include) continue;
        result.faces += int(island.faces.size());
        chosen.push_back(island);
    }
    result.islands = int(chosen.size());
    if (chosen.empty()) return result;

    std::vector<PackItem> items;
    for (size_t i = 0; i < chosen.size(); ++i) {
        double width = chosen[i].maximum.x - chosen[i].minimum.x;
        double height = chosen[i].maximum.y - chosen[i].minimum.y;
        int firstFace = chosen[i].faces.front();
        for (int localFace : chosen[i].faces) firstFace = std::min(firstFace, faces[localFace].index);
        items.push_back(PackItem{int(i), width, height, width * height, firstFace});
    }
    std::sort(items.begin(), items.end(), [](const PackItem &a, const PackItem &b) {
        double aSide = std::max(a.width, a.height);
        double bSide = std::max(b.width, b.height);
        if (std::abs(aSide - bSide) > 1e-12) return aSide > bSide;
        if (std::abs(a.area - b.area) > 1e-12) return a.area > b.area;
        return a.firstFace < b.firstFace;
    });
    double margin = std::max(0.0, std::min(0.1, options.margin));
    std::vector<Placement> placements;
    auto fits = [&](double scale) {
        return TryPack(items, chosen, scale, margin, options.rotate, placements);
    };
    double bestScale = 0;
    if (fits(1.0)) {
        bestScale = 1.0;
        double high = 2.0;
        while (high < 1024.0 && fits(high)) {
            bestScale = high;
            high *= 2.0;
        }
        double low = bestScale;
        for (int iteration = 0; iteration < 24; ++iteration) {
            double middle = (low + high) * 0.5;
            if (fits(middle)) {
                bestScale = middle;
                low = middle;
            } else {
                high = middle;
            }
        }
    } else {
        double low = 0;
        double high = 1.0;
        for (int iteration = 0; iteration < 40; ++iteration) {
            double middle = (low + high) * 0.5;
            if (fits(middle)) {
                bestScale = middle;
                low = middle;
            } else {
                high = middle;
            }
        }
    }
    if (bestScale <= 0 || !fits(bestScale)) return result;

    for (size_t i = 0; i < chosen.size(); ++i) {
        const Island &island = chosen[i];
        const Placement &placement = placements[i];
        for (int localFace : island.faces) {
            for (Vec2 &uv : faces[localFace].uv) {
                double u = uv.x - island.minimum.x;
                double v = uv.y - island.minimum.y;
                if (placement.rotated) {
                    uv.x = placement.x + margin + v * bestScale;
                    uv.y = placement.y + margin + (island.maximum.x - island.minimum.x - u) * bestScale;
                } else {
                    uv.x = placement.x + margin + u * bestScale;
                    uv.y = placement.y + margin + v * bestScale;
                }
            }
        }
    }
    result.scale = bestScale;
    result.success = true;
    return result;
}

void Normalize(std::vector<Face> &faces, const std::set<int> &selection, double margin)
{
    bool any = false;
    Vec2 minimum{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
    Vec2 maximum{-std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
    for (const Face &face : faces) {
        if (!Selected(face, selection) || !ValidUVFace(face)) continue;
        for (const Vec2 &uv : face.uv) {
            minimum = Minimum(minimum, uv);
            maximum = Maximum(maximum, uv);
            any = true;
        }
    }
    if (!any) return;
    double scale = std::max(maximum.x - minimum.x, maximum.y - minimum.y);
    if (!std::isfinite(scale) || scale <= 1e-20) return;
    margin = std::max(0.0, std::min(0.45, margin));
    double factor = (1.0 - margin * 2) / scale;
    for (Face &face : faces) {
        if (!Selected(face, selection)) continue;
        for (Vec2 &uv : face.uv) {
            uv.x = margin + (uv.x - minimum.x) * factor;
            uv.y = margin + (uv.y - minimum.y) * factor;
        }
    }
}

void BoxProject(std::vector<Face> &faces, const std::set<int> &selection)
{
    Vec3 minimum{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
    Vec3 maximum{-std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
    bool any = false;
    for (const Face &face : faces) {
        if (!Selected(face, selection)) continue;
        for (const Vec3 &point : face.positions) {
            minimum.x = std::min(minimum.x, point.x);
            minimum.y = std::min(minimum.y, point.y);
            minimum.z = std::min(minimum.z, point.z);
            maximum.x = std::max(maximum.x, point.x);
            maximum.y = std::max(maximum.y, point.y);
            maximum.z = std::max(maximum.z, point.z);
            any = true;
        }
    }
    if (!any) return;
    Vec3 center{(minimum.x + maximum.x) * 0.5, (minimum.y + maximum.y) * 0.5, (minimum.z + maximum.z) * 0.5};
    double tile = std::max(maximum.x - minimum.x, std::max(maximum.y - minimum.y, maximum.z - minimum.z));
    if (tile <= 1e-20) tile = 1.0;
    for (Face &face : faces) {
        if (!Selected(face, selection) || face.positions.size() != face.vertices.size() || face.positions.size() < 3) continue;
        Vec3 normal = FaceNormal(face);
        double ax = std::abs(normal.x), ay = std::abs(normal.y), az = std::abs(normal.z);
        int axis = ax >= ay && ax >= az ? 0 : (ay >= az ? 1 : 2);
        double direction = axis == 0 ? normal.x : (axis == 1 ? normal.y : normal.z);
        int group = axis * 2 + (direction < 0 ? 1 : 0);
        double offsetU = (group % 3) * tile;
        double offsetV = (group / 3) * tile;
        face.uv.resize(face.positions.size());
        for (size_t i = 0; i < face.positions.size(); ++i) {
            const Vec3 &point = face.positions[i];
            double x = point.x - center.x;
            double y = point.y - center.y;
            double z = point.z - center.z;
            if (axis == 0) {
                face.uv[i] = Vec2{offsetU + (direction >= 0 ? z : -z), offsetV + y};
            } else if (axis == 1) {
                face.uv[i] = Vec2{offsetU + (direction >= 0 ? -x : x), offsetV + z};
            } else {
                face.uv[i] = Vec2{offsetU + (direction >= 0 ? x : -x), offsetV + y};
            }
        }
    }
    Normalize(faces, selection);
}

void CylinderProject(std::vector<Face> &faces, const std::set<int> &selection)
{
    Vec3 minimum{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
    Vec3 maximum{-std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
    bool any = false;
    double radius = 0;
    int points = 0;
    for (const Face &face : faces) {
        if (!Selected(face, selection) || face.positions.size() != face.vertices.size()) continue;
        for (const Vec3 &point : face.positions) {
            minimum.x = std::min(minimum.x, point.x);
            minimum.y = std::min(minimum.y, point.y);
            minimum.z = std::min(minimum.z, point.z);
            maximum.x = std::max(maximum.x, point.x);
            maximum.y = std::max(maximum.y, point.y);
            maximum.z = std::max(maximum.z, point.z);
            any = true;
        }
    }
    if (!any) return;
    Vec3 center{(minimum.x + maximum.x) * 0.5, (minimum.y + maximum.y) * 0.5, (minimum.z + maximum.z) * 0.5};
    Vec3 size{maximum.x - minimum.x, maximum.y - minimum.y, maximum.z - minimum.z};
    Vec3 axis = size.x >= size.y && size.x >= size.z ? Vec3{1, 0, 0} : (size.y >= size.z ? Vec3{0, 1, 0} : Vec3{0, 0, 1});
    Vec3 reference = std::abs(axis.x) <= std::abs(axis.y) && std::abs(axis.x) <= std::abs(axis.z)
        ? Vec3{1, 0, 0} : (std::abs(axis.y) <= std::abs(axis.z) ? Vec3{0, 1, 0} : Vec3{0, 0, 1});
    Vec3 tangent = NormalizeVector(Cross(reference, axis));
    Vec3 bitangent = NormalizeVector(Cross(axis, tangent));
    for (const Face &face : faces) {
        if (!Selected(face, selection) || face.positions.size() != face.vertices.size()) continue;
        for (const Vec3 &point : face.positions) {
            Vec3 delta = Subtract(point, center);
            double x = Dot(delta, tangent);
            double y = Dot(delta, bitangent);
            radius += std::sqrt(x * x + y * y);
            ++points;
        }
    }
    radius = points > 0 ? radius / points : 1.0;
    if (radius <= 1e-12) radius = 1.0;
    for (Face &face : faces) {
        if (!Selected(face, selection) || face.positions.size() != face.vertices.size() || face.positions.size() < 3) continue;
        std::vector<double> angles;
        for (const Vec3 &point : face.positions) {
            Vec3 delta = Subtract(point, center);
            angles.push_back(std::atan2(Dot(delta, bitangent), Dot(delta, tangent)));
        }
        double firstAngle = angles.front();
        face.uv.resize(face.positions.size());
        for (size_t i = 0; i < face.positions.size(); ++i) {
            double angle = angles[i];
            while (angle - firstAngle > PI) angle -= PI * 2;
            while (angle - firstAngle < -PI) angle += PI * 2;
            face.uv[i] = Vec2{angle * radius, Dot(Subtract(face.positions[i], center), axis)};
        }
    }
    Normalize(faces, selection);
}

CheckResult CheckUV(const std::vector<Face> &faces, double weld)
{
    CheckResult result;
    for (const Face &face : faces) {
        if (face.vertices.size() < 3 || face.uv.size() != face.vertices.size()) {
            ++result.missing;
            result.problemFaces.insert(face.index);
            continue;
        }
        bool finite = std::all_of(face.uv.begin(), face.uv.end(), Finite);
        bool zero = finite;
        bool outside = false;
        for (const Vec2 &uv : face.uv) {
            if (!finite) break;
            if (std::abs(uv.x) > 1e-12 || std::abs(uv.y) > 1e-12) zero = false;
            if (uv.x < -1e-6 || uv.x > 1.0 + 1e-6 || uv.y < -1e-6 || uv.y > 1.0 + 1e-6) outside = true;
        }
        if (zero) ++result.missing;
        if (!finite || outside) ++result.outside;
        if (zero || !finite || outside) result.problemFaces.insert(face.index);
        if (!finite) continue;
        double area = SignedArea(face);
        if (std::abs(area) <= 1e-14) {
            ++result.zeroArea;
            result.problemFaces.insert(face.index);
        } else if (area < 0) {
            ++result.flipped;
            result.problemFaces.insert(face.index);
        }
    }
    std::vector<Island> islands = FindIslands(faces, weld);
    std::vector<int> order(islands.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return islands[a].minimum.x < islands[b].minimum.x;
    });
    std::vector<int> active;
    for (int current : order) {
        const Island &a = islands[current];
        for (size_t i = 0; i < active.size();) {
            if (islands[active[i]].maximum.x <= a.minimum.x + weld) active.erase(active.begin() + i);
            else ++i;
        }
        for (int other : active) {
            const Island &b = islands[other];
            if (a.maximum.y <= b.minimum.y + weld || b.maximum.y <= a.minimum.y + weld) continue;
            ++result.overlapPairs;
            for (int face : a.faces) result.problemFaces.insert(faces[face].index);
            for (int face : b.faces) result.problemFaces.insert(faces[face].index);
        }
        active.push_back(current);
    }
    return result;
}

}
