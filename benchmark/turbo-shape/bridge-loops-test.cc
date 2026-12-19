/**
 * @file bridge-loops-test.cc
 * @brief Verifies manifold bridges against independent incidence, attribute and volume checks.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/algorithms/normals.h>
#include <surface/doctor/doctor.h>
#include <surface/operator/edge/op.h>

#if defined(TS_HAS_MODIFIER)
#include <surface/modifier/modifier-stack.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Surface::EdgeOps;
using namespace XOS::TS::Test;

/**
 * @brief Adds an isolated, oriented polygon with its first vertex on the positive X axis.
 * @param mesh Fixture receiving one component.
 * @param count Number of distinct boundary vertices.
 * @param z Height along the prism axis.
 * @param radius Circumradius of the regular polygon.
 * @param bottom Select the end with an outward normal pointing toward negative Z.
 * @return Unoccupied halfedge leaving the vertex on the positive X axis.
 */
Halfedge AddCap(Mesh& mesh, size_t count, double z, double radius, bool bottom) {
    std::vector<Vertex> ring;
    for (size_t i = 0; i < count; ++i) {
        const double angle = i * 2 * std::numbers::pi / count;
        ring.push_back(mesh.AddVertex(radius * std::cos(angle), radius * std::sin(angle), z));
    }
    if (bottom) {
        std::reverse(ring.begin() + 1, ring.end());
    }
    RequireSurface(mesh.AddFace(ring).IsValid(), "Invalid cap");
    const auto side = mesh.FindHalfedge(ring.front(), ring.back());
    RequireSurface(mesh.Available(side) && mesh.IsBoundary(side), "Missing boundary anchor");
    return side;
}

/**
 * @brief Sums oriented tetrahedra without calling the modeling triangulator.
 * @param mesh Closed fixture with convex caps.
 * @return Signed volume in cubic model units.
 */
double Volume(const Mesh& mesh) {
    double total = 0;
    for (auto face : mesh.Faces()) {
        glm::dvec3 origin(0), previous(0);
        size_t     index = 0;
        for (auto v : mesh.Vertices(face)) {
            const auto&      p = mesh.GetPosition(v);
            const glm::dvec3 point(p[0], p[1], p[2]);
            if (!index) {
                origin = point;
            } else if (index > 1) {
                total += glm::dot(origin, glm::cross(previous, point));
            }
            ++index;
            previous = point;
        }
    }
    return total / 6;
}

/**
 * @brief Checks an independently constructed frustum or a mixed-valence strip.
 * @param lower Number of bottom edges.
 * @param upper Number of top edges.
 * @param rings Number of interior rows.
 * @param spin Signed anchor shift along the upper polygon.
 */
void CheckPair(size_t lower, size_t upper, uint32_t rings, int32_t spin) {
    auto         mesh   = std::make_shared<Mesh>();
    const double radius = 0.75 + (lower % 9) * 0.0625;
    const auto   a      = AddCap(*mesh, lower, 0, 1, true);
    const auto   b      = AddCap(*mesh, upper, 2, radius, false);
    const size_t width  = std::max(lower, upper);
    LabelSurface(*mesh, 17);
    const auto        before = mesh->MakeSnapshot();
    std::vector<Face> patch;
    if (!OP(mesh).BridgeLoops(a, b, {rings, spin, true}, &patch)) {
        std::fprintf(
            stderr, "Rejected %zu to %zu with %u rows and %d steps\n", lower, upper, rings, spin);
        throw std::runtime_error("Valid bridge rejected");
    }

    /*
     * Independently enumerate the vertex fans and all oriented sides. A
     * successful closed bridge must consume both rims without changing genus.
     */
    CheckTopology(*mesh, 0, 2);
    RequireSurface(
        mesh->VerticesCount() == lower + upper + rings * width &&
            mesh->EdgesCount() == lower + upper + (2 * rings + 1) * width &&
            patch.size() == (rings + 1) * width && mesh->FacesCount() == patch.size() + 2,
        "Incorrect bridge counts");
    size_t triangles = 0;
    for (size_t i = 0; i < patch.size(); ++i) {
        const Face face = patch[i];
        RequireSurface(face.Index() == i + 2, "Unexpected face selection order");
        const auto degree = mesh->Valence(face);
        RequireSurface(degree == 3 || degree == 4, "Unexpected polygon in bridge");
        triangles += degree == 3;
    }
    RequireSurface(triangles == width - std::min(lower, upper), "Unexpected triangle count");

    /*
     * A regular frustum provides a closed-form reference independent of the
     * strip generator. Check the sign as well as the magnitude.
     */
    const double volume = Volume(*mesh);
    RequireSurface(volume > 0, "Inverted bridge");
    if (lower == upper && spin == 0) {
        const double area     = 0.5 * lower * std::sin(2 * std::numbers::pi / lower);
        const double expected = 2 * area * (1 + radius + radius * radius) / 3;
        RequireSurface(std::abs(volume - expected) < expected * 1e-6, "Wrong frustum volume");
    }
    if (lower == upper && width <= 64) {
        const int64_t step   = (int64_t(spin) % int64_t(width) + int64_t(width)) % int64_t(width);
        auto          vertex = Vertex(0);
        for (size_t row = 0; row <= rings; ++row) {
            const Vertex next(row == rings ? lower + step : lower + upper + row * width);
            RequireSurface(mesh->FindHalfedge(vertex, next).IsValid(), "Wrong anchor offset");
            vertex = next;
        }
    }
    CheckTopology(*before, 2, 2);
}

