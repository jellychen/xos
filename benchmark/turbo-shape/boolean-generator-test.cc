/**
 * @file boolean-generator-test.cc
 * @brief Audits ordered polygon Booleans against independent solid and attribute invariants.
 */

#include "doctor-fixtures.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/boolean/boolean-generator.h>
#include <surface/operator/chamfer/e/op.h>
#include <surface/operator/face/weighted-subdivision.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using XOS::TS::Boolean;

/**
 * @brief Constructs an independently editable axis-aligned solid.
 * @param low Lower corner.
 * @param high Upper corner.
 * @return Closed polygon cage.
 */
std::shared_ptr<Mesh> Block(glm::vec3 low, glm::vec3 high) {
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh, low, high);
    return mesh;
}

/**
 * @brief Audits topology independently from the clipping and classification code.
 * @param mesh Returned solid.
 * @param volume Analytic signed volume.
 * @param euler Expected Euler characteristic, including handles and inner shells.
 */
void Audit(const std::shared_ptr<Mesh>& mesh, double volume, int euler) {
    RequireSurface(mesh != nullptr, "Valid expression rejected");
    CheckTopology(*mesh, 0);
    const auto characteristic =
        int64_t(mesh->VerticesCount()) - int64_t(mesh->EdgesCount()) + int64_t(mesh->FacesCount());
    RequireSurface(characteristic == euler, "Unexpected topology");
    RequireSurface(
        std::abs(Solids::Volume(*mesh) - volume) < 2e-6 * std::max(1., volume),
        "Wrong signed volume");
    RequireSurface(Doctor::Inspect(*mesh).IsClean(), "Invalid solid");
}

/**
 * @brief Returns affine coordinates with separate islands per face and input.
 * @param p Point in object space.
 * @param owner Input id.
 * @param face Original polygon index or zero for continuous vertex textures.
 * @return Independent UV oracle.
 */
glm::vec2 Chart(const Point& p, size_t owner, size_t face) {
    return {float(p[0] + .25 * p[2] + 16 * owner), float(p[1] + p[2] + 4 * face)};
}

/**
 * @brief Adds both discontinuous and continuous layers to exercise face reversal.
 * @param mesh Source cage.
 * @param owner Input id.
 */
void Paint(Mesh& mesh, unsigned owner) {
    LabelSurface(mesh, owner);
    auto corners  = mesh.AddHalfedgeProperty<glm::vec2>("h:uv:atlas", glm::vec2(0));
    auto vertices = mesh.AddVertexProperty<glm::vec2>("v:topo:uv", glm::vec2(0));
    for (auto v : mesh.Vertices()) {
        vertices.Set(v, Chart(mesh.GetPosition(v), owner, 0));
    }
    for (auto f : mesh.Faces()) {
        for (auto h : mesh.Halfedges(f)) {
            corners.Set(h, Chart(mesh.ToVertexPosition(h), owner, f.Index()));
        }
    }
}

/**
 * @brief Measures connected boundary rings without assuming an edge count after clipping.
 * @param mesh Audited through-hole model.
 * @param map Per-operand boundary selection.
 * @param count Expected number of separate cycles.
 * @param length Sum of original projected perimeters on the two caps.
 */
void Rings(const Mesh& mesh, const BooleanMap& map, size_t count, double length) {
    std::vector<std::array<Vertex, 2>> incident(mesh.VerticesSize());
    std::vector<unsigned>              degrees(mesh.VerticesSize());
    double                             sum = 0;
    for (auto edge : map.seams_) {
        const auto h = mesh.GetHalfedge(edge, 0);
        const auto u = mesh.FromVertex(h), v = mesh.ToVertex(h);
        for (auto x : {u, v}) {
            auto& degree = degrees[x.Index()];
            RequireSurface(degree < 2, "Forked seam");
            incident[x.Index()][degree++] = x == u ? v : u;
        }
        const auto& a = mesh.GetPosition(u);
        const auto& b = mesh.GetPosition(v);
        sum += std::hypot(double(a[0]) - b[0], double(a[1]) - b[1], double(a[2]) - b[2]);
    }
    RequireSurface(std::abs(sum - length) < length * 1e-6, "Incorrect perimeter");
    size_t loops = 0;
    for (auto start : mesh.Vertices()) {
        if (!degrees[start.Index()]) {
            continue;
        }
        auto   v = start;
        Vertex last;
        do {
            auto& degree = degrees[v.Index()];
            RequireSurface(degree == 2, "Open or repeated seam");
            degree           = 0;
            const auto& ends = incident[v.Index()];
            const auto  next = ends[0] == last ? ends[1] : ends[0];
            last             = v;
            v                = next;
        } while (v != start);
        ++loops;
    }
    RequireSurface(loops == count, "Wrong number of hole rims");
}

