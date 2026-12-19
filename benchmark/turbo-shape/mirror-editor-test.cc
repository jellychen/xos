/**
 * @file mirror-editor-test.cc
 * @brief Compares disabled routing byte for byte and exercises full mirror neighborhoods.
 */

#include "doctor-fixtures.h"
#include "mirror-equivalence.h"
#include "surface-sample.h"
#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/modifier/mirror-editor.h>
#include <surface/operator/face/knife.h>
#include <surface/operator/operator.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <numbers>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;

/**
 * @brief Creates a marked half-box with the open rim on the XY plane.
 * @return Independent control version.
 */
std::shared_ptr<Mesh> Half() {
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh, {-1, -1, 0}, {1, 1, 1}, false, true);
    LabelSurface(*mesh, 17);
    return mesh;
}

/**
 * @brief Constructs the clipping configuration shared by these controls.
 * @return Z mirror with closed output.
 */
Mirror Settings() {
    Mirror mirror;
    mirror.axes_           = {false, false, true};
    mirror.clipping_       = true;
    mirror.require_closed_ = true;
    return mirror;
}

/**
 * @brief Requires exact equality with an ordinary edit for absent, all-off and disabled mirrors.
 * @param count Number of labeled controls.
 */
void CheckDisabled(unsigned count) {
    unsigned comparisons = 0;
    for (unsigned i = 0; i < count; ++i) {
        Mesh base;
        Solids::Box(base, {-1, -1, -1}, {1 + float(i % 13) / 16, 1, 1 + float(i % 7) / 16});
        LabelSurface(base, i);
        const auto       original = SurfaceState(base);
        const std::array vertices{Vertex(0), Vertex(1)};
        const std::array edges{Edge(0)};
        const std::array faces{Face(5)};
        glm::mat4        matrix(1.f);
        matrix[3][0]                  = .0625f;
        const float              size = .03125f + (i % 5) * .00390625f;
        Chamfer::E::BevelOptions bevel;
        bevel.width_          = size;
        bevel.segments_count_ = 1 + i % 3;
        const auto compare    = [&](auto direct, auto routed) {
            auto       ordinary = base.MakeSnapshot();
            const bool expected = direct(ordinary);
            RequireSurface(expected, "Unexpected direct operator failure");
            const auto result = SurfaceState(*ordinary);
            for (int policy = 0; policy < 3; ++policy) {
                ++comparisons;
                auto         actual = base.MakeSnapshot();
                MirrorEditor editor(actual);
                if (policy == 1) {
                    Mirror off = Settings();
                    off.axes_  = glm::bvec3(false);
                    editor.SetMirror(off);
                } else if (policy == 2) {
                    editor.SetMirror(Settings());
                    editor.SetMirror(std::nullopt);
                }
                RequireSurface(
                    !editor.Enabled() && routed(editor) == expected &&
                        SurfaceState(*actual) == result && SurfaceState(base) == original,
                    "Disabled route changed geometry or properties");
                const auto saved = actual->MakeSnapshot();
                *actual          = base;
                RequireSurface(SurfaceState(*actual) == original, "Disabled undo changed");
                *actual = *saved;
                RequireSurface(SurfaceState(*actual) == result, "Disabled redo changed");
            }
        };
        compare(
            [&](auto& m) {
                return VertexOps::OP(m).Transform(vertices.data(), vertices.size(), matrix);
            },
            [&](auto& editor) { return editor.Transform(vertices, matrix); });
        compare(
            [&](auto& m) { return EdgeOps::OP(m).Transform(edges.data(), edges.size(), matrix); },
            [&](auto& editor) { return editor.Transform(edges, matrix); });
        compare(
            [&](auto& m) {
                std::vector<Vertex> selection;
                return FaceOps::OP(m).StatisticsAllVertices(
                           faces.data(), faces.size(), selection) &&
                       VertexOps::OP(m).Transform(selection.data(), selection.size(), matrix);
            },
            [&](auto& editor) { return editor.Transform(faces, matrix); });
        compare(
            [&](auto& m) {
                auto context = std::make_shared<FaceOps::OPHauloutContext>(m);
                return FaceOps::OP(m).Inset(faces.data(), 1, false, context) &&
                       context->SetOffset(size);
            },
            [&](auto& editor) { return editor.Inset(faces, size); });
        compare(
            [&](auto& m) {
                auto context = std::make_shared<FaceOps::OPExtrudeContext>(m);
                return FaceOps::OP(m).Extrude(faces.data(), 1, context) &&
                       context->SetOffset(size, true);
            },
            [&](auto& editor) { return editor.Extrude(faces, size); });
        compare(
            [&](auto& m) { return EdgeOps::OP(m).RingCut(edges[0], nullptr).IsValid(); },
            [&](auto& editor) { return editor.RingCut(edges[0]); });
        compare(
            [&](auto& m) {
                auto result = Chamfer::E::BevelEdges(m.get(), edges, &bevel);
                if (!result) {
                    return false;
                }
                *m = *result;
                return true;
            },
            [&](auto& editor) { return editor.Bevel(edges, bevel); });
        compare(
            [](auto& m) { return FaceOps::OP(m).CatmullClark(1); },
            [](auto& editor) { return editor.CatmullClark(); });
        compare(
            [](auto& m) { return DeformationOps::OP(m).Smoothing(1, true); },
            [](auto& editor) { return editor.Smoothing(1, true); });
        const std::array sides{Halfedge(0)};
        compare(
            [&](auto& m) { return FaceOps::OP(m).Planarization(faces.data(), faces.size()); },
            [&](auto& editor) { return editor.Planarization(faces); });
        compare(
            [&](auto& m) {
                return EdgeOps::OP(m).Drift(sides.data(), sides.size(), nullptr, .125f);
            },
            [&](auto& editor) { return editor.Drift(sides, .125f); });
        Vertex midpoint;
        compare(
            [&](auto& m) {
                midpoint = EdgeOps::OP(m).CenterSplit(edges[0]);
                return midpoint.IsValid();
            },
            [&](auto& editor) {
                const auto result = editor.CenterSplit(edges[0]);
                RequireSurface(result == midpoint, "Disabled midpoint changed");
                return result.IsValid();
            });
        Halfedge chord;
        compare(
            [&](auto& m) {
                chord = VertexOps::OP(m).Connect(Vertex(4), Vertex(6));
                return chord.IsValid();
            },
            [&](auto& editor) {
                const auto result = editor.Connect(Vertex(4), Vertex(6));
                RequireSurface(result == chord, "Disabled chord changed");
                return result.IsValid();
            });
        compare(
            [&](auto& m) { return EdgeOps::OP(m).Dissolve(edges[0]); },
            [&](auto& editor) { return editor.Dissolve(edges[0]); });
        Vertex target;
        compare(
            [&](auto& m) { return EdgeOps::OP(m).Collapse(sides[0], &target); },
            [&](auto& editor) {
                Vertex     actual;
                const auto accepted = editor.Collapse(sides[0], &actual);
                RequireSurface(actual == target, "Disabled collapse target changed");
                return accepted;
            });
        compare(
            [&](auto& m) { return VertexOps::OP(m).Delete(vertices.data(), vertices.size()); },
            [&](auto& editor) { return editor.Delete(vertices); });
        compare(
            [&](auto& m) { return EdgeOps::OP(m).Delete(edges.data(), edges.size()); },
            [&](auto& editor) { return editor.Delete(edges); });
        compare(
            [&](auto& m) { return FaceOps::OP(m).Delete(faces.data(), faces.size()); },
            [&](auto& editor) { return editor.Delete(faces); });
        compare(
            [](auto& m) { return FaceOps::OP(m).Triangulate(); },
            [](auto& editor) { return editor.Triangulate(); });
        compare(
            [](auto& m) { return FaceOps::OP(m).CoplanarSubdivision(1); },
            [](auto& editor) { return editor.CoplanarSubdivision(); });
    }
    std::printf("%u disabled operator comparisons\n", comparisons);
}

