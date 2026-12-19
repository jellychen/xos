/**
 * @file symmetry-test.cc
 * @brief Exercises reflected solids, open chains, seam UVs, history and modifier evaluation.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/algorithms/normals.h>
#include <surface/doctor/doctor.h>
#include <surface/modifier/modifier-stack.h>
#include <surface/modifier/symmetry.h>
#include <surface/operator/face/weighted-subdivision.h>

#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <string_view>
#include <limits>
#include <numbers>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Checks complete lineage including original edge tags and reflected incoming UVs.
 */
void CheckHistory() {
    Mesh cage;
    Solids::Box(cage, {0, 0, 0}, {1, 1, 1}, false, true);
    LabelSurface(cage, 6);
    VertexNormals(cage);
    auto uv     = cage.AddVertexProperty<glm::vec2>("v:uv:light", glm::vec2(0));
    auto chart  = cage.AddHalfedgeProperty<glm::vec2>("h:topo:uv", glm::vec2(0));
    auto crease = cage.AddEdgeProperty<Scalar>("e:crease", 0);
    for (auto v : cage.Vertices()) {
        uv.Set(v, {float(v.Index()) / 16, .25f});
    }
    for (auto h : cage.Halfedges()) {
        if (!cage.IsBoundary(h)) {
            chart.Set(h, {float(h.Index()), float(cage.GetFace(h).Index())});
        }
    }
    for (auto e : cage.Edges()) {
        if (cage.IsBoundary(e)) {
            crease.Set(e, 10);
        }
    }
    const auto     before   = cage.MakeSnapshot();
    const auto     original = SurfaceState(cage);
    SymmetryMap    map;
    const Symmetry mirror{
        .normal_ = {0, 0, 2},
          .flip_u_ = true
    };
    RequireSurface(mirror.Apply(cage, &map), "Half box refused");
    CheckTopology(cage, 0, 2);
    RequireSurface(
        cage.VerticesCount() == 12 && cage.EdgesCount() == 20 && cage.FacesCount() == 10 &&
            std::abs(Solids::Volume(cage) - 2) < 1e-9 && Doctor::Inspect(cage).IsClean(),
        "Incorrect welded solid");

    /*
     * The reflected incoming side belongs to the next original side in reverse.
     * Compare positions and original labels independently of the map implementation.
     */
    const auto light   = cage.GetHalfedgeProperty<glm::vec2>("h:uv:light");
    const auto corners = cage.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    const auto labels  = cage.GetHalfedgeProperty<uint32_t>("h:sample");
    const auto edges   = cage.GetEdgeProperty<uint32_t>("e:sample");
    const auto faces   = cage.GetFaceProperty<uint32_t>("f:sample");
    const auto control = before->GetVertexProperty<glm::vec2>("v:uv:light");
    for (auto h : before->Halfedges()) {
        const auto reversed = map.reversed_[h.Index()];
        RequireSurface(edges[cage.GetEdge(reversed)] == edges[cage.GetEdge(h)], "Lost edge tag");
        if (before->IsBoundary(h)) {
            RequireSurface(
                reversed == before->OppositeHalfedge(h) && !map.Corner(*before, h).IsValid(),
                "Seam was duplicated");
            continue;
        }
        const auto other = map.Corner(*before, h);
        const auto v     = before->ToVertex(h);
        const auto copy  = map.vertices_[v.Index()];
        const auto p     = before->GetPosition(v);
        const auto q     = cage.GetPosition(copy);
        const auto f     = before->GetFace(h);
        RequireSurface(
            cage.ToVertex(other) == copy && p[0] == q[0] && p[1] == q[1] && p[2] == -q[2] &&
                cage.GetFace(other) == map.faces_[f.Index()] &&
                faces[cage.GetFace(other)] == faces[f] && labels[h] == labels[other],
            "Wrong corner lineage");
        RequireSurface(
            light[h] == control[v] && light[other] == glm::vec2(1 - control[v].x, .25f) &&
                corners[other] == glm::vec2(1 - float(h.Index()), float(f.Index())),
            "UV crossed seam");
    }
    const auto saved    = cage.MakeSnapshot();
    const auto accepted = SurfaceState(cage);
    cage                = *before;
    RequireSurface(
        SurfaceState(cage) == original && !cage.HasHalfedgeProperty("h:uv:light"),
        "Undo lost original chart");
    cage = *saved;
    RequireSurface(
        SurfaceState(cage) == accepted && SurfaceState(*before) == original,
        "Redo changed reflected topology");

    /*
     * A cached preview must be independent from caller mutations. A failed
     * reorder must leave both the editable control cage and stack intact.
     */
    cage = *before;
    ModifierStack stack;
    stack.Append(mirror);
    stack.Append([](auto& mesh) {
        return FaceOps::WeightedSubdivision::Apply(*mesh, {.levels_ = 2, .require_closed_ = true});
    });
    auto preview = stack.Preview(cage);
    RequireSurface(
        preview && preview->FacesCount() == 160 && Doctor::Inspect(*preview).IsClean(),
        "Symmetry followed by subdivision");
    CheckTopology(*preview, 0, 2);
    const auto expected = SurfaceState(*preview);
    const auto values   = preview->GetHalfedgeProperty<glm::vec2>("h:uv:light");
    size_t     seam     = 0;
    for (auto e : preview->Edges()) {
        const auto h = preview->GetHalfedge(e, 0);
        if (preview->GetEdgeProperty<Scalar>("e:crease")[e] == 10) {
            const auto other = preview->PrevHalfedge(preview->OppositeHalfedge(h));
            RequireSurface(
                values[h].x + values[other].x == 1 && values[h].x != values[other].x,
                "Subdivided UV seam averaged");
            ++seam;
        }
    }
    RequireSurface(seam == 16, "Permanent crease lost");
    preview->SetPosition(Vertex(0), Point(9, 9, 9));
    RequireSurface(
        SurfaceState(*stack.Preview(cage)) == expected && stack.MoveDown(0) && !stack.Apply(cage) &&
            stack.Count() == 2 && SurfaceState(cage) == original && stack.MoveUp(1) &&
            stack.Apply(cage) && SurfaceState(cage) == expected && stack.IsEmpty(),
        "Stack failure or preview leaked");
}

