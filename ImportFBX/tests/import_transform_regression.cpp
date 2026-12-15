#include <algorithm>
#include <math.h>
#include <stdio.h>
#include <string>
#include <vector>

#include "../ImportFBX.cpp"

static int failures = 0;
static int checks = 0;

static void Check(bool ok, const char *message)
{
    ++checks;
    if (!ok && failures < 30) fprintf(stderr, "FAIL: %s\n", message);
    if (!ok) ++failures;
}

static bool Near(double actual, double expected, double tolerance = 0.0005)
{
    return fabs(actual - expected) <= tolerance;
}

struct TestMatrix {
    double v[4][4];
    TestMatrix() {
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) v[r][c] = r == c ? 1.0 : 0.0;
    }
};

static TestMatrix operator*(const TestMatrix &a, const TestMatrix &b)
{
    TestMatrix out;
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) {
        out.v[r][c] = 0;
        for (int k = 0; k < 4; ++k) out.v[r][c] += a.v[r][k] * b.v[k][c];
    }
    return out;
}

static TestMatrix FromUFBX(const ufbx_matrix &m)
{
    TestMatrix out;
    // ufbx uses column vectors; MQ uses row vectors. Transpose the affine part.
    for (int r = 0; r < 3; ++r) {
        const ufbx_vec3 &basis = m.cols[r];
        out.v[r][0] = basis.x;
        out.v[r][1] = basis.y;
        out.v[r][2] = basis.z;
        out.v[r][3] = 0;
    }
    out.v[3][0] = m.cols[3].x;
    out.v[3][1] = m.cols[3].y;
    out.v[3][2] = m.cols[3].z;
    out.v[3][3] = 1;
    return out;
}

static double Degrees(double radians) { return radians * 3.14159265358979323846 / 180.0; }

// Independently reconstructed from native MQ probes: row-vector Rz * Rx * Ry.
static TestMatrix FromMQ(MQObject object)
{
    const double h = Degrees(object->rotation.head);
    const double p = Degrees(object->rotation.pich);
    const double b = Degrees(object->rotation.bank);
    const double ch = cos(h), sh = sin(h), cp = cos(p), sp = sin(p), cb = cos(b), sb = sin(b);
    TestMatrix rx, ry, rz;
    rx.v[1][1] = cp; rx.v[1][2] = sp; rx.v[2][1] = -sp; rx.v[2][2] = cp;
    ry.v[0][0] = ch; ry.v[0][2] = -sh; ry.v[2][0] = sh; ry.v[2][2] = ch;
    rz.v[0][0] = cb; rz.v[0][1] = sb; rz.v[1][0] = -sb; rz.v[1][1] = cb;
    TestMatrix out = rz * rx * ry;
    for (int c = 0; c < 3; ++c) {
        out.v[0][c] *= object->scaling.x;
        out.v[1][c] *= object->scaling.y;
        out.v[2][c] *= object->scaling.z;
    }
    out.v[3][0] = object->translation.x;
    out.v[3][1] = object->translation.y;
    out.v[3][2] = object->translation.z;
    return out;
}

static ufbx_vec3 Transform(const TestMatrix &m, const MQPoint &p)
{
    ufbx_vec3 out;
    out.x = p.x*m.v[0][0] + p.y*m.v[1][0] + p.z*m.v[2][0] + m.v[3][0];
    out.y = p.x*m.v[0][1] + p.y*m.v[1][1] + p.z*m.v[2][1] + m.v[3][1];
    out.z = p.x*m.v[0][2] + p.y*m.v[1][2] + p.z*m.v[2][2] + m.v[3][2];
    return out;
}

static double MatrixError(const TestMatrix &a, const TestMatrix &b)
{
    double result = 0;
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c)
        result = std::max(result, fabs(a.v[r][c] - b.v[r][c]));
    return result;
}

static bool VecNear(const ufbx_vec3 &a, const ufbx_vec3 &b, double tolerance = 0.001)
{
    return Near(a.x,b.x,tolerance) && Near(a.y,b.y,tolerance) && Near(a.z,b.z,tolerance);
}

static void CollectNodes(ufbx_node *node, std::vector<ufbx_node *> &nodes)
{
    nodes.push_back(node);
    for (size_t i = 0; i < node->children.count; ++i) CollectNodes(node->children.data[i], nodes);
}