/**
 * @brief Checks clipping, control publication, cancellation and preview invalidation.
 */
void CheckControl() {
    auto         mesh     = Half();
    const auto   initial  = mesh->MakeSnapshot();
    const auto   original = SurfaceState(*mesh);
    MirrorEditor editor(mesh, Settings());
    glm::mat4    matrix(1.f);
    matrix[3] = glm::vec4(.0625f, 0, .25f, 1);
    const std::array rim{Vertex(0), Vertex(1), Vertex(2), Vertex(3)};
    RequireSurface(
        editor.Transform(rim, matrix) && mesh->GetPosition(rim[0])[2] == 0 &&
            mesh->GetPosition(rim[0])[0] == -.9375,
        "Transform did not clip control");
    auto display = editor.Preview();
    RequireSurface(display && Doctor::Inspect(*display).IsClean(), "Control preview failed");
    const auto expected = SurfaceState(*display);
    display->SetPosition(Vertex(0), Point(9, 9, 9));
    RequireSurface(SurfaceState(*editor.Preview()) == expected, "Exposed cached preview");
    const auto saved = mesh->MakeSnapshot();
    RequireSurface(
        !editor.Control([](auto& work) {
            work->DeleteFace(Face(4));
            return false;
        }) &&
            !editor.Positions([](auto& work) {
                work->DeleteFace(Face(4));
                return true;
            }) &&
            mesh->SharesStateWith(*saved),
        "Partial or wrong-domain edit committed");
    *mesh = *initial;
    RequireSurface(
        SurfaceState(*mesh) == original && SurfaceState(*editor.Preview()) != expected,
        "Stale result survived undo");
    const std::array faces{Face(1)};
    RequireSurface(
        editor.Inset(faces, .125f) && editor.Extrude(faces, .25f) &&
            editor.Preview()->FacesCount() == 22,
        "Clipped inset extrusion failed");
    *mesh = *initial;
    RequireSurface(
        editor.Control([](auto& work) { return FaceOps::Knife::Bisect(*work, {}, {1, 0, 0}); }) &&
            Doctor::Inspect(*editor.Preview()).IsClean(),
        "Control section failed");
    *mesh           = *initial;
    const auto edge = mesh->GetEdge(mesh->FindHalfedge(Vertex(1), Vertex(5)));
    RequireSurface(
        editor.RingCut(edge) && Doctor::Inspect(*editor.Preview()).IsClean(),
        "Reflected ring cut failed");
}

