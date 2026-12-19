/**
 * @file surface-operators-test.cc
 * @brief Audits complete editing transactions and the lifetime of derived surface attributes.
 */

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/doctor/doctor.h>
#include <surface/embedded/shapes.h>
#include <surface/operator/operator.h>
#include <surface/operator/edge/op-cut-performer.h>
#include <surface/operator/edge/op-pullout-context.h>
#include <surface/operator/parameterization/op.h>
#include <surface/scoped-recycler.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string_view>

namespace {
using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
namespace Geometry = XOS::TS::Math3D;

/**
 * @brief Includes optional UVs and derived normals in the rollback comparison.
 * @param mesh Version to serialize.
 * @return Exact state words, including the component bits of generated attributes.
 */
std::vector<uint32_t> State(const Mesh& mesh) {
    auto       state   = SurfaceState(mesh);
    const auto capture = [&](const auto& values, const auto& elements) {
        if (values) {
            for (const auto key : elements) {
                const auto& value = values[key];
                for (int i = 0; i < value.size(); ++i) {
                    RequireSurface(std::isfinite(value[i]), "Nonfinite generated property");
                    state.push_back(std::bit_cast<uint32_t>(value[i]));
                }
            }
        }
    };
    capture(mesh.GetVertexProperty<TexCoord>("v:tex"), mesh.Vertices());
    capture(mesh.GetVertexProperty<Normal>("v:normal"), mesh.Vertices());
    capture(mesh.GetFaceProperty<Normal>("f:normal"), mesh.Faces());
    return state;
}

/**
 * @brief Runs a named operation with a retained parent and independent redo branch.
 * @param root Labeled input that must stay unchanged.
 * @param operation Callable editing the active version.
 * @param rims Expected open contour count, or negative to check connectivity only.
 * @param euler Expected Euler characteristic, or negative to omit this count.
 */
template <class Edit>
void Trial(const std::shared_ptr<Mesh>& root, const Edit& operation, int rims = 0, int euler = 2) {
    const auto saved  = State(*root);
    auto       active = root->MakeSnapshot();
    RequireSurface(operation(active), "Valid operator request was rejected");
    active->InspectorTroubleshoot();
    CheckTopology(*active, rims, euler);
    const auto audit = Doctor::Inspect(*active);
    RequireSurface(
        rims == 0 ? audit.IsClean() : audit.IsCleanSurface(),
        "Operation produced contact, unresolved geometry or invalid shell orientation");
    const auto changed = State(*active);
    RequireSurface(
        saved != changed && State(*root) == saved, "Operation had no effect or changed its input");
    auto redo = active->MakeSnapshot();
    *active   = *root;
    RequireSurface(State(*active) == saved, "Operator undo failed");
    *active = *redo;
    RequireSurface(State(*active) == changed, "Operator redo failed");
    active->MakeIndependent();
    RequireSurface(
        State(*root) == saved && State(*active) == changed, "COW detachment changed data");
}

/**
 * @brief Checks shared section vertices, multiple intervals on a concave face and missed cuts.
 */
void CheckSections() {
    auto cube = Shapes::Hexahedron();
    LabelSurface(*cube, 11);
    const auto  initial = State(*cube);
    EdgeOps::OP edit(cube);
    RequireSurface(
        !edit.Cut(Geometry::Plane(glm::vec3(1, 0, 0), 2.f)) && State(*cube) == initial,
        "Missed section mutated the mesh");
    Trial(cube, [](auto& mesh) {
        const Geometry::Plane plane(glm::vec3(1, 0, 0), 0.f);
        return EdgeOps::OP(mesh).Cut(plane) && mesh->VerticesCount() == 12 &&
               mesh->EdgesCount() == 20 && mesh->FacesCount() == 10 &&
               !EdgeOps::OP(mesh).Cut(plane);
    });
    Trial(cube, [](auto& mesh) {
        const Geometry::Plane plane(glm::vec3(1, 1, 0), 0.f);
        return EdgeOps::OP(mesh).Cut(plane) && mesh->VerticesCount() == 8 &&
               mesh->FacesCount() == 8;
    });

    /*
     * A horizontal line crosses the two arms of the U separately. Connecting
     * the middle endpoints would incorrectly bridge the empty notch.
     */
    auto                sheet = std::make_shared<Mesh>();
    std::vector<Vertex> loop;
    for (const glm::vec2 p : std::array<glm::vec2, 8>{
             {{0, 0}, {3, 0}, {3, 3}, {2, 3}, {2, 1}, {1, 1}, {1, 3}, {0, 3}}
    }) {
        loop.push_back(sheet->AddVertex(p.x, p.y, 0));
    }
    const auto face = sheet->AddFace(loop);
    LabelSurface(*sheet, 17);
    const Geometry::Plane         plane(glm::vec3(0, 1, 0), 2.f);
    Geometry::LineSegmentSequence crossings;
    RequireSurface(
        EdgeOps::OPCutPerformer(sheet.get(), plane).Calc(face, crossings) && crossings.Count() == 2,
        "Incorrect concave intervals");
    Trial(
        sheet,
        [&](auto& mesh) {
            return EdgeOps::OP(mesh).Cut(plane) && mesh->FacesCount() == 3 &&
                   mesh->VerticesCount() == 12;
        },
        1,
        1);
}

/**
 * @brief Exercises a single boundary side, an open strip, a full ring and an invalid selection.
 */
void CheckExtrusions() {
    auto sheet = MakeSample(SampleKind::SHEET, 5, 4, false, 2);
    LabelSurface(*sheet, 7);
    const auto boundary = StatisticsOps::OP(sheet).Holes();
    RequireSurface(boundary.size() == 1, "Sheet rim not detected");
    auto              side = boundary.front();
    std::vector<Edge> rim;
    do {
        rim.push_back(sheet->GetEdge(side));
        side = sheet->NextHalfedge(side);
    } while (side != boundary.front());

    for (const size_t count : {size_t(1), size_t(4), rim.size()}) {
        Trial(
            sheet,
            [&](auto& mesh) {
                auto       context = std::make_shared<EdgeOps::OPExtrusionContext>(mesh);
                const bool accepted =
                    count == 1 ? EdgeOps::OP(mesh).Extrusion(rim[0], context, 0.1f)
                               : EdgeOps::OP(mesh).Extrusion(rim.data(), count, context, 0.1f);
                if (!accepted || context->Faces().size() != count) {
                    return false;
                }
                context->SetOffset(0.2f);
                return mesh->FacesCount() == sheet->FacesCount() + count;
            },
            1,
            1);
    }

    /*
     * Strip transforms only move the new rim and preserve independent position edits.
     */
    auto active = sheet->MakeSnapshot();
    auto staged = std::make_shared<EdgeOps::OPPulloutContext>(active);
    RequireSurface(EdgeOps::OP(active).PullOut(rim.data(), 2, staged), "Cannot stage a strip");
    active->SetPosition(Vertex(0), Point(0, 0, 0.25f));
    const auto edited = State(*active);
    glm::mat4  translation(1.0f);
    translation[3][2] = 0.1f;
    RequireSurface(
        staged->SetTransform(translation) && State(*active) != edited &&
            active->GetPosition(Vertex(0)) == Point(0, 0, 0.25f) && active->IsManifoldTopology(),
        "Rim transform overwrote an independent position change");
    *active = *sheet;

    /*
     * Only the second destination overflows. A streaming transform would
     * incorrectly publish the first endpoint and then report failure.
     */
    {
        auto       probe = sheet->MakeSnapshot();
        const auto first = boundary.front();
        probe->SetPosition(probe->FromVertex(first), Point(0, 0, 0));
        probe->SetPosition(probe->ToVertex(first), Point(3, 0, 0));
        auto tool = std::make_shared<EdgeOps::OPPulloutContext>(probe);
        RequireSurface(EdgeOps::OP(probe).PullOut(rim.data(), 1, tool), "Missing test strip");
        const auto prior = probe->MakeSnapshot();
        glm::mat4  overflow(1.f);
        overflow[0][0] = std::numeric_limits<float>::max();
        overflow[3][2] = .125f;
        RequireSurface(
            !tool->SetTransform(overflow) && probe->SharesStateWith(*prior),
            "A late overflow changed an earlier endpoint");
    }

    auto extrusion = std::make_shared<EdgeOps::OPExtrusionContext>(active);
    RequireSurface(
        EdgeOps::OP(active).Extrusion(rim[0], extrusion, 0.125f), "Cannot stage an edge extrusion");
    *active = *sheet;
    extrusion->SetOffset(0.25f);
    RequireSurface(
        State(*active) == State(*sheet) && extrusion->Offset() == 0.125f,
        "Extrusion survived an external undo");

    /*
     * A final edge between consecutive floating point coordinates has no distinct midpoint.
     * Every topological midpoint still receives its own slot. Doctor reports the contact.
     */
    auto       narrow    = sheet->MakeSnapshot();
    const auto shortSide = narrow->GetHalfedge(rim.back(), 0);
    narrow->SetPosition(narrow->FromVertex(shortSide), Point(1, 0, 0));
    narrow->SetPosition(
        narrow->ToVertex(shortSide), Point(std::nextafter(Scalar(1), Scalar(2)), 0, 0));
    const auto  original = narrow->MakeSnapshot();
    const auto  before   = State(*narrow);
    EdgeOps::OP split(narrow);
    RequireSurface(
        split.CenterSplitSlant(shortSide).IsValid() && narrow->IsManifoldTopology() &&
            narrow->VerticesCount() == original->VerticesCount() + 1 &&
            !Doctor::Inspect(*narrow).degenerate_edges_.empty(),
        "Rounded split changed connectivity or hid the geometric degeneracy");
    *narrow = *original;
    RequireSurface(
        split.CenterSplit() && narrow->IsManifoldTopology() &&
            narrow->VerticesCount() == original->VerticesCount() + original->EdgesCount() &&
            !Doctor::Inspect(*narrow).degenerate_edges_.empty() && State(*original) == before,
        "Batch split lost a vertex or changed its parent");

    const auto saved = State(*sheet);
    for (const auto edge : sheet->Edges()) {
        if (!sheet->IsBoundary(edge)) {
            RequireSurface(
                !EdgeOps::OP(sheet).Extrusion(edge, nullptr, 0.1f) && State(*sheet) == saved,
                "Interior extrusion corrupted the mesh");
            break;
        }
    }
    Trial(
        sheet,
        [&](auto& mesh) {
            auto      context = std::make_shared<EdgeOps::OPPulloutContext>(mesh);
            glm::mat4 shift(1);
            shift[3][2] = 0.125f;
            RequireSurface(
                EdgeOps::OP(mesh).PullOut(rim.data(), 4, context) && mesh->IsManifoldTopology() &&
                    mesh->FacesCount() == sheet->FacesCount() + 4,
                "The initial strip is missing faces or has broken connectivity");
            const auto initial = State(*mesh);
            auto       invalid = shift;
            invalid[3][2]      = std::numeric_limits<float>::infinity();
            RequireSurface(
                !context->SetTransform(invalid) && State(*mesh) == initial,
                "Published a nonfinite strip");
            RequireSurface(context->SetTransform(shift), "Valid strip was refused");
            RequireSurface(
                context->NewBorderEdges().size() == 4 && context->NewInsertedFaces().size() == 4,
                "Wrong strip provenance");
            for (auto face : context->NewInsertedFaces()) {
                RequireSurface(
                    mesh->Available(face) && mesh->Valence(face) == 4, "Missing strip quad");
            }
            for (auto edge : context->NewBorderEdges()) {
                RequireSurface(mesh->Available(edge) && mesh->IsBoundary(edge), "Lost strip rim");
            }
            const auto valid = State(*mesh);
            shift[3][2]      = -shift[3][2];
            RequireSurface(
                context->Transform(shift) && mesh->IsManifoldTopology() &&
                    !Doctor::Inspect(*mesh).degenerate_faces_.empty(),
                "Coincident strip lost topology or escaped diagnosis");
            shift[3][2] = -shift[3][2];
            return context->SetTransform(shift) && State(*mesh) == valid;
        },
        1,
        1);
}

/**
 * @brief Exercises one deformation against a closed nonuniform control mesh.
 * @param name Operation selected by the regression driver.
 * @param mesh Active version modified in place.
 * @return True when the requested deformation completes.
 */
bool Deform(std::string_view name, std::shared_ptr<Mesh>& mesh) {
    using namespace DeformationOps;
    OP edit(mesh);
    if (name == "mirror-x") {
        return edit.MirrorX();
    }
    if (name == "mirror-y") {
        return edit.MirrorY();
    }
    if (name == "mirror-z") {
        return edit.MirrorZ();
    }
    if (name == "affine") {
        glm::mat4 matrix(1);
        matrix[0][1] = 0.13f;
        matrix[2][2] = 1.5f;
        return edit.Transform(matrix);
    }
    if (name == "smoothing") {
        return edit.Smoothing(1, true);
    }
    if (name == "laplace") {
        auto       context = std::make_shared<OPLaplaceSmoothingContext>(mesh);
        const auto ok      = edit.LaplaceSmoothing(0.1f, context);
        context->SetPercentOffset(0.2f);
        return ok;
    }
    if (name == "sphere") {
        auto       context = std::make_shared<OPSphericizeContext>(mesh);
        const auto ok      = edit.Sphericize(0.1f, glm::vec3(0), 1.2f, context);
        context->SetPercentOffset(0.2f);
        return ok;
    }
    if (name == "cubize") {
        auto       context = std::make_shared<OPCubizationContext>(mesh);
        const auto ok      = edit.Cubization(0.1f, context);
        context->SetPercentOffset(0.2f);
        return ok;
    }
    if (name == "taper") {
        auto       context = std::make_shared<OPTaperContext>(mesh);
        const auto ok      = edit.Taper(context, Geometry::CoordinateDir::PZ, 0.1f);
        context->SetPercentOffset(0.15f);
        return ok;
    }
    if (name == "contort") {
        return edit.Contort(nullptr, Geometry::CoordinateDir::PX, 0.2f);
    }
    if (name == "offset") {
        auto       context = std::make_shared<OPVertexNormalOffsetContext>(mesh);
        const auto ok      = edit.VertexNormalOffset(0.02f, context);
        context->SetOffset(0.04f);
        return ok;
    }
    if (name == "expand") {
        auto       context = std::make_shared<VertexOps::OPExpandAndShrinkContext>(mesh);
        const auto ok      = VertexOps::OP(mesh).ExpandAndShrink(glm::vec3(0), context, true);
        context->SetOffset(0.03f);
        return ok && context->Offset() == .03f;
    }
    if (name == "noise") {
        const Vertex target(0);
        const auto   unchanged = mesh->GetPosition(Vertex(1));
        return VertexOps::OP(mesh).NoiseGaussian(&target, 1, 0.01f, 0.001f) &&
               mesh->GetPosition(Vertex(1)) == unchanged;
    }
    if (name == "spherical") {
        return ParameterizationOps::OP(mesh).Spherical();
    }
    if (name == "cylindrical") {
        return ParameterizationOps::OP(mesh).Cylindrical();
    }
    if (name == "triplanar") {
        return ParameterizationOps::OP(mesh).Triplanar();
    }
    if (name == "normals") {
        return FaceOps::OP(mesh).CalcNormal() && VertexOps::OP(mesh).CalcNormal();
    }
    return false;
}

/**
 * @brief Checks topology operations on a cube with stable vertex and face labels.
 * @param name Operation selected by the regression driver.
 * @param mesh Active version modified in place.
 * @return True when the edit produced a complete patch.
 */
bool EditCube(std::string_view name, std::shared_ptr<Mesh>& mesh) {
    FaceOps::OP faces(mesh);
    EdgeOps::OP edges(mesh);
    const Face  selection[] = {Face(0), Face(1)};
    if (name == "extract") {
        const XOS::TS::Surface::Detail::ScopedRecycler enclosing;
        auto&                                          arena = RecyclerLocalArena::GetInstance();
        arena.AddVertex(Vertex(0));
        auto       context = std::make_shared<FaceOps::OPExtractContext>(mesh);
        const auto saved   = mesh->MakeSnapshot();
        const auto before  = State(*mesh);
        RequireSurface(
            !faces.Extract(selection, 2, nullptr) && faces.Extract(selection, 2, context) &&
                context->Faces().size() == 2 && !context->SetOffset(Point(0)) &&
                mesh->FacesCount() == saved->FacesCount() + 2 && mesh->IsManifoldTopology() &&
                State(*saved) == before && mesh->Available(context->Faces().front()),
            "Extract did not append an independent manifold patch");
        RequireSurface(context->SetOffset(Point(4, 0, 0)), "First separated patch");
        const auto accepted = State(*mesh);
        RequireSurface(
            !context->SetOffset(Point(0)) && State(*mesh) == accepted &&
                context->SetOffset(Point(-4, 0, 0)) && context->SetOffset(Point(4, 0, 0)) &&
                State(*mesh) == accepted,
            "Absolute extract displacement drifted");
        const auto result = mesh->MakeSnapshot();
        *mesh             = *saved;
        RequireSurface(
            !context->SetOffset(Point(8, 0, 0)) && State(*mesh) == before,
            "Stale extraction overwrote undo");
        *mesh = *result;
        return mesh->FacesCount() == saved->FacesCount() + 2 && arena.ObtainVertex() == Vertex(0) &&
               !arena.HasVertices();
    }
    if (name == "merge") {
        auto context = std::make_shared<FaceOps::OPMergeContext>(mesh);
        if (!faces.Merge(selection, 2, context)) {
            return false;
        }
        RequireSurface(
            context->Faces().size() == 1 && mesh->Available(context->Faces().front()),
            "Merged face missing");
        context->Clear();
        return context->Faces().empty();
    }
    if (name == "separate") {
        auto context = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
        return faces.ExtrudeSeparately(selection, 2, context) && context->SetOffset(0.05f);
    }
    if (name == "haulout") {
        auto context = std::make_shared<FaceOps::OPHauloutContext>(mesh);
        return faces.Haulout(selection, 2, false, context) && context->SetOffset(0.02f);
    }
    if (name == "drift") {
        auto       context = std::make_shared<EdgeOps::OPDriftContext>(mesh);
        const auto ok      = edges.Drift(Halfedge(0), context, 0.1f);
        context->SetPercentOffset(0.2f);
        return ok;
    }
    if (name == "vertex-extrude") {
        auto       context = std::make_shared<VertexOps::OPExtrusionFaceContext>(mesh);
        const auto ok      = VertexOps::OP(mesh).ExtrusionFace(Vertex(0), context, 0.1f);
        context->SetPercentOffset(0.15f);
        return ok && context->PercentOffset() == .15f;
    }
    if (name == "planar" || name == "circular") {
        mesh->SetPosition(Vertex(0), mesh->GetPosition(Vertex(0)) + Point(0.02f, 0.04f, 0.08f));
        const auto before = State(*mesh);
        const auto ok =
            name == "planar" ? faces.Planarization(Face(0)) : faces.PlanarizationCircular(Face(0));
        return ok && State(*mesh) != before;
    }
    if (name == "catmull") {
        return faces.CatmullClark(1);
    }
    if (name == "coplanar") {
        return faces.CoplanarSubdivision(1);
    }
    if (name == "dissolve") {
        return edges.Dissolve(Edge(0));
    }
    if (name == "face-collapse") {
        Vertex retained;
        return faces.Collapse(Face(0), &retained) && mesh->Available(retained);
    }
    if (name == "fill") {
        mesh->DeleteFace(Face(0));
        const auto holes = StatisticsOps::OP(mesh).Holes();
        return holes.size() == 1 && DeformationOps::OP(mesh).FillHole(holes.front()) &&
               MiscOps::OP(mesh).ForceGarbageCollection();
    }
    return false;
}
}