/**
 * @brief Checks open patches, single-point contact and transactional rejection.
 */
void CheckRejections() {
    Mesh       mesh;
    const auto a = mesh.AddVertex(0, 0, 0), b = mesh.AddVertex(1, 0, 0);
    const auto c = mesh.AddVertex(1, 1, 0), d = mesh.AddVertex(0, 1, 0);
    RequireSurface(mesh.AddFace({a, b, c, d}).IsValid(), "Sheet");
    const Symmetry open{.require_closed_ = false};
    const auto     patch = open.Preview(mesh);
    RequireSurface(
        patch && patch->VerticesCount() == 6 && patch->FacesCount() == 2, "Open seam failed");
    CheckTopology(*patch, 1, 1);

    SymmetryMap untouched;
    untouched.faces_.push_back(Face(123));
    const auto reject = [&](const Symmetry& op) {
        const auto saved = mesh.MakeSnapshot();
        RequireSurface(
            !op.Apply(mesh, &untouched) && mesh.SharesStateWith(*saved) &&
                untouched.faces_.size() == 1 && untouched.faces_[0] == Face(123),
            "Unsafe symmetry published");
    };
    reject({});
    reject({
        .normal_ = {0, 0, 0},
          .require_closed_ = false
    });
    reject({.offset_ = .5, .require_closed_ = false});
    reject({.weld_distance_ = -1, .require_closed_ = false});
    reject({
        .normal_ = {0, 0, 1},
          .require_closed_ = false
    });
    reject({.offset_ = std::numeric_limits<double>::infinity()});
    mesh.SetPosition(d, Point(.125, 1, 0));
    reject(open);
    mesh.clear();
    Solids::Box(mesh, {0, 0, 0}, {1, 1, 1}, false, true, true);
    reject({
        .normal_ = {0, 0, 1}
    });
    mesh.clear();
    Solids::Box(mesh, {1, 0, 0}, {2, 1, 1});
    const auto pair = Symmetry{}.Preview(mesh);
    RequireSurface(
        pair && Doctor::Inspect(*pair).IsClean() && std::abs(Solids::Volume(*pair) - 2) < 1e-9,
        "Separated components");
    CheckTopology(*pair, 0, 4);

    /*
     * Rescaling a plane equation cannot change the reflected volume, even if
     * computing the length of the unscaled normal would overflow or underflow.
     */
    for (double scale :
         {std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::max()}) {
        Symmetry diagonal;
        diagonal.normal_     = {scale, scale, 0};
        const auto reflected = diagonal.Preview(mesh);
        RequireSurface(
            reflected && std::abs(Solids::Volume(*reflected) - 2) < 1e-9,
            "Plane normalization changed volume");
    }
}

/**
 * @brief Rotates a half prism onto offset planes and verifies its analytic volume.
 * @param seed Determines degree, height, radius, plane and winding of the retained half.
 */