/**
 * @brief Checks individual control operations and their effect on a shared rim.
 */
void CheckOperators() {
    auto         mesh     = Half();
    const auto   original = mesh->MakeSnapshot();
    MirrorEditor editor(mesh, Settings());
    const auto   rim      = mesh->GetEdge(mesh->FindHalfedge(Vertex(0), Vertex(1)));
    const auto   midpoint = editor.CenterSplit(rim);
    RequireSurface(
        midpoint.IsValid() && mesh->GetPosition(midpoint)[2] == 0 &&
            editor.Preview()->VerticesCount() == 13,
        "Reflected midpoint duplicated");
    *mesh            = *original;
    const auto chord = editor.Connect(Vertex(4), Vertex(6));
    RequireSurface(
        chord.IsValid() && editor.Preview()->FacesCount() == 12 &&
            editor.Dissolve(mesh->GetEdge(chord)) && editor.Preview()->FacesCount() == 10,
        "Reflected chord could not be dissolved");
    *mesh = *original;
    RequireSurface(
        editor.Triangulate() && editor.Preview()->FacesCount() == 20,
        "Triangulated half has incorrect face count");
    *mesh = *original;
    RequireSurface(
        editor.CoplanarSubdivision() && editor.Preview()->FacesCount() == 40,
        "Planar subdivision did not share the rim");
    *mesh = *original;
    const std::array top{Face(4)};
    const std::array seam{rim};
    const std::array corners{Vertex(4)};
    const std::array sides{mesh->FindHalfedge(Vertex(4), Vertex(5))};
    RequireSurface(
        editor.Drift(sides, .125f) && editor.Planarization(top) &&
            Doctor::Inspect(*editor.Preview()).IsClean(),
        "Control slide or projection failed");
    *mesh = *original;
    glm::mat4 matrix(1.f);
    matrix[3][2] = .125f;
    RequireSurface(
        editor.Transform(seam, matrix) && mesh->GetPosition(Vertex(0))[2] == 0 &&
            editor.Transform(top, matrix) && mesh->GetPosition(Vertex(4))[2] == 1.125f,
        "Transform did not respect the plane");
    *mesh = *original;
    Vertex target;
    RequireSurface(
        editor.Collapse(mesh->FindHalfedge(Vertex(0), Vertex(1)), &target) && target == Vertex(1) &&
            editor.Preview()->VerticesCount() == 11,
        "Rim collapse failed");
    *mesh            = *original;
    const auto saved = SurfaceState(*editor.Preview());
    RequireSurface(
        !editor.Delete(top) && !editor.Delete(seam) && !editor.Delete(corners) &&
            !editor.Collapse(Halfedge{}, &target) && target == Vertex(1) &&
            mesh->SharesStateWith(*original) && SurfaceState(*editor.Preview()) == saved,
        "Rejected edit changed a closed surface");
}

/**
 * @brief Checks multiple axes, invalid selections, recovery of closed controls and direct
 * callbacks.
 */
void CheckPolicies() {
    auto   mesh = MakeSample(SampleKind::SHEET, 3, 3, false, 0);
    Mirror mirror;
    mirror.axes_ = {true, true, false};
    MirrorEditor    editor(mesh, mirror);
    MirrorSelection selection;
    selection.vertices_ = {Vertex(0), Vertex(1), Vertex(5)};
    selection.faces_    = {Face(0)};
    const auto saved    = mesh->MakeSnapshot();
    RequireSurface(
        editor.Joined(
            selection,
            [](auto&, const MirrorSelection& expanded) {
                return expanded.vertices_.size() == 7 && expanded.faces_.size() == 4;
            }) &&
            mesh->SharesStateWith(*saved),
        "No-op changed a two-axis control");
    selection.vertices_.push_back(Vertex(5));
    bool       reached = false;
    const auto reject  = [&](auto& work, const MirrorSelection& received) {
        reached = true;
        RequireSurface(
            &work == &mesh && &received == &selection, "Disabled selection was remapped");
        return false;
    };
    RequireSurface(!editor.Joined(selection, reject) && !reached, "Duplicate selection accepted");
    editor.SetMirror(std::nullopt);
    RequireSurface(
        !editor.Joined(selection, reject) && reached &&
            editor.Control([&](auto& work) { return &work == &mesh; }) &&
            editor.Positions([&](auto& work) { return &work == &mesh; }) &&
            editor.Preview()->SharesStateWith(*saved),
        "Disabled callback policy changed");
    mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh);
    editor.SetMirror(mirror);
    auto full = editor.Preview();
    RequireSurface(
        full && FaceOps::OP(full).CatmullClark() && editor.CatmullClark() &&
            Doctor::Inspect(*mesh).IsClean(),
        "Could not restore closed two-axis control");
    Equivalent(*full, *editor.Preview());
}