static void ConfigureOptions(ufbx_load_opts &opts)
{
    opts.target_unit_meters = 1.0f;
    opts.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
    opts.pivot_handling = UFBX_PIVOT_HANDLING_ADJUST_TO_ROTATION_PIVOT;
    opts.space_conversion = UFBX_SPACE_CONVERSION_ADJUST_TRANSFORMS;
    opts.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_HELPER_NODES;
    opts.generate_missing_normals = false;
}

static void CheckWorldVertices(MQObject object, ufbx_node *node,
    size_t &comparedVertices, size_t &comparedCenters, const char *phase)
{
    ufbx_mesh *mesh = node->mesh;
    if (!mesh) {
        Check(object->vertices.empty(), "empty FBX node must stay empty");
        return;
    }
    Check(object->vertices.size() == mesh->vertices.count, "mesh vertex count must match");
    size_t vertexCount = std::min(object->vertices.size(), mesh->vertices.count);
    ufbx_vec3 actualMin = {0,0,0}, actualMax = {0,0,0};
    ufbx_vec3 expectedMin = {0,0,0}, expectedMax = {0,0,0};
    for (size_t vi = 0; vi < vertexCount; ++vi) {
        ufbx_vec3 expected = ufbx_transform_position(&node->geometry_to_world, mesh->vertices.data[vi]);
        const MQPoint &p = object->vertices[vi];
        ufbx_vec3 actual = {p.x,p.y,p.z};
        if (vi == 0) {
            actualMin = actualMax = actual;
            expectedMin = expectedMax = expected;
        } else {
            actualMin.x = std::min(actualMin.x,actual.x); actualMax.x = std::max(actualMax.x,actual.x);
            actualMin.y = std::min(actualMin.y,actual.y); actualMax.y = std::max(actualMax.y,actual.y);
            actualMin.z = std::min(actualMin.z,actual.z); actualMax.z = std::max(actualMax.z,actual.z);
            expectedMin.x = std::min(expectedMin.x,expected.x); expectedMax.x = std::max(expectedMax.x,expected.x);
            expectedMin.y = std::min(expectedMin.y,expected.y); expectedMax.y = std::max(expectedMax.y,expected.y);
            expectedMin.z = std::min(expectedMin.z,expected.z); expectedMax.z = std::max(expectedMax.z,expected.z);
        }
        bool ok = VecNear(actual, expected, 0.002);
        if (!ok && failures < 30) {
            fprintf(stderr, "FAIL: %s %s raw vertex %llu actual=(%.9g,%.9g,%.9g) expected=(%.9g,%.9g,%.9g)\n",
                phase, node->name.data, (unsigned long long)vi,
                (double)actual.x,(double)actual.y,(double)actual.z,
                (double)expected.x,(double)expected.y,(double)expected.z);
        }
        Check(ok, "raw MQ vertex must directly equal geometry_to_world without an MQ matrix");
        ++comparedVertices;
    }
    if (vertexCount) {
        ufbx_vec3 actualCenter = {(actualMin.x+actualMax.x)*0.5,(actualMin.y+actualMax.y)*0.5,(actualMin.z+actualMax.z)*0.5};
        ufbx_vec3 expectedCenter = {(expectedMin.x+expectedMax.x)*0.5,(expectedMin.y+expectedMax.y)*0.5,(expectedMin.z+expectedMax.z)*0.5};
        Check(VecNear(actualCenter,expectedCenter,0.002), "rendered MQ bounding-box center must equal the FBX world center");
        ++comparedCenters;
        if (strcmp(phase,"initial") == 0 && strstr(node->name.data,"wheel_") != NULL) {
            printf("MESH_CENTER %s actual=(%.9g,%.9g,%.9g) expected=(%.9g,%.9g,%.9g)\n",
                node->name.data,(double)actualCenter.x,(double)actualCenter.y,(double)actualCenter.z,
                (double)expectedCenter.x,(double)expectedCenter.y,(double)expectedCenter.z);
        }
    }
}