/**
 * @brief Verifies continuous and discrete attributes on both sides of every new corner.
 */
void CheckAttributes() {
    auto       mesh = std::make_shared<Mesh>();
    const auto a    = AddCap(*mesh, 9, 0, 1, true);
    const auto b    = AddCap(*mesh, 9, 2, 1, false);
    LabelSurface(*mesh, 39);
    VertexNormals(*mesh);
    auto uv     = mesh->AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    auto light  = mesh->AddHalfedgeProperty<glm::vec2>("h:uv:light", glm::vec2(0));
    auto detail = mesh->AddVertexProperty<glm::vec2>("v:uv:detail", glm::vec2(0));
    auto mask   = mesh->AddVertexProperty<float>("v:sculpt:mask");
    auto tex    = mesh->AddVertexProperty<TexCoord>("v:tex");
    for (auto v : mesh->Vertices()) {
        const float t = mesh->GetPosition(v)[2] / 2;
        mask.Set(v, t);
        tex.Set(v, TexCoord(v.Index() % 9, t));
        const auto side = mesh->OppositeHalfedge(mesh->GetHalfedge(v));
        uv.Set(side, glm::vec2(v.Index() % 9, t));
        light.Set(side, glm::vec2(2 * t - 1, 16 + t));
        detail.Set(v, glm::vec2(4 + t, 2 - 4 * t));
    }
    const auto        input = SurfaceState(*mesh);
    const auto        saved = mesh->MakeSnapshot();
    std::vector<Face> patch;
    RequireSurface(OP(mesh).BridgeLoops(a, b, {3, 0, true}, &patch), "Attribute bridge failed");

    /*
     * Publication replaces column descriptors. Fetch fresh handles before reading.
     */
    const auto lightMap  = mesh->GetHalfedgeProperty<glm::vec2>("h:uv:light");
    const auto detailMap = mesh->GetVertexProperty<glm::vec2>("v:uv:detail");
    const auto corners   = mesh->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    const auto texture   = mesh->GetVertexProperty<TexCoord>("v:tex");
    const auto weights   = mesh->GetVertexProperty<float>("v:sculpt:mask");
    const auto materials = mesh->GetFaceProperty<uint32_t>("f:sample");
    const auto labels    = mesh->GetVertexProperty<uint32_t>("v:sample");
    const auto sides     = mesh->GetHalfedgeProperty<uint32_t>("h:sample");
    const auto normals   = mesh->GetFaceProperty<Normal>("f:normal");
    for (size_t i = 0; i < patch.size(); ++i) {
        const Face face = patch[i];
        RequireSurface(materials[face] == materials[Face(i / 9 >= 2)], "Wrong material");
        const auto& normal = normals[face];
        RequireSurface(std::hypot(normal[0], normal[1]) > 0.99, "Stale face normal");
        for (auto side : mesh->Halfedges(face)) {
            const auto   v = mesh->ToVertex(side);
            const float  t = mesh->GetPosition(v)[2] / 2;
            const Vertex source(v.Index() % 9 + (t > 0.5f ? 9 : 0));
            const auto   old = saved->OppositeHalfedge(saved->GetHalfedge(source));
            RequireSurface(
                lightMap[side] == glm::vec2(2 * t - 1, 16 + t) &&
                    detailMap[v] == glm::vec2(4 + t, 2 - 4 * t) && weights[v] == t &&
                    texture[v][0] == v.Index() % 9 && texture[v][1] == t &&
                    corners[side] == glm::vec2(v.Index() % 9, t) && labels[v] == labels[source] &&
                    sides[side] == sides[old],
                "Incorrect corner, tag or vertex interpolation");
        }
    }

    const auto output = SurfaceState(*mesh);
    const auto redo   = mesh->MakeSnapshot();
    RequireSurface(SurfaceState(*saved) == input, "Bridge changed the retained version");
    *mesh = *saved;
    RequireSurface(SurfaceState(*mesh) == input, "Undo changed the input");
    *mesh = *redo;
    RequireSurface(SurfaceState(*mesh) == output, "Redo changed the output");
}