/**
 * @brief Compares variable oblique prism drills to the exact projected polygon integral.
 * @param seed Controls the cross section, phase, tilt, scale and wall thickness.
 * @param emit Export the polygon preview for the independent reference checker.
 */
void Prism(unsigned seed, bool emit = false) {
    const unsigned          n         = 3 + seed % 30;
    const float             thickness = 1 + (seed / 30 % 31) / 32.f;
    const float             tilt      = (int(seed / 930 % 17) - 8) / 32.f;
    const double            radius    = .625 + (seed / 15810 % 17) / 32.;
    const double            phase     = seed * .721402975;
    auto                    plate     = Block({-5, -3, 0}, {5, 3, thickness});
    auto                    prism     = std::make_shared<Mesh>();
    std::vector<Vertex>     bottom, top;
    std::vector<glm::dvec2> ring;
    for (unsigned i = 0; i < n; ++i) {
        const double angle = phase + 2 * std::numbers::pi * i / n;
        const double scale = (seed % 4 == 0 && i % 2 == 0) ? .625 : 1;
        const auto   round = [](double v) { return std::round(65536 * v) / 65536; };
        const auto   x     = 2 + round(radius * scale * std::cos(angle));
        const auto   y     = round(scale * std::sin(angle));
        ring.emplace_back(x, y);
        bottom.push_back(prism->AddVertex(x, y, -1));
        top.push_back(prism->AddVertex(x + tilt, y, 3));
    }
    auto reversed = bottom;
    std::reverse(reversed.begin(), reversed.end());
    RequireSurface(prism->AddFace(reversed).IsValid(), "Lower cap");
    double area = 0, length = 0;
    for (unsigned i = 0; i < n; ++i) {
        const auto j = (i + 1) % n;
        RequireSurface(
            prism->AddQuad(bottom[i], bottom[j], top[j], top[i]).IsValid(), "Prism wall");
        const auto a = ring[i], b = ring[j];
        area += .5 * (a.x * b.y - b.x * a.y);
        length += glm::length(b - a);
    }
    RequireSurface(prism->AddFace(top).IsValid(), "Upper cap");
    BooleanGenerator generator;
    const bool       pair = seed % 3 == 1;
    if (pair) {
        generator.Append(Block({-3, -1, -1}, {-1, 1, 3}));
        area += 4;
        length += 8;
    }
    generator.Append(prism);
    BooleanMap map;
    const auto result = generator.Preview(*plate, &map);
    Audit(result, (60 - area) * thickness, pair ? -2 : 0);
    Rings(*result, map, pair ? 4 : 2, 2 * length);
    const auto cage = generator.PreviewCage(*plate, &map);
    Audit(cage, (60 - area) * thickness, pair ? -2 : 0);
    Rings(*cage, map, pair ? 4 : 2, 2 * length);
    if (emit) {
        std::printf("%u %zu\n", seed, static_cast<size_t>(result->FacesCount()));
        for (auto f : result->Faces()) {
            for (auto h : result->Halfedges(f)) {
                const auto& p = result->ToVertexPosition(h);
                std::printf("%.17g %.17g %.17g ", double(p[0]), double(p[1]), double(p[2]));
            }
            std::putchar('\n');
        }
    }
}

/**
 * @brief Verifies that selected hole rims feed both a flat chamfer and a round-over.
 * @param mesh Two-hole polygon result.
 * @param map Exact current selection.
 */