int wmain(int argc, wchar_t **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: import_transform_regression file.fbx\n");
        return 2;
    }
    ImportFBXPlugin plugin;
    MQDocument document = new MQCDocument();
    Check(plugin.ImportFile(0, argv[1], document) != 0, "FBX import must succeed");

    char path[MAX_PATH];
    WideCharToMultiByte(CP_UTF8, 0, argv[1], -1, path, MAX_PATH, NULL, NULL);
    ufbx_load_opts opts = {0};
    ConfigureOptions(opts);
    ufbx_error error;
    ufbx_scene *scene = ufbx_load_file(path, &opts, &error);
    Check(scene != NULL, "ground-truth ufbx load must succeed");
    if (!scene) return 1;

    std::vector<ufbx_node *> nodes;
    for (size_t i = 0; i < scene->root_node->children.count; ++i)
        CollectNodes(scene->root_node->children.data[i], nodes);
    Check(document->objects.size() == nodes.size(), "imported object count must match FBX node count");
    size_t count = std::min(document->objects.size(), nodes.size());
    std::vector<TestMatrix> originalGlobals(count);
    std::vector<int> parents(count, -1);
    size_t comparedVertices = 0, comparedNormals = 0, comparedLocalMatrices = 0, comparedCenters = 0;

    for (size_t ni = 0; ni < count; ++ni) {
        MQObject object = document->objects[ni];
        ufbx_node *node = nodes[ni];
        Check(object->depth == (int)node->node_depth - 1, "MQ depth must match the FBX hierarchy");
        for (size_t pi = ni; pi-- > 0;) {
            if (document->objects[pi]->depth < object->depth) { parents[ni] = (int)pi; break; }
        }
        TestMatrix actualLocal = FromMQ(object);
        ufbx_matrix expectedLocalUFBX = node->node_depth < 2 ? node->node_to_world : node->node_to_parent;
        TestMatrix expectedLocal = FromUFBX(expectedLocalUFBX);
        double localError = MatrixError(actualLocal, expectedLocal);
        if (localError > 0.0002 && failures < 30) {
            ufbx_transform expectedTransform = ufbx_matrix_to_transform(&expectedLocalUFBX);
            fprintf(stderr, "FAIL: %s local matrix error=%.9g depth=%d helper=%d/%d actualT=(%.9g %.9g %.9g) expectedT=(%.9g %.9g %.9g) ufbxT=(%.9g %.9g %.9g) directT=(%.9g %.9g %.9g) actualS=(%.9g %.9g %.9g) expectedS=(%.9g %.9g %.9g)\n",
                node->name.data, localError, object->depth, node->is_geometry_transform_helper?1:0,node->is_scale_helper?1:0,
                object->translation.x,object->translation.y,object->translation.z,
                expectedLocal.v[3][0],expectedLocal.v[3][1],expectedLocal.v[3][2],
                (double)expectedTransform.translation.x,(double)expectedTransform.translation.y,(double)expectedTransform.translation.z,
                (double)expectedLocalUFBX.m03,(double)expectedLocalUFBX.m13,(double)expectedLocalUFBX.m23,
                object->scaling.x,object->scaling.y,object->scaling.z,
                (double)expectedTransform.scale.x,(double)expectedTransform.scale.y,(double)expectedTransform.scale.z);
        }
        Check(localError <= 0.0002, "MQ TRS must reconstruct node_to_parent or root node_to_world");
        ++comparedLocalMatrices;
        Check(Near(object->translation.x, expectedLocal.v[3][0])
            && Near(object->translation.y, expectedLocal.v[3][1])
            && Near(object->translation.z, expectedLocal.v[3][2]),
            "node pivot translation must remain local");
        originalGlobals[ni] = parents[ni] < 0 ? actualLocal : actualLocal * originalGlobals[(size_t)parents[ni]];
        TestMatrix expectedGlobal = FromUFBX(node->node_to_world);
        double globalError = MatrixError(originalGlobals[ni], expectedGlobal);
        if (globalError > 0.001 && failures < 30)
            fprintf(stderr, "FAIL: %s global matrix error=%.9g\n", node->name.data, globalError);
        Check(globalError <= 0.001, "recursive MQ local chain must equal node_to_world");
        ufbx_vec3 origin = Transform(originalGlobals[ni], MQPoint(0,0,0));
        ufbx_vec3 expectedOrigin = {expectedGlobal.v[3][0],expectedGlobal.v[3][1],expectedGlobal.v[3][2]};
        Check(VecNear(origin, expectedOrigin),
            "recursive node origin must equal node_to_world translation");
        CheckWorldVertices(object, node, comparedVertices, comparedCenters, "initial");

        if (strcmp(node->name.data, "UCtank") == 0 && node->parent == scene->root_node)
            Check(fabs(object->scaling.x) < 2 && fabs(object->scaling.y) < 2 && fabs(object->scaling.z) < 2,
                "UCtank root must not retain a 100x unit-conversion scale");
        if (strstr(node->name.data, "WheelWell") != NULL && node->local_transform.translation.x != 0)
            Check(fabs(object->translation.x) > 0.0001, "WheelWell pivot must not collapse to the origin");

        ufbx_mesh *mesh = node->mesh;
        if (!mesh || !mesh->vertex_normal.exists) continue;
        ufbx_matrix normalMatrix = ufbx_matrix_for_normals(&node->geometry_to_world);
        int mqFace = 0;
        for (size_t fi = 0; fi < mesh->faces.count; ++fi) {
            ufbx_face face = mesh->faces.data[fi];
            int cornerCount = (int)face.num_indices;
            if (cornerCount < 3) continue;
            for (int k = 0; k < cornerCount; ++k) {
                size_t corner = face.index_begin + (size_t)(cornerCount - 1 - k);
                ufbx_vec3 expected = ufbx_transform_direction(&normalMatrix,
                    ufbx_get_vertex_vec3(&mesh->vertex_normal, corner));
                double length = sqrt(expected.x*expected.x + expected.y*expected.y + expected.z*expected.z);
                auto found = object->fixedNormals.find(std::make_pair(mqFace,k));
                if (length <= 1e-20) {
                    Check(found == object->fixedNormals.end(), "zero normal must not be fixed");
                    continue;
                }
                Check(found != object->fixedNormals.end(), "authored corner normal must be imported");
                if (found != object->fixedNormals.end()) {
                    const MQPoint &actual = found->second;
                    Check(Near(actual.x,expected.x/length,0.0002)
                        && Near(actual.y,expected.y/length,0.0002)
                        && Near(actual.z,expected.z/length,0.0002),
                        "world normal must use geometry_to_world inverse-transpose");
                    ++comparedNormals;
                }
            }
            ++mqFace;
        }
    }

    for (size_t ni = 0; ni < count; ++ni) if (parents[ni] < 0) {
        MQPoint t = document->objects[ni]->translation;
        t.y += 2;
        document->objects[ni]->SetTranslation(t);
    }
    for (size_t ni = 0; ni < count; ++ni) {
        MQObject object = document->objects[ni];
        TestMatrix shifted = parents[ni] < 0 ? FromMQ(object)
            : FromMQ(object) * originalGlobals[(size_t)parents[ni]];
        // Update the parent's shifted matrix before evaluating its children.
        if (parents[ni] >= 0) shifted = FromMQ(object) * originalGlobals[(size_t)parents[ni]];
        ufbx_vec3 before = Transform(originalGlobals[ni], MQPoint(0,0,0));
        ufbx_vec3 after = Transform(shifted, MQPoint(0,0,0));
        ufbx_vec3 expectedDelta = {0,2,0};
        ufbx_vec3 delta = {after.x-before.x,after.y-before.y,after.z-before.z};
        Check(VecNear(delta,expectedDelta), "moving a root local axis must move every descendant axis by the same world delta");
        originalGlobals[ni] = shifted;
        CheckWorldVertices(object,nodes[ni],comparedVertices,comparedCenters,"axis-shift");
    }

    printf("objects=%llu local_matrices=%llu world_vertex_checks=%llu mesh_centers=%llu normals=%llu checks=%d failures=%d\n",
        (unsigned long long)document->objects.size(),(unsigned long long)comparedLocalMatrices,
        (unsigned long long)comparedVertices,(unsigned long long)comparedCenters,
        (unsigned long long)comparedNormals,checks,failures);
    ufbx_free_scene(scene);
    return failures == 0 ? 0 : 1;
}