/**
 * @brief Exercises a missing control, an exactly coplanar selection and a folded drag.
 */
void CheckDegenerateEdits() {
    std::shared_ptr<Mesh> mesh;
    auto                  mirror = Settings();
    MirrorEditor          editor(mesh, mirror);
    const std::array      center{Vertex(84)};
    glm::mat4             motion(1.f);
    motion[3][0] = .2f;
    RequireSurface(
        !mirror(mesh) && !editor.Preview() && !editor.PrepareTransform() &&
            !editor.PreviewTransform(center, motion) && !editor.Positions({}) &&
            !editor.Control({}) && !editor.Joined({}, {}) && !mesh,
        "Empty editor created a version");

    mesh = MakeSample(SampleKind::SHEET, 12, 12, false, 0);
    LabelSurface(*mesh, 41);
    const auto before = mesh->MakeSnapshot();
    RequireSurface(!editor.Preview(), "Closed policy accepted a planar sheet");
    mirror.require_closed_ = false;
    editor.SetMirror(mirror);
    MirrorSelection selected;
    selected.vertices_   = {Vertex(0), center[0]};
    selected.edges_      = {Edge(1)};
    selected.faces_      = {Face(2)};
    const auto unchanged = [&](auto& work, const MirrorSelection& actual) {
        return work->SharesStateWith(*before) && selected.vertices_ == actual.vertices_ &&
               selected.edges_ == actual.edges_ && selected.faces_ == actual.faces_;
    };
    RequireSurface(
        editor.Joined(selected, unchanged) && !editor.PrepareTransform() &&
            editor.Preview()->SharesStateWith(*before),
        "Coplanar control or selection was duplicated");
    selected.faces_.push_back(Face(2));
    RequireSurface(
        !editor.Joined(selected, unchanged) && mesh->SharesStateWith(*before),
        "Duplicate face survived identity mapping");

    /*
     * Keep the point strictly on the same side of the mirror while crossing
     * two adjacent cells. Both contact searches must reject the fold.
     */
    mirror.axes_ = {true, false, false};
    editor.SetMirror(mirror);
    MirrorEditor fresh(mesh, mirror);
    RequireSurface(
        editor.PrepareTransform() && !editor.PreviewTransform(center, motion) &&
            !editor.Transform(center, motion) && !fresh.Transform(center, motion) &&
            mesh->SharesStateWith(*before),
        "A drag folded a sheet across its neighbors");
    motion[3][0]    = .01f;
    const auto next = editor.PreviewTransform(center, motion);
    RequireSurface(
        next && fresh.Transform(center, motion) &&
            SurfaceState(*next) == SurfaceState(*fresh.Preview()),
        "Failed motion poisoned the next preview");
}

/**
 * @brief Refuses stale inputs and checks two oppositely oriented regions independently.
 */