void Finish(const Mesh& mesh, const BooleanMap& map) {
    for (size_t segments : {1u, 3u}) {
        Chamfer::E::BevelOptions options;
        options.width_          = .0625f;
        options.segments_count_ = segments;
        const auto patch        = Chamfer::E::BevelEdges(&mesh, map.seams_, &options);
        RequireSurface(patch && Doctor::Inspect(*patch).IsClean(), "Hole bevel rejected");
        CheckTopology(*patch, 0);
        const auto volume = Solids::Volume(*patch);
        RequireSurface(
            volume > 51.8 && volume < 52 && patch->FacesCount() > mesh.FacesCount(),
            "Bevel did not remove the rim");
        const auto cage = BooleanGenerator{}.PreviewCage(*patch);
        Audit(cage, volume, -2);
        const auto smooth = FaceOps::WeightedSubdivision::Preview(*cage, {.require_closed_ = true});
        RequireSurface(
            smooth && Doctor::Inspect(*smooth).IsClean() &&
                smooth->HasHalfedgeProperty("h:uv:atlas") &&
                smooth->HasHalfedgeProperty("h:topo:uv") &&
                smooth->FacesCount() == cage->HalfedgesCount(),
            "Bevel then subdivision");
        CheckTopology(*smooth, 0);
        RequireSurface(
            int64_t(smooth->VerticesCount()) - int64_t(smooth->EdgesCount()) +
                    int64_t(smooth->FacesCount()) ==
                -2,
            "Smoothed holes closed");
    }
}

/**
 * @brief Exercises samples where each fast winding ray strikes a different solid corner.
 */
void Grazing() {
    const auto                          box = Block({-.125f, -.125f, 0}, {.125f, .125f, .25f});
    constexpr std::array<glm::ivec3, 4> directions{
        {{10000000, 3198231, 1789360},
         {-1937500, 10000000, 6624617},
         {927280, -3191570, 10000000},
         {10000000, -5995100, -4132900}}
    };
    for (bool enclosed : {false, true}) {
        const auto obstacle = std::make_shared<Mesh>();
        if (enclosed) {
            Solids::Box(*obstacle, {-2, -2, -2}, {2, 2, 2});
        }
        for (auto direction : directions) {
            const auto p = glm::vec3(direction) / 8388608.f;
            const auto q = p + glm::sign(p) * .125f;
            Solids::Box(*obstacle, glm::min(p, q), glm::max(p, q), true, true, enclosed);
        }
        BooleanGenerator generator;
        generator.Append(obstacle, Boolean::UNION);
        const double small = 1. / 64, corners = 4. / 512;
        Audit(generator.Preview(*box), enclosed ? 64 - corners : small + corners, 10);
        RequireSurface(generator.SetOperation(0, Boolean::INTERSECTION), "Grazing intersection");
        const auto common = generator.Preview(*box);
        if (enclosed) {
            Audit(common, small, 2);
        } else {
            RequireSurface(common && common->FacesCount() == 0, "Spurious grazing overlap");
        }
        RequireSurface(generator.SetOperation(0, Boolean::B_NOT_A), "Grazing cavity");
        Audit(
            generator.Preview(*box), enclosed ? 64 - corners - small : corners, enclosed ? 12 : 8);
    }
}

/**
 * @brief Verifies nearly coplanar oblique intersections against an analytic wedge integral.
 */
void Wedges() {
    for (unsigned i = 0; i < 128; ++i) {
        const float slope  = std::ldexp(1.f, -4 - int(i % 12));
        const float shift  = (int(i % 17) - 8) / 16.f;
        const float center = i % 2 ? 128.f : -16.f;
        const auto  plate  = Block({center - 1, -1, -1}, {center + 1, 1, 0});
        auto        cutter = Block({center - 2, -2, 0}, {center + 2, 2, 1});
        for (auto v : cutter->Vertices()) {
            auto p = cutter->GetPosition(v);
            if (!p[2]) {
                p[2] = slope * (p[0] - center - shift);
                cutter->SetPosition(v, p);
            }
        }
        const double     overlap = slope * (1. + shift) * (1. + shift);
        const double     other   = 16 * (1. + slope * shift);
        BooleanGenerator generator;
        generator.Append(cutter, Boolean::INTERSECTION);
        const auto common = generator.Preview(*plate);
        Audit(common, overlap, 2);
        RequireSurface(
            std::abs(Solids::Volume(*common) - overlap) < 1e-9 * overlap, "Thin wedge changed");
        for (auto op : {Boolean::UNION, Boolean::A_NOT_B, Boolean::B_NOT_A}) {
            RequireSurface(generator.SetOperation(0, op), "Wedge operation");
            const double total =
                (op == Boolean::B_NOT_A ? 0 : 4) + (op == Boolean::A_NOT_B ? 0 : other);
            Audit(generator.Preview(*plate), total - overlap, 2);
        }
    }
}