/**
 * @brief Runs independent operator cases and reports the exact failing operation.
 * @param argc Number of command-line arguments.
 * @param argv Optional operation filter.
 * @return Nonzero if any operator violates the surface, COW or property contracts.
 */
int main(int argc, char** argv) {
    unsigned   checks = 0, failures = 0;
    const auto run = [&](std::string_view name, const auto& test) {
        if (argc == 2 && std::string_view(argv[1]) == "--list") {
            std::printf("%.*s\n", int(name.size()), name.data());
            return;
        }
        if (argc > 1 && name != argv[1]) {
            return;
        }
        try {
            test();
            ++checks;
        } catch (const std::exception& error) {
            std::fprintf(
                stderr, "%.*s failed with %s\n", int(name.size()), name.data(), error.what());
            ++failures;
        }
    };
    run("cut", CheckSections);
    run("extrusion", CheckExtrusions);

    auto root = Shapes::Icosahedron();
    LabelSurface(*root, 9);
    run("duplicate", [&] {
        Trial(root, [&](auto& mesh) {
            return EdgeOps::OP(mesh).Duplicate(Halfedge(0)) &&
                   mesh->FacesCount() == root->FacesCount() + 1 &&
                   mesh->VerticesCount() == root->VerticesCount() + 2 &&
                   mesh->IsManifoldSurface(true);
        });
    });
    run("exhaustion", [&] {
        const auto rotate = [&](Halfedge h) {
            return root->OppositeHalfedge(root->NextHalfedge(h));
        };
        const auto start = Halfedge(0);
        const auto next  = rotate(start);
        const auto saved = State(*root);
        RequireSurface(
            !EdgeOps::OP(root).Exhaustion(start, next) && State(*root) == saved,
            "Adjacent fan accepted");
        Trial(root, [&](auto& mesh) {
            return EdgeOps::OP(mesh).Exhaustion(start, rotate(next)) &&
                   mesh->EdgesCount() == root->EdgesCount() + 1 &&
                   mesh->VerticesCount() == root->VerticesCount() + 1 &&
                   mesh->IsManifoldSurface(true);
        });
    });
    for (auto name : std::array<std::string_view, 17>{
             "mirror-x",
             "mirror-y",
             "mirror-z",
             "affine",
             "smoothing",
             "laplace",
             "sphere",
             "cubize",
             "taper",
             "contort",
             "offset",
             "expand",
             "noise",
             "spherical",
             "cylindrical",
             "triplanar",
             "normals"}) {
        run(name, [&] { Trial(root, [&](auto& mesh) { return Deform(name, mesh); }); });
    }
    auto cube = Shapes::Hexahedron();
    LabelSurface(*cube, 10);
    for (auto name : std::array<std::string_view, 13>{
             "extract",
             "merge",
             "separate",
             "haulout",
             "drift",
             "vertex-extrude",
             "planar",
             "circular",
             "catmull",
             "coplanar",
             "dissolve",
             "face-collapse",
             "fill"}) {
        run(name, [&] {
            const auto extract = name == "extract";
            Trial(
                cube,
                [&](auto& mesh) { return EditCube(name, mesh); },
                extract ? 1 : 0,
                extract ? 3 : 2);
        });
    }

    auto sheet = MakeSample(SampleKind::SHEET, 5, 4, false, 7);
    LabelSurface(*sheet, 7);
    run("solidify", [&] {
        Trial(sheet, [](auto& mesh) {
            auto context = std::make_shared<DeformationOps::OPSubstantializeContext>(mesh);
            return DeformationOps::OP(mesh).Substantialize(context, 0.1f, 0.1f);
        });
    });
    run("flat-uv", [&] {
        Trial(sheet, [](auto& mesh) { return ParameterizationOps::OP(mesh).Cylindrical(); }, 1, 1);
    });
    run("unfold-attributes", [&] {
        auto labeled = sheet->MakeSnapshot();
        labeled->AddVertexProperty<int>("v:idx", 67);
        labeled->AddVertexProperty<bool>("v:locked", true);
        labeled->AddHalfedgeProperty<int>("h:lscm", 73);
        Trial(
            labeled,
            [](auto& mesh) {
                return UVOps::OP(mesh, false).Unfold() &&
                       mesh->template GetVertexProperty<int>("v:idx")[Vertex(0)] == 67 &&
                       mesh->template GetVertexProperty<bool>("v:locked")[Vertex(1)] &&
                       mesh->template GetHalfedgeProperty<int>("h:lscm")[Halfedge(2)] == 73;
            },
            1,
            1);
    });
    run("unfold",
        [&] { Trial(sheet, [](auto& mesh) { return UVOps::OP(mesh, false).Unfold(); }, 1, 1); });
    if (argc == 2 && std::string_view(argv[1]) == "--list") {
        return 0;
    }
    std::fprintf(stderr, "Verified %u transactions with %u failures\n", checks, failures);
    return !checks || failures;
}