void CheckSafety() {
    auto         mesh = Half();
    MirrorEditor editor(mesh, Settings());
    const auto   before = mesh->MakeSnapshot();
    const auto   state  = SurfaceState(*mesh);
    MirrorEditor ordinary(mesh);
    for (auto v : mesh->Vertices()) {
        RequireSurface(
            !VertexOps::OP(mesh).Connect(v, v).IsValid() && !ordinary.Connect(v, v).IsValid() &&
                !editor.Connect(v, v).IsValid() && mesh->SharesStateWith(*before) &&
                SurfaceState(*mesh) == state,
            "Connecting a vertex to itself changed the surface");
    }
    const std::array points{Vertex(4), Vertex(4)};
    const std::array lines{Edge(1), Edge{}};
    const std::array polygons{Face(0), Face{}};
    glm::mat4        move(1.f);
    move[3][0] = .125f;
    RequireSurface(
        !editor.Transform(points, move) && !editor.Transform(lines, move) &&
            !editor.Transform(polygons, move) && !editor.Planarization(polygons) &&
            !editor.Transform(std::array{Vertex(0)}, glm::mat4(0.f)) &&
            !editor.Inset(polygons, .125f) && !editor.Extrude(polygons, .25f) &&
            !editor.CoplanarSubdivision(0) && !editor.CatmullClark(0) &&
            !editor.CenterSplit(Edge{}).IsValid() &&
            !editor.Connect(Vertex{}, Vertex(4)).IsValid() && mesh->SharesStateWith(*before),
        "Stale selection or invalid projection modified mesh");

    const std::array pair{Face(0), Face(2)};
    auto             trial  = mesh->MakeSnapshot();
    auto             direct = Settings().ExtrudeAlongNormals(*trial, pair, .25f);
    RequireSurface(
        direct && mesh->SharesStateWith(*before) &&
            !Settings().ExtrudeAlongNormals(*trial, polygons, .25f),
        "Direct extrusion ignored stale handles");
    RequireSurface(editor.Extrude(pair, .25f), "Opposite normals canceled independent regions");
    auto full = editor.Preview();
    RequireSurface(
        full && Doctor::Inspect(*full).IsClean() && std::abs(Solids::Volume(*full) - 10) < 1.e-6,
        "Disconnected extrusion volume changed");
    for (auto f : pair) {
        for (auto v : mesh->Vertices(f)) {
            const auto outside = f == pair[0] ? -1.25 : 1.25;
            RequireSurface(mesh->GetPosition(v)[1] == outside, "Wrong component normal");
        }
    }
    RequireSurface(
        SurfaceState(*direct) == SurfaceState(*full) && SurfaceState(*trial) == SurfaceState(*mesh),
        "Direct and editor extrusions differ");
    const auto edited = mesh->MakeSnapshot();
    const auto result = SurfaceState(*editor.Preview());
    *mesh             = *before;
    RequireSurface(
        SurfaceState(*mesh) == state && editor.Preview()->FacesCount() == 10,
        "Undo did not recover the original version");
    *mesh = *edited;
    RequireSurface(SurfaceState(*editor.Preview()) == result, "Redo changed reflected properties");

    auto tags = mesh->GetFaceProperty<uint32_t>("f:sample");
    tags.Set(Face(0), 0x1234u);
    const auto updated = editor.Preview();
    RequireSurface(
        updated->GetFaceProperty<uint32_t>("f:sample")[Face(0)] == 0x1234u &&
            SurfaceState(*updated) != result,
        "Preview reused stale properties");

    /*
     * A closed authored box cannot acquire a hole through an implicit policy change.
     * A bisected control also owns the contents of its unedited side.
     */
    mesh = std::make_shared<Mesh>();
    Solids::Box(*mesh);
    Mirror mirror;
    editor.SetMirror(mirror);
    const auto solid = mesh->MakeSnapshot();
    RequireSurface(
        !editor.Delete(std::array{Face(5)}) && mesh->SharesStateWith(*solid),
        "Implicit opening of closed source");
    mirror.origin_.x = .5;
    mirror.bisect_.x = true;
    editor.SetMirror(mirror);
    RequireSurface(
        editor.Preview() && !editor.CatmullClark() && mesh->SharesStateWith(*solid),
        "Joint operation lost the hidden half");
}

/**
 * @brief Compares the same raised rectangular patch with and without a seam in its middle.
 * @param count Number of sizes, orientations and side counts to check.
 */
void CheckPrisms(unsigned count) {
    double peak = 0;
    for (unsigned seed = 0; seed < count; ++seed) {
        const unsigned   n         = 3 + seed % 30;
        const int        axis      = (seed / 30) % 3;
        const double     sign      = (seed / 90) % 2 ? -1. : 1.;
        const double     center    = int(seed % 17) - 8;
        const double     radius    = 1. + (seed % 13) / 16.;
        const double     height    = .75 + (seed % 23) / 16.;
        const double     angle     = 2 * std::numbers::pi / n;
        const float      thickness = .015625f + (seed % 5) / 256.f;
        const float      distance  = .0625f + (seed % 9) / 64.f;
        const std::array patch{Face((seed / 3) % n)};

        /*
         * The ordinary control has one full-height wall. The mirrored
         * control has one half-height wall ending exactly on the plane.
         */
        const double width  = 2 * radius * std::sin(.5 * angle);
        const double volume = n * radius * radius * std::sin(angle) * height;
        const double raised =
            volume + 2 * (width - 2 * thickness) * (height - thickness) * distance;
        for (bool active : {false, true}) {
            auto                mesh = std::make_shared<Mesh>();
            std::vector<Vertex> bottom, top;
            for (unsigned j = 0; j < n; ++j) {
                Point p(0);
                p[(axis + 1) % 3] = radius * std::cos(j * angle);
                p[(axis + 2) % 3] = sign * radius * std::sin(j * angle);
                p[axis]           = active ? center : center - sign * height;
                bottom.push_back(mesh->AddVertex(p));
                p[axis] = center + sign * height;
                top.push_back(mesh->AddVertex(p));
            }
            for (unsigned j = 0; j < n; ++j) {
                const auto                k = (j + 1) % n;
                const std::vector<Vertex> wall{bottom[j], bottom[k], top[k], top[j]};
                RequireSurface(mesh->AddFace(wall).IsValid(), "Missing prism wall");
            }
            RequireSurface(mesh->AddFace(top).IsValid(), "Missing prism cap");
            if (!active) {
                std::reverse(bottom.begin(), bottom.end());
                RequireSurface(mesh->AddFace(bottom).IsValid(), "Missing lower cap");
            }

            LabelSurface(*mesh, seed);
            const auto   saved = mesh->MakeSnapshot();
            const auto   state = SurfaceState(*mesh);
            MirrorEditor editor(mesh);
            if (active) {
                Mirror mirror        = Settings();
                mirror.axes_         = glm::bvec3(false);
                mirror.axes_[axis]   = true;
                mirror.origin_[axis] = center;
                editor.SetMirror(mirror);
            }
            for (int step = 0; step < 2; ++step) {
                const bool accepted =
                    step ? editor.Extrude(patch, distance) : editor.Inset(patch, thickness);
                auto output = editor.Preview();
                if (!accepted || !output || !Doctor::Inspect(*output).IsClean()) {
                    std::fprintf(stderr, "seed=%u active=%d step=%d\n", seed, int(active), step);
                    RequireSurface(false, "Failed to construct a clean stepped prism");
                }
                CheckTopology(*output, 0, 2);
                CheckTopology(*mesh, active ? 1 : 0, active ? 1 : 2);
                const double expected = step ? raised : volume;
                const double delta    = std::abs(Solids::Volume(*output) - expected) / expected;
                peak                  = std::max(peak, delta);
                RequireSurface(delta < 2.e-6, "Geometric prism volume changed");
            }
            RequireSurface(SurfaceState(*saved) == state, "Prism history changed");
            *mesh = *saved;
            RequireSurface(SurfaceState(*mesh) == state, "Prism undo changed slots");
        }
    }
    std::printf("%u paired prism edits, peak relative volume error %.8g\n", count, peak);
}