/**
 * @brief Checks changing operands, reordered noncommutative sets and all empty-set cases.
 */
void Algebra() {
    const auto       a     = Block({0, 0, 0}, {2, 2, 2});
    const auto       b     = Block({1, 0, 0}, {3, 2, 2});
    const auto       c     = Block({5, 0, 0}, {6, 1, 1});
    const auto       empty = std::make_shared<Mesh>();
    BooleanGenerator generator;
    RequireSurface(
        generator.Append(nullptr) == SIZE_MAX && !generator.Insert(1, b, Boolean::UNION) &&
            !generator.Move(1, 0) && !generator.Remove(0) &&
            !generator.Replace(0, c, Boolean::A_NOT_B) && !generator.SetEnabled(1, true) &&
            !generator.SetOperation(2, Boolean::XOR),
        "Invalid edit accepted");
    RequireSurface(generator.Append(b, Boolean::UNION) == 0, "Missing first stage");
    Audit(generator.Preview(*a), 12, 2);
    for (auto op : {Boolean::A_NOT_B, Boolean::B_NOT_A, Boolean::INTERSECTION, Boolean::XOR}) {
        RequireSurface(generator.SetOperation(0, op), "Change operation");
        Audit(generator.Preview(*a), op == Boolean::XOR ? 8 : 4, op == Boolean::XOR ? 4 : 2);
    }
    RequireSurface(generator.Replace(0, c, Boolean::INTERSECTION), "Replace");
    const auto none = generator.Preview(*a);
    RequireSurface(
        none && !none->FacesCount() && !none->EdgesCount() && !none->VerticesCount(),
        "Empty intersection");
    generator.Append(b, Boolean::UNION);
    BooleanMap map;
    Audit(generator.Preview(*a, &map), 8, 2);
    RequireSurface(
        map.faces_[0].operand_ == 2 && generator.Recomputed() == 1,
        "Wrong owner after empty intermediate");
    RequireSurface(generator.Move(1, 0), "Reorder");
    const auto reordered = generator.Preview(*a);
    RequireSurface(
        reordered && !reordered->FacesCount() && generator.Recomputed() == 2,
        "Reordered expression");
    RequireSurface(generator.Move(0, 1) && generator.SetEnabled(0, false), "Disable");
    Audit(generator.Preview(*a, &map), 12, 2);
    for (const auto& origin : map.faces_) {
        RequireSurface(origin.operand_ != 1, "Disabled operand owns faces");
    }
    RequireSurface(generator.Remove(0), "Remove");
    Audit(generator.Preview(*a, &map), 12, 2);
    for (const auto& origin : map.faces_) {
        RequireSurface(origin.operand_ < 2, "Removed operand number survived");
    }
    for (auto op :
         {Boolean::UNION,
          Boolean::A_NOT_B,
          Boolean::B_NOT_A,
          Boolean::INTERSECTION,
          Boolean::XOR}) {
        RequireSurface(generator.Replace(0, empty, op), "Empty right operand");
        const auto right = generator.Preview(*a);
        RequireSurface(
            right && right->FacesCount() ==
                         (op == Boolean::B_NOT_A || op == Boolean::INTERSECTION ? 0 : 6),
            "Empty right semantics");
        RequireSurface(generator.Replace(0, a, op), "Empty left operand");
        const auto left = generator.Preview(*empty);
        RequireSurface(
            left && left->FacesCount() ==
                        (op == Boolean::A_NOT_B || op == Boolean::INTERSECTION ? 0 : 6),
            "Empty left semantics");
        const auto same = generator.Preview(*a);
        RequireSurface(
            same &&
                same->FacesCount() == (op == Boolean::UNION || op == Boolean::INTERSECTION ? 6 : 0),
            "Identity semantics");
    }
    generator.Clear();
    const auto outer = Block({-2, -2, -2}, {4, 4, 4});
    const auto core  = Block({.5, .5, .5}, {1.5, 1.5, 1.5});
    generator.Append(core);
    generator.Append(outer, Boolean::B_NOT_A);
    Audit(generator.Preview(*a, &map), 209, 6);
    RequireSurface(map.seams_.empty(), "Uncut shell got a seam");
    for (auto f : map.faces_) {
        RequireSurface(f.reversed_ == (f.operand_ == 0), "Incorrect reversal parity");
    }
}