/**
 * @brief Checks unchanged handles, COW state and caller selection for every rejected edit.
 */
void CheckRejection() {
    auto       mesh = std::make_shared<Mesh>();
    const auto a    = AddCap(*mesh, 12, 0, 1, true);
    const auto b    = AddCap(*mesh, 12, 2, 1, false);
    LabelSurface(*mesh, 123);
    const auto input  = mesh->MakeSnapshot();
    const auto reject = [&](Halfedge first, Halfedge second, BridgeOptions options = {}) {
        const auto        state    = SurfaceState(*mesh);
        const auto        snapshot = mesh->MakeSnapshot();
        std::vector<Face> faces{Face(1)};
        RequireSurface(
            !OP(mesh).BridgeLoops(first, second, options, &faces) &&
                faces == std::vector<Face>{Face(1)} && SurfaceState(*mesh) == state &&
                mesh->SharesStateWith(*snapshot),
            "Rejected bridge changed state");
    };
    auto invalid = mesh->AddHalfedgeProperty<glm::vec2>("h:uv:bad", glm::vec2(0));
    invalid.Set(mesh->OppositeHalfedge(a), glm::vec2(std::numeric_limits<float>::infinity(), 0));
    reject(a, b, {2, 0, true});
    *mesh = *input;
    reject(a, a);
    reject(a, mesh->NextHalfedge(a));
    reject(a, Halfedge());
    reject(mesh->OppositeHalfedge(a), b);
    reject(a, b, {UINT32_MAX});
    for (unsigned cuts : {0u, 3u}) {
        auto twisted = mesh->MakeSnapshot();
        RequireSurface(
            OP(twisted).BridgeLoops(a, b, {cuts, 6}) && twisted->IsManifoldTopology(true) &&
                !Doctor::Inspect(*twisted).IsClean() && mesh->SharesStateWith(*input),
            "Twisted strip lost its connectivity or escaped diagnosis");
    }

    /*
     * Check both a malformed input and a valid open third component. Closure
     * failure occurs after all cells are present on the private version.
     */
    mesh->SetVertex(mesh->OppositeHalfedge(b), mesh->FromVertex(a));
    RequireSurface(!mesh->IsManifoldSurface(), "Broken endpoint accepted");
    reject(a, b);
    *mesh = *input;
    mesh->SetFace(a, mesh->GetFace(mesh->OppositeHalfedge(a)));
    RequireSurface(!mesh->IsManifoldSurface(), "Support edge accepted");
    reject(mesh->NextHalfedge(a), b);
    *mesh = *input;
    mesh->SetPosition(mesh->FromVertex(b), mesh->FromVertexPosition(a));
    RequireSurface(
        OP(mesh).BridgeLoops(a, b) && mesh->IsManifoldTopology(true) &&
            !Doctor::Inspect(*mesh).degenerate_edges_.empty(),
        "Coincident anchors should be diagnosed outside the bridge operation");
    *mesh = *input;

    /*
     * This disc pierces the new side wall but does not share any handles with
     * it. All of the halfedge incidence checks would pass on their own.
     */
    AddCap(*mesh, 8, 1, 2, true);
    for (unsigned cuts : {0u, 3u}) {
        auto branch = mesh->MakeSnapshot();
        RequireSurface(
            OP(branch).BridgeLoops(a, b, {cuts, 0, false}) && branch->IsManifoldSurface() &&
                Doctor::CheckSelfIntersections(*branch) == Doctor::IntersectionStatus::INTERSECTING,
            "Bridge lost a fan or the independent crossing report");
        CheckTopology(*branch, 1, 3);
    }
    *mesh               = *input;
    const auto flipped  = AddCap(*mesh, 12, 4, 1, true);
    auto       reversed = mesh->MakeSnapshot();
    RequireSurface(
        OP(reversed).BridgeLoops(a, flipped) && reversed->IsManifoldTopology() &&
            !Doctor::Inspect(*reversed).IsCleanSurface(),
        "Opposite spatial orientations changed strip incidence");
    reject(a, b, {2, 0, true});
    RequireSurface(OP(mesh).BridgeLoops(a, b), "Unrelated boundary not preserved");
    CheckTopology(*mesh, 1, 3);
    *mesh = *input;
    mesh->DeleteFace(Face(1));
    reject(a, b);
    const auto replacement = AddCap(*mesh, 10, 3, 1, false);
    RequireSurface(OP(mesh).BridgeLoops(a, replacement, {2, 0, true}), "Tombstones rejected");
    CheckTopology(*mesh, 0, 2);
}

