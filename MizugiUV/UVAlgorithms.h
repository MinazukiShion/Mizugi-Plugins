#pragma once

#include <set>
#include <vector>

namespace MizugiUV {

struct Vec2 {
    double x = 0;
    double y = 0;
};

struct Vec3 {
    double x = 0;
    double y = 0;
    double z = 0;
};

struct Face {
    int index = -1;
    std::vector<int> vertices;
    std::vector<Vec3> positions;
    std::vector<Vec2> uv;
};

struct Island {
    std::vector<int> faces;
    Vec2 minimum;
    Vec2 maximum;
};

struct Seam {
    int face = -1;
    int line = -1;
};

struct PackOptions {
    double margin = 0.01;
    bool rotate = false;
};

struct PackResult {
    bool success = false;
    int islands = 0;
    int faces = 0;
    double scale = 0;
};

struct CheckResult {
    int missing = 0;
    int outside = 0;
    int zeroArea = 0;
    int flipped = 0;
    int overlapPairs = 0;
    std::set<int> problemFaces;
};

std::vector<Island> FindIslands(const std::vector<Face> &faces, double weld = 1e-6);
std::vector<Seam> FindSeams(const std::vector<Face> &faces, double weld = 1e-6);
PackResult PackIslands(std::vector<Face> &faces, const std::set<int> &selection, const PackOptions &options);
void BoxProject(std::vector<Face> &faces, const std::set<int> &selection);
void CylinderProject(std::vector<Face> &faces, const std::set<int> &selection);
void Normalize(std::vector<Face> &faces, const std::set<int> &selection, double margin = 0.05);
CheckResult CheckUV(const std::vector<Face> &faces, double weld = 1e-6);

}