/**
 * @brief Checks physical slots, suffix invalidation, version isolation and exact rollback.
 */
void History() {
    const auto plate  = Block({-5, -3, 0}, {5, 3, 1});
    const auto first  = Block({-3, -1, -1}, {-1, 1, 2});
    const auto second = Block({7, 0, 0}, {8, 1, 1});
    Solids::Box(*second, {1, -1, -1}, {3, 1, 2});
    const std::array removed{Face(0), Face(1), Face(2), Face(3), Face(4), Face(5)};
    RequireSurface(
        second->TryDeleteFaces(removed) && second->FacesCount() < second->FacesSize(),
        "Sparse cutter fixture");
    Paint(*plate, 0);
    Paint(*first, 1);
    Paint(*second, 2);
    auto             label = second->GetFaceProperty<uint32_t>("f:sample");
    BooleanGenerator generator;
    generator.Append(first);
    generator.Append(second);
    BooleanMap map;
    const auto initial = generator.Preview(*plate, &map);
    Audit(initial, 52, -2);
    const auto state     = SurfaceState(*initial);
    const auto firstCage = generator.PreviewCage(*plate);
    Audit(firstCage, 52, -2);
    const auto cageState = SurfaceState(*firstCage);
    BooleanMap cageMap;
    const auto secondCage = generator.PreviewCage(*plate, &cageMap);
    RequireSurface(
        secondCage && secondCage->SharesStateWith(*firstCage) &&
            cageMap.faces_.size() == firstCage->FacesSize() && !cageMap.seams_.empty(),
        "Repeated cage lost provenance");
    firstCage->SetPosition(Vertex(0), Point(0, 0, 0));
    const auto untouched = generator.PreviewCage(*plate);
    RequireSurface(
        untouched && SurfaceState(*untouched) == cageState, "Cage write escaped snapshot");
    const auto original = second->MakeSnapshot();
    const auto oldMap   = map;
    for (auto face : second->Faces()) {
        label.Set(face, 17);
    }
    auto edited = generator.Preview(*plate, &map);
    Audit(edited, 52, -2);
    RequireSurface(
        generator.Recomputed() == 1 && map.faces_ == oldMap.faces_ && map.seams_ == oldMap.seams_,
        "Property cache invalidation");
    const auto labels = edited->GetFaceProperty<uint32_t>("f:sample");
    unsigned   walls  = 0;
    for (auto face : edited->Faces()) {
        const auto& origin = map.faces_[face.Index()];
        if (origin.operand_ == 2) {
            RequireSurface(
                origin.face_ >= 6 && origin.face_ < 12 && labels[face] == 17,
                "Sparse label lookup");
            ++walls;
        }
    }
    RequireSurface(walls == 4, "Missing sparse cutter walls");
    edited->SetPosition(Vertex(0), Point(0, 0, 0));
    for (auto v : second->Vertices()) {
        auto p = second->GetPosition(v);
        if (p[0] == 3) {
            p[0] = 4;
            second->SetPosition(v, p);
        }
    }
    Audit(generator.Preview(*plate), 50, -2);
    RequireSurface(generator.Recomputed() == 1, "Unchanged prefix rebuilt");
    Audit(generator.PreviewCage(*plate), 50, -2);
    *second             = *original;
    const auto restored = generator.Preview(*plate, &map);
    RequireSurface(
        restored && SurfaceState(*restored) == state && SurfaceState(*initial) == state &&
            map.faces_ == oldMap.faces_ && map.seams_ == oldMap.seams_,
        "Live cutter undo");
    BooleanMap restoredMap;
    const auto restoredCage = generator.PreviewCage(*plate, &restoredMap);
    RequireSurface(
        restoredCage && SurfaceState(*restoredCage) == cageState &&
            restoredMap.faces_ == cageMap.faces_ && restoredMap.seams_ == cageMap.seams_,
        "Stale cage after cutter undo");
    plate->GetFaceProperty<uint32_t>("f:sample").Set(Face(0), 99);
    Audit(generator.Preview(*plate), 52, -2);
    RequireSurface(generator.Recomputed() == 2, "Base did not invalidate entire stack");
}

/**
 * @brief Prevents publication of non-solid operands, contact-only joins and invalid schemas.
 */
