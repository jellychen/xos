/**
 * @file mirror-operator-test.cc
 * @brief Validates every adapted operator on successful and rejected branches before reporting
 * time.
 */

#include "doctor-fixtures.h"
#include "mirror-equivalence.h"
#include "surface-state.h"

#include <surface/modifier/mirror-editor.h>
#include <surface/operator/operator.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string_view>

namespace {

using namespace XOS::TS::Surface;
using namespace XOS::TS::Test;
using Clock = std::chrono::steady_clock;

/**
 * @brief Each entry addresses one public overload on both ordinary and reflected controls.
 */
enum class Operation {
    VERTEX,
    EDGE,
    FACE,
    INSET,
    EXTRUDE,
    CUT,
    BEVEL,
    SMOOTH_SUBDIVISION,
    SMOOTH,
    PLANAR,
    DRIFT,
    SPLIT,
    CONNECT,
    DISSOLVE,
    COLLAPSE,
    DELETE_VERTEX,
    DELETE_EDGE,
    DELETE_FACE,
    TRIANGULATE,
    LINEAR_SUBDIVISION
};

/**
 * @brief Output column labels in operation order.
 */
constexpr std::array kNames{
    "vertex_transform", "edge_transform", "face_transform", "inset",
    "extrude",          "ring_cut",       "bevel",          "catmull_clark",
    "smoothing",        "planarization",  "drift",          "center_split",
    "connect",          "dissolve",       "collapse",       "delete_vertex",
    "delete_edge",      "delete_face",    "triangulate",    "coplanar_subdivision"};

/**
 * @brief Prepares the same parameters for direct and routed operations outside the timed interval.
 */
struct Edit {
    /**
     * @brief Command and its selected control handles.
     */
    Operation op_;
    Vertex    point_{4};
    Edge      edge_;
    Face      face_{4};
    Halfedge  side_;

    /**
     * @brief Model-space distances, slide fraction, refinement count and transform.
     */
    float                    size_   = .0625f;
    float                    slide_  = .125f;
    int                      levels_ = 1;
    glm::mat4                matrix_{1.f};
    Chamfer::E::BevelOptions options_;

    /**
     * @brief Resolves the test selection, optionally replacing it with an invalid request.
     * @param op Command to run.
     * @param mesh Control version before any reflection.
     * @param bad Whether to prepare an invalid or zero-work request.
     */
    Edit(Operation op, const Mesh& mesh, bool bad) : op_(op) {
        using enum Operation;
        const auto rim = mesh.FindHalfedge(Vertex(0), Vertex(1));
        side_          = op == COLLAPSE ? rim : mesh.FindHalfedge(Vertex(4), Vertex(5));
        edge_          = mesh.GetEdge(side_);
        if (op == BEVEL || op == SPLIT) {
            edge_ = mesh.GetEdge(rim);
        } else if (op == CUT) {
            edge_ = mesh.GetEdge(mesh.FindHalfedge(Vertex(0), Vertex(4)));
        } else if (op == DISSOLVE) {
            edge_ = mesh.GetEdge(mesh.FindHalfedge(Vertex(4), Vertex(6)));
        }
        matrix_[3][2]            = size_;
        options_.width_          = size_;
        options_.segments_count_ = 2;
        if (bad) {
            point_  = Vertex{};
            edge_   = Edge{};
            face_   = Face{};
            side_   = Halfedge{};
            size_   = 0;
            levels_ = 0;
            slide_  = 2;
        }
    }