/**
 * @brief Compares every prepared sample to fresh evaluation including COW and corner UVs.
 * @param count Number of absolute transform comparisons across the axis combinations.
 */
void CheckMotion(unsigned count) {
    for (unsigned mode = 0; mode < 4; ++mode) {
        auto mesh = MakeSample(SampleKind::SHEET, 12, 12, mode == 2, 0, mode == 3);
        LabelSurface(*mesh, 48);
        auto chart = mesh->AddHalfedgeProperty<glm::vec2>("h:topo:uv");
        for (auto h : mesh->Halfedges()) {
            chart.Set(h, {float(h.Index() % 32) / 32, .25f});
        }
        auto mirror            = Settings();
        mirror.require_closed_ = false;
        mirror.axes_           = {mode != 1, mode != 0, mode == 3};
        mirror.origin_.z       = -.5;
        mirror.flip_u_         = true;
        const auto   frozen    = mesh->MakeSnapshot();
        MirrorEditor editor(mesh, mirror);
        RequireSurface(
            editor.PrepareTransform() && editor.PrepareTransform(), "Cannot retain drag");
        const std::array vertices{Vertex(0), Vertex(1), Vertex(13), Vertex(14), Vertex(27)};
        glm::mat4        matrix(1.f);
        for (unsigned i = mode; i < count; i += 4) {
            matrix[3] =
                glm::vec4(float(i % 11) / 1024, float(i % 9) / 1024, float(i % 37) / 1024, 1);
            auto         actual  = editor.PreviewTransform(vertices, matrix);
            auto         control = mesh->MakeSnapshot();
            MirrorEditor fresh(control, mirror);
            RequireSurface(
                actual && fresh.Transform(vertices, matrix) && mesh->SharesStateWith(*frozen),
                "Drag modified the original or lost a valid sample");
            const auto expected = fresh.Preview();
            RequireSurface(
                expected && SurfaceState(*actual) == SurfaceState(*expected),
                "Prepared and fresh mirror states differ");
            const auto uv        = actual->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
            const auto reference = expected->GetHalfedgeProperty<glm::vec2>("h:topo:uv");
            RequireSurface(uv && reference, "Missing reflected UVs");
            for (auto h : actual->Halfedges()) {
                RequireSurface(uv[h] == reference[h], "Prepared drag changed a UV seam");
            }
        }
        const auto preview = editor.PreviewTransform(vertices, matrix);
        RequireSurface(
            editor.Transform(vertices, matrix) &&
                SurfaceState(*preview) == SurfaceState(*editor.Preview()),
            "Drag commit differs");
        *mesh = *frozen;
        RequireSurface(editor.PrepareTransform(), "Cannot renew session after rollback");
        glm::mat4 flatten(1.f);
        flatten[0][0] = 0;
        flatten[1][1] = 0;
        RequireSurface(
            !editor.PreviewTransform(vertices, flatten) && mesh->SharesStateWith(*frozen),
            "Collapsed patch escaped the prepared inspection");
        mesh->GetVertexProperty<uint32_t>("v:sample").Set(Vertex(0), 7);
        const auto changed = editor.PreviewTransform(vertices, matrix);
        RequireSurface(
            changed && changed->GetVertexProperty<uint32_t>("v:sample")[Vertex(0)] == 7,
            "Stale drag overwrote changed properties");
        editor.FinishTransform();
    }
    auto         mesh   = Half();
    auto         mirror = Settings();
    MirrorEditor editor(mesh, mirror);
    glm::mat4    matrix(1.f);
    matrix[3][2] = .25f;
    const std::array top{Vertex(4), Vertex(5), Vertex(6), Vertex(7)};
    RequireSurface(editor.PrepareTransform(), "Cannot retain a solid drag");
    const auto volume = editor.PreviewTransform(top, matrix);
    RequireSurface(
        volume && Doctor::Inspect(*volume).IsClean() &&
            std::abs(Solids::Volume(*volume) - 10) < 1.e-6,
        "Solid drag volume drift");
    mirror.clipping_       = false;
    mirror.require_closed_ = false;
    editor.SetMirror(mirror);
    const std::array rim{Vertex(0), Vertex(1), Vertex(2), Vertex(3)};
    RequireSurface(editor.PrepareTransform(), "Cannot retain an unlocked drag");
    const auto separated = editor.PreviewTransform(rim, matrix);
    RequireSurface(
        separated && separated->VerticesCount() == 16,
        "Leaving the plane failed to rebuild the shared rim");
    CheckTopology(*separated, 2, 2);
    editor.SetMirror(std::nullopt);
    RequireSurface(
        !editor.PrepareTransform() && editor.PreviewTransform(top, matrix)->VerticesCount() == 8,
        "Disabled mirror retained a reflected stage");
    std::printf("%u prepared transform comparisons\n", count);
}