void Rejections() {
    const auto base = Block({0, 0, 0}, {1, 1, 1});
    Paint(*base, 0);
    const auto saved = base->MakeSnapshot();
    const auto state = SurfaceState(*base);
    const auto open  = std::make_shared<Mesh>();
    Solids::Box(*open, {0, 0, 0}, {1, 1, 1}, false);
    const auto inward = std::make_shared<Mesh>();
    Solids::Box(*inward, {0, 0, 0}, {1, 1, 1}, true, true, true);
    auto wrong = Block({2, 0, 0}, {3, 1, 1});
    wrong->AddFaceProperty<float>("f:sample", 0);
    auto invalid = Block({2, 0, 0}, {3, 1, 1});
    invalid->AddHalfedgeProperty<glm::vec2>(
        "h:uv:atlas", glm::vec2(std::numeric_limits<float>::quiet_NaN()));
    BooleanMap map;
    map.faces_.push_back({99, 1, true});
    map.seams_.push_back(Edge(17));
    const auto       original = map;
    BooleanGenerator generator;
    for (auto bad :
         {open, inward, wrong, invalid, Block({1, 1, 1}, {2, 2, 2}), Block({1, 1, 0}, {2, 2, 1})}) {
        generator.Clear();
        generator.Append(bad, Boolean::UNION);
        RequireSurface(
            !generator.Preview(*base, &map) && !generator.PreviewCage(*base, &map) &&
                !generator.Apply(*base, &map) && generator.Count() == 1 &&
                base->SharesStateWith(*saved) && SurfaceState(*base) == state &&
                map.faces_ == original.faces_ && map.seams_ == original.seams_,
            "Rejected edit leaked");
        RequireSurface(
            generator.SetEnabled(0, false) && generator.Apply(*base, &map) &&
                base->SharesStateWith(*saved),
            "Disabled bad operand");
        map = original;
    }
}

/**
 * @brief Verifies original ownership, seam selection, chart continuity and checked undo.
 */