void CheckPrism(unsigned seed) {
    Mesh                cage;
    const unsigned      count  = 3 + seed % 31;
    const double        radius = .5 + (seed % 127) / 64., height = .5 + (seed % 107) / 64.;
    const double        offset = double(int(seed % 17) - 8) / 8;
    const double        angle  = seed * .125;
    const glm::dvec3    n(std::cos(angle), std::sin(angle), 0);
    const glm::dvec3    u(-n.y, n.x, 0), v(0, 0, 1);
    const double        step = 2 * std::numbers::pi / count;
    std::vector<Vertex> lower, upper;
    for (unsigned i = 0; i < count; ++i) {
        const auto p   = radius * (u * std::cos(i * step) + v * std::sin(i * step));
        const auto add = [&](double z) {
            const auto q = p + n * (offset + z);
            return cage.AddVertex(q.x, q.y, q.z);
        };
        lower.push_back(add((i % 2 ? 1 : -1) * 1e-6));
        upper.push_back(add(height));
    }
    for (unsigned i = 0; i < count; ++i) {
        const auto j = (i + 1) % count;
        RequireSurface(
            cage.AddFace({lower[i], lower[j], upper[j], upper[i]}).IsValid(), "Prism side");
    }
    RequireSurface(cage.AddFace(upper).IsValid(), "Prism cap");
    const double   sign = seed % 2 ? -1 : 1;
    const Symmetry op{.normal_ = sign * n, .offset_ = sign * offset, .weld_distance_ = 2e-6};
    const auto     result   = op.Preview(cage);
    const double   expected = count * std::sin(step) * radius * radius * height;
    RequireSurface(
        result && result->VerticesCount() == 3 * count && result->FacesCount() == 2 * (count + 1) &&
            std::abs(Solids::Volume(*result) - expected) < 2e-6 * expected,
        "Oblique prism mismatch");
    CheckTopology(*result, 0, 2);
}

/**
 * @brief Emits dyadic frustum corners and UVs for an independent mirror comparison.
 * @param seed Chooses the axis, texture flips, taper, shear and depth.
 */
void WriteReference(unsigned seed) {
    Mesh mesh;
    Solids::Box(mesh, {0, 0, 0}, {1, 1, 1}, false, true);
    const auto axis = seed % 3;
    for (auto v : mesh.Vertices()) {
        const auto p = mesh.GetPosition(v);
        Point      q;
        q[axis]           = p[2] * (1 + seed / 12);
        q[(axis + 1) % 3] = p[0] + p[2] * (1 - 2 * p[0]) * Scalar(seed % 5) / 16;
        q[(axis + 2) % 3] = p[1] + p[2] * Scalar(seed % 7) / 16;
        mesh.SetPosition(v, q);
    }
    auto uv = mesh.AddHalfedgeProperty<glm::vec2>("h:topo:uv", glm::vec2(0));
    for (auto f : mesh.Faces()) {
        for (auto h : mesh.Halfedges(f)) {
            const auto v = mesh.ToVertex(h).Index();
            uv.Set(h, {(v + 1) / 16.f, (f.Index() + 1) / 8.f});
        }
    }
    Symmetry op{
        .normal_ = glm::dvec3(0), .flip_u_ = bool(seed / 3 % 2), .flip_v_ = bool(seed / 6 % 2)};
    op.normal_[axis] = 1;
    RequireSurface(op.Apply(mesh), "Reference frustum rejected");
    CheckTopology(mesh, 0, 2);
    const auto values = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    std::printf("%zu %zu %zu\n", mesh.VerticesCount(), mesh.EdgesCount(), mesh.FacesCount());
    for (auto f : mesh.Faces()) {
        for (auto h : mesh.Halfedges(f)) {
            const auto p   = mesh.GetPosition(mesh.ToVertex(h));
            const auto tex = values[h];
            std::printf(
                "%.9g %.9g %.9g %.9g %.9g ",
                double(p[0]),
                double(p[1]),
                double(p[2]),
                double(tex.x),
                double(tex.y));
        }
        std::puts("");
    }
}

}

/**
 * @brief Runs the symmetry pipeline in release and instrumented builds.
 * @param argc Argument count.
 * @param argv Optional number of oblique prisms or --reference for the comparison stream.
 * @return Zero if every topology, attribute and history check passes.
 */
int main(int argc, char** argv) {
    unsigned seed = 0;
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--reference") {
            for (; seed < 96; ++seed) {
                WriteReference(seed);
            }
            return 0;
        }
        CheckHistory();
        CheckRejections();
        const auto count = argc > 1 ? std::stoul(argv[1]) : 128;
        RequireSurface(count > 0 && count <= 1000000, "Invalid count");
        for (; seed < count; ++seed) {
            CheckPrism(seed);
        }
        std::printf("symmetry=%u stack_faces=160 sharp_segments=16\n", seed);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "symmetry seed=%u %s\n", seed, error.what());
        return 1;
    }
}