/**
 * @brief Crosses inline storage limits on three axes with and without seam clipping.
 */
void CheckSelectionSizes() {
    auto mesh = MakeSample(SampleKind::SHEET, 12, 12, false, 0, true);
    LabelSurface(*mesh, 54);
    const auto root = mesh->MakeSnapshot();
    for (bool clipping : {false, true}) {
        auto mirror            = Settings();
        mirror.require_closed_ = false;
        mirror.axes_           = {true, true, true};
        mirror.origin_.z       = -.5;
        mirror.clipping_       = clipping;
        MirrorEditor editor(mesh, mirror);
        RequireSurface(editor.PrepareTransform(), "Three-axis setup failed");
        for (size_t count : {1, 2, 8, 9, 16, 17, 37}) {
            std::vector<Vertex> selection;
            std::vector<Point>  targets;
            for (size_t i = 0; i < count; ++i) {
                const Vertex vertex(i);
                selection.push_back(vertex);
                targets.push_back(mesh->GetPosition(vertex) + Point(0, 0, .00390625f));
            }
            glm::mat4 matrix(1);
            matrix[3].z         = .00390625f;
            auto       control  = root->MakeSnapshot();
            const auto expected = mirror.Edit(*control, selection, targets);
            const auto actual   = editor.PreviewTransform(selection, matrix);
            RequireSurface(
                expected && actual && SurfaceState(*actual) == SurfaceState(*expected) &&
                    mesh->SharesStateWith(*root),
                "Prepared copies crossed an axis or slot");
            CheckTopology(*actual);
            selection.push_back(selection.front());
            RequireSurface(
                !editor.PreviewTransform(selection, matrix) &&
                    !editor.Transform(selection, matrix) && mesh->SharesStateWith(*root),
                "Duplicate mirror control published an edit");
        }
    }
}

/**
 * @brief Checks neighborhoods against executing the same operation on a complete mesh.
 */