void Drilling() {
    auto plate  = Block({-5, -3, 0}, {5, 3, 1});
    auto first  = Block({-3, -1, -1}, {-1, 1, 2});
    auto second = Block({1, -1, -1}, {3, 1, 2});
    Paint(*plate, 0);
    Paint(*first, 1);
    Paint(*second, 2);
    const auto       saved = plate->MakeSnapshot();
    const auto       state = SurfaceState(*plate);
    BooleanGenerator generator;
    generator.Append(first);
    generator.Append(second);
    BooleanMap map;
    auto       result = generator.Preview(*plate, &map);
    Audit(result, 52, -2);
    RequireSurface(
        generator.Recomputed() == 2 && map.faces_.size() == result->FacesSize() &&
            map.seams_.size() >= 16,
        "Incorrect hole correspondence");
    const auto vertices = result->GetVertexProperty<uint32_t>("v:sample");
    const auto edges    = result->GetEdgeProperty<uint32_t>("e:sample");
    const auto sides    = result->GetHalfedgeProperty<uint32_t>("h:sample");
    const auto labels   = result->GetFaceProperty<uint32_t>("f:sample");
    const auto corners  = result->GetHalfedgeProperty<glm::vec2>("h:uv:atlas");
    const auto promoted = result->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    RequireSurface(vertices && edges && sides && labels && corners && promoted, "Dropped property");
    const std::array owners{plate, first, second};
    for (auto f : result->Faces()) {
        const auto& origin = map.faces_[f.Index()];
        RequireSurface(
            origin.operand_ <= 2 && origin.face_ < 6 && origin.reversed_ == (origin.operand_ != 0),
            "Wrong wall reversal");
        RequireSurface(
            labels[f] == (origin.operand_ + 1) * 65537u + origin.face_, "Lost face label");
        for (auto h : result->Halfedges(f)) {
            const auto& p      = result->ToVertexPosition(h);
            const auto& owner  = *owners[origin.operand_];
            uint32_t    vertex = 0, corner = 0;
            for (auto old : owner.Halfedges(Face(origin.face_))) {
                const auto& q = owner.ToVertexPosition(old);
                if (p[0] == q[0] && p[1] == q[1] && p[2] == q[2]) {
                    vertex = owner.GetVertexProperty<uint32_t>("v:sample")[owner.ToVertex(old)];
                    corner = owner.GetHalfedgeProperty<uint32_t>("h:sample")[old];
                }
            }
            RequireSurface(
                vertices[result->ToVertex(h)] == vertex && sides[h] == corner,
                "Incorrect copied or new corner");
            const auto& q = result->GetPosition(result->FromVertex(h));
            if (origin.operand_ && p[2] != q[2]) {
                const auto value = edges[result->GetEdge(h)];
                RequireSurface(value / 65537u == origin.operand_ + 1, "Lost clipped edge label");
            }
            RequireSurface(
                glm::length(corners[h] - Chart(p, origin.operand_, origin.face_)) < 1e-5f,
                "Wrong corner UV");
            RequireSurface(
                glm::length(promoted[h] - Chart(p, origin.operand_, 0)) < 1e-5f,
                "Wrong vertex UV at seam");
        }
    }
    Rings(*result, map, 4, 32);
    for (auto edge : map.seams_) {
        RequireSurface(edges[edge] == 0, "New seam inherited an unrelated edge");
        const auto  h = result->GetHalfedge(edge, 0);
        const auto& p = result->ToVertexPosition(h);
        const auto& q = result->ToVertexPosition(result->OppositeHalfedge(h));
        RequireSurface(
            p[2] == q[2] && (p[2] == 0 || p[2] == 1) && std::abs(p[0]) <= 3 && std::abs(p[1]) <= 1,
            "Internal bridge selected as cut");
    }
    const auto expected = SurfaceState(*result);
    Finish(*result, map);
    result = generator.PreviewCage(*plate, &map);
    Audit(result, 52, -2);
    RequireSurface(result->FacesSize() == map.faces_.size(), "Partition provenance lost");
    for (auto face : result->Faces()) {
        const auto& origin = map.faces_[face.Index()];
        RequireSurface(
            result->GetFaceProperty<uint32_t>("f:sample")[face] ==
                (origin.operand_ + 1) * 65537u + origin.face_,
            "Partition label");
        for (auto h : result->Halfedges(face)) {
            const auto uv = result->GetHalfedgeProperty<glm::vec2>("h:uv:atlas")[h];
            RequireSurface(
                glm::length(
                    uv - Chart(result->ToVertexPosition(h), origin.operand_, origin.face_)) < 1e-5f,
                "Partition UV changed");
        }
    }
    Rings(*result, map, 4, 32);
    RequireSurface(
        FaceOps::WeightedSubdivision::SetSharpness(*result, map.seams_, 2),
        "Cannot mark cut creases");
    const auto smooth = FaceOps::WeightedSubdivision::Preview(*result, {.require_closed_ = true});
    RequireSurface(smooth && Doctor::Inspect(*smooth).IsClean(), "Cut crease subdivision");
    CheckTopology(*smooth, 0);
    RequireSurface(
        plate->SharesStateWith(*saved) && SurfaceState(*plate) == state, "Preview changed base");
    RequireSurface(
        generator.Apply(*plate, &map) && generator.Count() == 0 && generator.Recomputed() == 0 &&
            SurfaceState(*plate) == expected,
        "Preview alias or stale apply");
    *plate = *saved;
    RequireSurface(
        plate->SharesStateWith(*saved) && SurfaceState(*plate) == state, "Undo mismatch");
}

}

/**
 * @brief Runs analytic and transactional checks.
 * @param argc Number of arguments.
 * @param argv Generated case count and starting seed, or --reference to export the audit set.
 * @return Zero only after every audit passes.
 */
int main(int argc, char** argv) {
    unsigned seed = 0;
    try {
        Drilling();
        Algebra();
        Grazing();
        Wedges();
        History();
        Rejections();
        /*
         * The second cut puts a rounded intersection next to a rim corner.
         * An unrepaired diagonal produces a sliver below Doctor's length tolerance.
         */
        seed = 90478;
        Prism(seed);
        if (argc > 1 && std::string_view(argv[1]) == "--reference") {
            for (unsigned i = 0; i < 128; ++i) {
                seed = i == 127 ? 90478 : i * 7919 % 100000;
                Prism(seed, true);
            }
            return 0;
        }
        const unsigned count = argc > 1 ? std::stoul(argv[1]) : 128;
        const unsigned first = argc > 2 ? std::stoul(argv[2]) : 0;
        for (seed = first; seed < first + count; ++seed) {
            Prism(seed);
        }
        std::printf("Boolean generator passed %zu prisms from seed %u\n", size_t(count), first);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "seed %u: %s\n", seed, error.what());
        return 1;
    }
}