#if defined(TS_HAS_MODIFIER)
/**
 * @brief Verifies preview ownership and rejection of invalid downstream edits.
 */
void CheckStack() {
    auto       mesh = std::make_shared<Mesh>();
    const auto a    = AddCap(*mesh, 11, 0, 1, true);
    const auto b    = AddCap(*mesh, 16, 2, 1, false);
    LabelSurface(*mesh, 77);
    const auto    original = SurfaceState(*mesh);
    ModifierStack stack;
    stack.Append([=](auto& candidate) { return OP(candidate).BridgeLoops(a, b, {3, 0, true}); });
    const auto preview = stack.Preview(*mesh);
    RequireSurface(preview && SurfaceState(*mesh) == original, "Preview edited its input");
    const auto output = SurfaceState(*preview);
    preview->DeleteFace(Face(0));
    stack.Append([](auto& candidate) {
        candidate->SetVertex(Halfedge(0), candidate->FromVertex(Halfedge(0)));
        return true;
    });
    RequireSurface(
        !stack.Apply(*mesh) && SurfaceState(*mesh) == original && stack.Count() == 2,
        "Invalid downstream edit escaped");
    RequireSurface(
        stack.Remove(1) && stack.Apply(*mesh) && SurfaceState(*mesh) == output,
        "Preview cache changed after edit");
    CheckTopology(*mesh, 0, 2);
}
#endif

}

/**
 * @brief Runs deterministic positive, negative, large and versioned bridge cases.
 * @return Zero when every independent check passes.
 */
int main() {
    for (size_t count = 3; count <= 64; ++count) {
        for (uint32_t rings = 0; rings <= 4; ++rings) {
            CheckPair(count, count, rings, 0);
        }
    }
    for (size_t lower = 3; lower <= 18; ++lower) {
        for (size_t upper = 3; upper <= 18; ++upper) {
            for (uint32_t rings = 0; rings <= 3; ++rings) {
                CheckPair(lower, upper, rings, 0);
            }
        }
    }
    for (int32_t step : {-1, 1, 13, -13, INT32_MIN, INT32_MAX}) {
        CheckPair(16, 16, 2, step);
    }
    CheckAttributes();
    CheckRejection();
#if defined(TS_HAS_MODIFIER)
    CheckStack();
#endif
    CheckPair(1024, 1024, 100, 0);
    return 0;
}