void CheckJoined() {
    const auto mirror = Settings();
    for (int mode = 0; mode < 2; ++mode) {
        auto         mesh      = Half();
        auto         reference = mirror.Preview(*mesh);
        MirrorEditor editor(mesh, mirror);
        if (mode == 0) {
            RequireSurface(
                FaceOps::OP(reference).CatmullClark() && editor.CatmullClark(),
                "Joint Catmull-Clark failed");
        } else {
            RequireSurface(
                DeformationOps::OP(reference).Smoothing(1, true) && editor.Smoothing(1, true),
                "Joint smoothing failed");
        }
        Equivalent(*reference, *editor.Preview());
        CheckTopology(*mesh, 1, 1);
    }

    auto mesh = Half();
    for (unsigned i = 4; i < 8; ++i) {
        const auto p = mesh->GetPosition(Vertex(i));
        mesh->SetPosition(Vertex(i), Point(.625 * p[0], .625 * p[1], 1));
    }
    MirrorEditor    editor(mesh, mirror);
    const auto      seam   = mesh->GetEdge(mesh->FindHalfedge(Vertex(0), Vertex(1)));
    const auto      other  = mesh->GetEdge(mesh->FindHalfedge(Vertex(0), Vertex(4)));
    const auto      before = mesh->MakeSnapshot();
    MirrorSelection selection;
    selection.vertices_ = {Vertex(0), Vertex(4)};
    selection.edges_    = {seam, other};
    selection.faces_    = {Face(0)};
    bool visited        = false;
    RequireSurface(
        !editor.Joined(
            selection,
            [&](auto& work, const MirrorSelection& expanded) {
                visited = expanded.vertices_.size() == 3 && expanded.edges_.size() == 3 &&
                          expanded.faces_.size() == 2 && !work->IsBoundary(seam);
                work->DeleteFace(Face(0));
                return true;
            }) &&
            visited && mesh->SharesStateWith(*before),
        "Seam selection or rollback incorrect");

    Chamfer::E::BevelOptions options;
    options.width_          = .0625f;
    options.segments_count_ = 2;
    const std::array edges{seam};
    auto             reference = editor.Preview();
    auto             bevel     = Chamfer::E::BevelEdges(reference.get(), edges, &options);
    RequireSurface(bevel && editor.Bevel(edges, options), "Joint bevel failed");
    const auto result = editor.Preview();
    RequireSurface(
        result && Doctor::Inspect(*result).IsClean() &&
            std::abs(Solids::Volume(*result) - Solids::Volume(*bevel)) < 1.e-5,
        "Joint bevel drift");

    /*
     * The top edge is duplicated on the opposite half. Its midpoint
     * belongs to the continuation and must stop both profiles.
     */
    mesh           = Half();
    const auto top = mesh->FindEdge(Vertex(4), Vertex(5));
    const auto mid = editor.CenterSplit(top);
    RequireSurface(mid.IsValid(), "Cannot split reflected upper edge");
    const auto       split = mesh->MakeSnapshot();
    const std::array selected{mesh->FindEdge(Vertex(4), mid)};
    options.width_ = .25f;
    for (unsigned segments : {1u, 2u, 4u, 8u}) {
        *mesh                   = *split;
        options.segments_count_ = segments;
        RequireSurface(editor.Bevel(selected, options), "Stopped mirror bevel refused");
        const auto   out     = editor.Preview();
        const double removed = 2. * .25 * .25 * (1. / 6 + 1. / (3 * segments * segments));
        RequireSurface(
            out && Doctor::Inspect(*out).IsClean() &&
                std::abs(Solids::Volume(*out) - 8 + removed) < 1.e-6,
            "Mirror removed the wrong profile volume");
        const auto       good = mesh->MakeSnapshot();
        const std::array invalid{selected.front(), Edge{}};
        RequireSurface(
            !editor.Bevel(invalid, options) && mesh->SharesStateWith(*good) &&
                SurfaceState(*editor.Preview()) == SurfaceState(*out),
            "Partial mirror bevel overwrote the accepted version");
    }
}

/**
 * @brief Keeps profile rows closer to the mirror than its ordinary weld tolerance.
 */
void CheckFineProfiles() {
    for (bool closed : {false, true}) {
        for (unsigned segments : {4u, 8u, 16u}) {
            auto control = std::make_shared<Mesh>();
            Solids::Box(*control, {-1, -1, 0}, {1.25f, 1.375f, 1.3125f}, closed);
            for (unsigned i = 4; i < 8; ++i) {
                auto point = control->GetPosition(Vertex(i));
                point[0] *= .625f;
                point[1] *= .625f;
                control->SetPosition(Vertex(i), point);
            }
            LabelSurface(*control, 127);
            MirrorEditor             editor(control, Settings());
            const auto               full   = editor.Preview();
            const auto               before = control->MakeSnapshot();
            const std::array         selected{control->FindEdge(Vertex(0), Vertex(1))};
            Chamfer::E::BevelOptions options;
            options.width_          = 1.f / 512;
            options.segments_count_ = segments;
            RequireSurface(full != nullptr, "No reference for seam profile");
            const auto direct = Chamfer::E::BevelEdges(full.get(), selected, &options);
            RequireSurface(direct && editor.Bevel(selected, options), "Fine bevel failed");
            const auto output = editor.Preview();
            RequireSurface(output != nullptr, "Fine profile could not be evaluated");
            Equivalent(*direct, *output);
            const auto result = control->MakeSnapshot();
            *control          = *before;
            const auto undo   = editor.Preview();
            RequireSurface(
                undo && SurfaceState(*undo) == SurfaceState(*full), "Fine bevel undo changed");
            *control        = *result;
            const auto redo = editor.Preview();
            RequireSurface(
                redo && SurfaceState(*redo) == SurfaceState(*output), "Fine bevel redo changed");
        }
    }
}

}

/**
 * @brief Exercises the direct and mirrored editor policies.
 * @param argc Argument count including the executable.
 * @param argv Optional --stress mode.
 * @return Zero only after every check passed.
 */
int main(int argc, char** argv) {
    try {
        CheckControl();
        CheckJoined();
        CheckFineProfiles();
        CheckOperators();
        CheckPolicies();
        CheckSafety();
        CheckDegenerateEdits();
        const bool stress = argc == 2 && std::string_view(argv[1]) == "--stress";
        CheckMotion(stress ? 1000 : 16);
        CheckSelectionSizes();
        CheckDisabled(stress ? 128 : 4);
        CheckPrisms(stress ? 10000 : 180);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Mirror editor failure: %s\n", error.what());
        return 1;
    }
}