    /**
     * @brief Executes the prior public API or the matching editor entry point.
     * @param mesh Independent control, or complete surface for neighborhood operations.
     * @param editor Null selects the ordinary kernel.
     * @return Operator acceptance.
     */
    bool Run(std::shared_ptr<Mesh>& mesh, MirrorEditor* editor) const {
        using enum Operation;
        const std::span<const Vertex> points(&point_, point_.IsValid());
        const std::span<const Edge>   edges(&edge_, edge_.IsValid());
        const std::span<const Face>   faces(&face_, face_.IsValid());
        switch (op_) {
        case VERTEX:
            return editor ? editor->Transform(points, matrix_)
                          : VertexOps::OP(mesh).Transform(points.data(), points.size(), matrix_);
        case EDGE:
            return editor ? editor->Transform(edges, matrix_)
                          : EdgeOps::OP(mesh).Transform(edges.data(), edges.size(), matrix_);
        case FACE: {
            if (editor) {
                return editor->Transform(faces, matrix_);
            }
            std::vector<Vertex> selection;
            return FaceOps::OP(mesh).StatisticsAllVertices(faces.data(), faces.size(), selection) &&
                   VertexOps::OP(mesh).Transform(selection.data(), selection.size(), matrix_);
        }
        case INSET: {
            if (editor) {
                return editor->Inset(faces, size_);
            }
            auto context = std::make_shared<FaceOps::OPHauloutContext>(mesh);
            return FaceOps::OP(mesh).Inset(faces.data(), faces.size(), false, context) &&
                   context->SetOffset(size_);
        }
        case EXTRUDE: {
            if (editor) {
                return editor->Extrude(faces, size_);
            }
            auto context = std::make_shared<FaceOps::OPExtrudeContext>(mesh);
            return FaceOps::OP(mesh).Extrude(faces.data(), faces.size(), context) &&
                   context->SetOffset(size_, true);
        }
        case CUT:
            return editor ? editor->RingCut(edge_)
                          : EdgeOps::OP(mesh).RingCut(edge_, nullptr).IsValid();
        case BEVEL: {
            if (editor) {
                return editor->Bevel(edges, options_);
            }
            auto result = Chamfer::E::BevelEdges(mesh.get(), edges, &options_);
            if (!result) {
                return false;
            }
            *mesh = *result;
            return true;
        }
        case SMOOTH_SUBDIVISION:
            return editor ? editor->CatmullClark(levels_) : FaceOps::OP(mesh).CatmullClark(levels_);
        case SMOOTH:
            return editor ? editor->Smoothing(levels_, true)
                          : DeformationOps::OP(mesh).Smoothing(levels_, true);
        case PLANAR:
            return editor ? editor->Planarization(faces)
                          : FaceOps::OP(mesh).Planarization(faces.data(), faces.size());
        case DRIFT:
            return editor ? editor->Drift({&side_, 1}, slide_)
                          : EdgeOps::OP(mesh).Drift(&side_, 1, nullptr, slide_);
        case SPLIT:
            return (editor ? editor->CenterSplit(edge_) : EdgeOps::OP(mesh).CenterSplit(edge_))
                .IsValid();
        case CONNECT:
            return (editor ? editor->Connect(point_, Vertex(6))
                           : VertexOps::OP(mesh).Connect(point_, Vertex(6)))
                .IsValid();
        case DISSOLVE: return editor ? editor->Dissolve(edge_) : EdgeOps::OP(mesh).Dissolve(edge_);
        case COLLAPSE:
            return editor ? editor->Collapse(side_) : EdgeOps::OP(mesh).Collapse(side_, nullptr);
        case DELETE_VERTEX:
            return editor ? editor->Delete(points)
                          : VertexOps::OP(mesh).Delete(points.data(), points.size());
        case DELETE_EDGE:
            return editor ? editor->Delete(edges)
                          : EdgeOps::OP(mesh).Delete(edges.data(), edges.size());
        case DELETE_FACE:
            return editor ? editor->Delete(faces)
                          : FaceOps::OP(mesh).Delete(faces.data(), faces.size());
        case TRIANGULATE: return editor ? editor->Triangulate() : FaceOps::OP(mesh).Triangulate();
        case LINEAR_SUBDIVISION:
            return editor ? editor->CoplanarSubdivision(levels_)
                          : FaceOps::OP(mesh).CoplanarSubdivision(levels_);
        }
        return false;
    }
};

/**
 * @brief Creates nonuniform boxes, folded bevel rims, skewed caps and removable diagonals.
 * @param op Command determining the required neighborhood.
 * @param seed Model parameters and property labels.
 * @return Independent valid control with an open bottom.
 */
std::shared_ptr<Mesh> Control(Operation op, unsigned seed) {
    using enum Operation;
    auto mesh = std::make_shared<Mesh>();
    Solids::Box(
        *mesh,
        {-1, -1, 0},
        {1 + (seed % 17) / 32.f, 1 + (seed % 23) / 32.f, 1 + (seed % 13) / 32.f},
        false);
    if (op == BEVEL) {
        for (unsigned i = 4; i < 8; ++i) {
            auto p = mesh->GetPosition(Vertex(i));
            p[0] *= .625f;
            p[1] *= .625f;
            mesh->SetPosition(Vertex(i), p);
        }
    } else if (op == PLANAR) {
        auto p = mesh->GetPosition(Vertex(4));
        p[2] += .125f;
        mesh->SetPosition(Vertex(4), p);
    } else if (op == DISSOLVE) {
        RequireSurface(
            VertexOps::OP(mesh).Connect(Vertex(4), Vertex(6)).IsValid(), "Missing diagonal");
    }
    LabelSurface(*mesh, seed);
    return mesh;
}

/**
 * @brief Matches labels geometrically after slot retirement and mirror reconstruction.
 * @param reference Direct bevel on the complete, manually expanded input.
 * @param actual Evaluated result of the same joint selection on the Z control.
 */
void CheckBevelLabels(const Mesh& reference, const Mesh& actual) {
    const auto          vertices = reference.GetVertexProperty<uint32_t>("v:sample");
    const auto          sides    = reference.GetHalfedgeProperty<uint32_t>("h:sample");
    const auto          edges    = reference.GetEdgeProperty<uint32_t>("e:sample");
    const auto          faces    = reference.GetFaceProperty<uint32_t>("f:sample");
    const auto          points   = actual.GetVertexProperty<uint32_t>("v:sample");
    const auto          corners  = actual.GetHalfedgeProperty<uint32_t>("h:sample");
    const auto          lines    = actual.GetEdgeProperty<uint32_t>("e:sample");
    const auto          polygons = actual.GetFaceProperty<uint32_t>("f:sample");
    std::vector<Vertex> source(actual.VerticesSize());
    for (auto v : actual.Vertices()) {
        auto p = actual.GetPosition(v);
        p[2]   = std::abs(p[2]);
        for (auto u : reference.Vertices()) {
            if (reference.GetPosition(u) == p) {
                source[v.Index()] = u;
                break;
            }
        }
        const auto u = source[v.Index()];
        RequireSurface(u.IsValid() && vertices[u] == points[v], "Wrong bevel vertex label");
    }
    for (auto f : actual.Faces()) {
        bool reversed = false;
        for (auto v : actual.Vertices(f)) {
            reversed |= actual.GetPosition(v)[2] < 0;
        }
        for (auto h : actual.Halfedges(f)) {
            auto       a = source[actual.FromVertex(h).Index()];
            auto       b = source[actual.ToVertex(h).Index()];
            const auto side =
                reversed ? reference.FindHalfedge(b, a) : reference.FindHalfedge(a, b);
            RequireSurface(
                side.IsValid() && edges[reference.GetEdge(side)] == lines[actual.GetEdge(h)] &&
                    faces[reference.GetFace(side)] == polygons[f],
                "Bevel inherited a retired edge or face label");
            const auto corner = reversed ? reference.PrevHalfedge(side) : side;
            RequireSurface(sides[corner] == corners[h], "Mirrored bevel lost its corner tag");
        }
    }
}

/**
 * @brief Validates result, rejected edit, COW history and independent oriented output.
 * @param op Operator under test.
 * @param seed Geometry variant and execution order.
 * @param times Measured direct, disabled and active times in microseconds.
 * @param vary Exercise distinct distances, slide fractions and profile resolutions.
 */
void Compare(Operation op, unsigned seed, std::array<std::vector<double>, 3>& times, bool vary) {
    using enum Operation;
    const auto half    = Control(op, seed);
    const bool joint   = op == BEVEL || op == SMOOTH || op == SMOOTH_SUBDIVISION;
    const bool opening = op == DELETE_EDGE || op == DELETE_FACE || op == DELETE_VERTEX;
    Mirror     mirror;
    mirror.axes_           = {false, false, true};
    mirror.clipping_       = true;
    mirror.require_closed_ = !opening;
    const auto full        = mirror.Preview(*half);
    RequireSurface(bool(full), "Missing baseline solid");
    CheckManifold(*full, 0, 2);
    const auto& plain = joint ? full : half;
    Edit        run(op, *half, false);
    const Edit  bad(op, *half, true);
    if (vary) {
        run.size_                    = float(1 + (seed * 17) % 127) / 512;
        run.matrix_[3][2]            = run.size_;
        run.slide_                   = float(1 + (seed * 41) % 113) / 256;
        run.options_.width_          = run.size_;
        run.options_.segments_count_ = 2 * (1 + (seed * 5) % 4);
    }
    std::array<std::shared_ptr<Mesh>, 3> outputs;
    for (unsigned step = 0; step < 3; ++step) {
        const auto   mode     = (seed + step) % 3;
        const auto&  input    = mode == 2 ? half : plain;
        auto         work     = input->MakeSnapshot();
        const auto   original = SurfaceState(*input);
        MirrorEditor editor(work);
        if (mode == 2) {
            editor.SetMirror(mirror);
            RequireSurface(editor.Preview() != nullptr, "Missing initial mirror");
        }
        auto*        route    = mode ? &editor : nullptr;
        const auto   start    = Clock::now();
        const bool   accepted = run.Run(work, route);
        const double elapsed =
            std::chrono::duration<double, std::micro>(Clock::now() - start).count();
        RequireSurface(accepted, "Positive edit refused");
        if (seed) {
            times[mode].push_back(elapsed);
        }
        const auto result = SurfaceState(*work);
        RequireSurface(
            result != original && SurfaceState(*input) == original,
            "Edit had no effect or changed its source");
        const auto version = work->MakeSnapshot();
        outputs[mode]      = mode == 2 ? editor.Preview() : version;
        RequireSurface(bool(outputs[mode]), "Missing edited display");
        CheckManifold(*work);
        const auto& output = *outputs[mode];
        CheckManifold(output);
        bool closed = true;
        for (auto edge : output.Edges()) {
            if (output.IsBoundary(edge)) {
                closed = false;
                break;
            }
        }
        RequireSurface(closed == (mode == 2 ? !opening : joint), "Incorrect closure");
        if (op == TRIANGULATE) {
            RequireSurface(output.IsTriangleMesh(), "Polygon remained after triangulation");
        }
        const auto display = SurfaceState(output);
        *work              = *input;
        CheckManifold(*work);
        const auto undo = editor.Preview();
        RequireSurface(
            undo && SurfaceState(*work) == original &&
                SurfaceState(*undo) == (mode == 2 ? SurfaceState(*full) : original),
            "Undo changed a slot");
        CheckManifold(*undo);
        *work = *version;
        CheckManifold(*work);
        const auto redo = editor.Preview();
        RequireSurface(
            redo && SurfaceState(*work) == result && SurfaceState(*redo) == display,
            "Redo changed the result");
        CheckManifold(*redo);

        /*
         * Empty smoothing is a successful no-op. Triangulation has no
         * parameters, so use a control with no faces.
         */
        *work = *input;
        CheckManifold(*work);
        RequireSurface(SurfaceState(*work) == original, "Rejection fixture lost its parent");
        if (op == TRIANGULATE) {
            *work = Mesh{};
            LabelSurface(*work, seed);
        }
        const auto failed = work->MakeSnapshot();
        const auto old    = SurfaceState(*failed);
        RequireSurface(
            bad.Run(work, route) == (op == SMOOTH) && work->SharesStateWith(*failed) &&
                SurfaceState(*work) == old && SurfaceState(*input) == original,
            "Invalid request changed the control");
        CheckManifold(*work);
    }

    RequireSurface(
        SurfaceState(*outputs[0]) == SurfaceState(*outputs[1]), "Disabled operator diverged");
    const auto expected = joint ? outputs[0] : mirror.Preview(*outputs[0]);
    RequireSurface(expected != nullptr, "Invalid ordinary reference");
    Equivalent(*expected, *outputs[2]);
    if (op == BEVEL) {
        CheckBevelLabels(*expected, *outputs[2]);
    }
}

/**
 * @brief Times valid requests only, interleaving the three paths and excluding verification.
 * @param argc Argument count.
 * @param argv Optional --stress for timing or --brute for parameter sweeps.
 * @return Zero after every operator and rejection has passed.
 */
int Run(int argc, char** argv) {
    const std::string_view mode = argc == 2 ? argv[1] : "";
    if (argc > 2 || (!mode.empty() && mode != "--stress" && mode != "--brute")) {
        return 2;
    }
    const bool     sweep = mode == "--brute";
    const unsigned count = sweep ? 4999 : mode == "--stress" ? 257 : 7;
    std::puts("operation,repeats,direct_us,disabled_us,mirror_us");
    for (unsigned op = 0; op < kNames.size(); ++op) {
        std::array<std::vector<double>, 3> times;
        for (unsigned seed = 0; seed <= count; ++seed) {
            try {
                Compare(Operation(op), seed, times, sweep);
            } catch (const std::exception& error) {
                std::fprintf(stderr, "%s seed=%u: %s\n", kNames[op], seed, error.what());
                return 1;
            }
        }
        std::printf("%s,%u", kNames[op], count);
        for (auto& values : times) {
            std::sort(values.begin(), values.end());
            std::printf(",%.6f", values[count / 2]);
        }
        std::puts("");
        std::fflush(stdout);
    }
    return 0;
}

}

/**
 * @brief Runs operator comparisons without relying on debug assertions.
 * @param argc Process argument count.
 * @param argv Optional stress flag.
 * @return Nonzero when any comparison fails.
 */
int main(int argc, char** argv) {
    return Run(argc, argv);
}
