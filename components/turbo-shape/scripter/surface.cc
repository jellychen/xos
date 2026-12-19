/**
 * @file surface.cc
 * @brief Exposes COW snapshots, transactional face and edge operators and surface measurements.
 */

#include "modules.h"

#include "surface/algorithms/intersections.h"
#include "surface/algorithms/misc.h"
#include "surface/algorithms/smoothing.h"
#include "surface/doctor/doctor.h"
#include "surface/embedded/shapes.h"
#include "surface/operator/chamfer/e/op.h"
#include "surface/operator/face/knife.h"
#include "surface/operator/face/op-extrude-context.h"
#include "surface/operator/face/op-haulout-context.h"
#include "surface/operator/face/op.h"

#include <cmath>
#include <map>
#include <unordered_set>

namespace XOS::TS::Scripter::Detail {

namespace {

namespace Ops = Surface::FaceOps;
using Indices = std::vector<Surface::IndexType>;

/**
 * @brief Starts a private editing branch on a nonempty closed mesh.
 * @param source Shared native mesh, untouched throughout the operation.
 * @return COW snapshot retaining geometry and custom attributes.
 * @throws std::invalid_argument For a broken or open source.
 */
Mesh Branch(const Mesh& source) {
    if (source->IsEmpty() || !Surface::IsManifoldWithoutIntersections(*source, true)) {
        throw std::invalid_argument("surface edit requires a closed embedded input");
    }
    return source->MakeSnapshot();
}

/**
 * @brief Validates live handles before invoking any operator that assumes a valid selection.
 * @param mesh Source surface.
 * @param indices Face or edge identifiers in script order.
 * @return Handles in the same order.
 * @throws std::exception For empty, repeated, stale or out-of-range handles.
 */
template <class Handle>
std::vector<Handle> Selection(const Surface::Mesh& mesh, const Indices& indices) {
    if (indices.empty()) {
        throw std::invalid_argument("empty selection");
    }
    std::unordered_set<Surface::IndexType> seen;
    std::vector<Handle>                    selected;
    selected.reserve(indices.size());
    for (auto index : indices) {
        if (!mesh.Available(Handle(index))) {
            throw std::out_of_range("unknown surface element");
        }
        if (!seen.insert(index).second) {
            throw std::invalid_argument("duplicate surface element");
        }
        selected.emplace_back(index);
    }
    return selected;
}

/**
 * @brief Packs a surface stroke or projection wire without borrowing Python arrays.
 * @param points Ordered object-space stroke samples.
 * @return Finite native points, with the closing edge left to the knife.
 * @throws std::invalid_argument For nonfinite coordinates.
 */
std::vector<glm::vec3> StrokePath(const Points& points) {
    std::vector<glm::vec3> wire;
    wire.reserve(points.size());
    for (const auto& point : points) {
        wire.push_back(Vector(point));
    }
    return wire;
}

/**
 * @brief Measures a triangle decomposition of a COW branch when necessary.
 * @param source Closed manifold with arbitrary polygon degrees.
 * @return Absolute volume in cubic model units.
 * @throws std::runtime_error For failed triangulation.
 */
Surface::Scalar Volume(const Mesh& source) {
    auto mesh = Branch(source);
    if (!Ops::OP(mesh).Triangulate()) {
        throw std::runtime_error("volume triangulation failed");
    }
    return Surface::Volume(*mesh);
}

}

/**
 * @brief Checks the whole candidate including degeneracies and geometric contacts.
 * @param type Native halfedge class.
 * @param mesh Operation result on an independent branch.
 * @return Validated editable mesh owned by Python.
 * @throws std::runtime_error If the candidate is missing or fails solid certification.
 */
Py::Object SolidSurface(const Py::Class<Surface::Mesh>& type, Mesh mesh) {
    if (!mesh || mesh->IsEmpty() || !Surface::Doctor::Inspect(*mesh).IsClean()) {
        throw std::runtime_error("operation did not produce a clean solid surface");
    }
    return type.Wrap(std::move(mesh));
}

/**
 * @brief Binds checked halfedge operations and explicit snapshot publication.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindSurface(const Py::Object& module, Types& types) {
    types.mesh_.Property<&Surface::Mesh::VerticesCount>("vertex_count")
        .Property<&Surface::Mesh::EdgesCount>("edge_count")
        .Property<&Surface::Mesh::FacesCount>("face_count")
        .Property<&Surface::Mesh::IsEmpty>("empty")
        .Method<&Surface::Mesh::IsManifoldSurface>("is_manifold");

    const auto& type = types.mesh_;
    module.Bind("cube", [type]() { return SolidSurface(type, Surface::Shapes::Hexahedron()); })
        .Bind(
            "quad_sphere",
            [type](unsigned levels) {
                if (levels > 12) {
                    throw std::invalid_argument("sphere exceeds the halfedge index range");
                }
                return SolidSurface(type, Surface::Shapes::QuadSphere(levels));
            })
        .Bind("snapshot", [type](const Mesh& source) { return type.Wrap(source->MakeSnapshot()); })
        .Bind("shares_state", [](const Mesh& a, const Mesh& b) { return a->SharesStateWith(*b); })
        .Bind(
            "commit",
            [](const Mesh& target, const Mesh& candidate) {
                return !candidate->IsEmpty() && Surface::Doctor::Inspect(*candidate).IsClean() &&
                       target->TryCommit(*candidate, true);
            })
        .Bind(
            "is_embedded",
            [](const Mesh& mesh, const Py::Arguments& args) {
                CheckArguments(args, {"closed"});
                return !mesh->IsEmpty() && Surface::IsManifoldWithoutIntersections(
                                               *mesh, args.GetOr(0, "closed", true));
            })
        .Bind("area", [](const Mesh& mesh) { return Surface::SurfaceArea(*mesh); })
        .Bind<&Volume>("volume")
        .Bind(
            "positions",
            [](const Mesh& mesh) {
                std::map<Surface::IndexType, std::array<Surface::Scalar, 3>> result;
                for (auto v : mesh->Vertices()) {
                    const auto& p = mesh->GetPosition(v);
                    result.emplace(v.Index(), std::array{p[0], p[1], p[2]});
                }
                return result;
            })
        .Bind(
            "faces",
            [](const Mesh& mesh) {
                std::map<Surface::IndexType, Indices> result;
                for (auto face : mesh->Faces()) {
                    auto& ring = result[face.Index()];
                    for (auto v : mesh->Vertices(face)) {
                        ring.push_back(v.Index());
                    }
                }
                return result;
            })
        .Bind("edges", [](const Mesh& mesh) {
            std::map<Surface::IndexType, std::array<Surface::IndexType, 2>> result;
            for (auto e : mesh->Edges()) {
                result.emplace(
                    e.Index(),
                    std::array{mesh->GetVertex(e, 0).Index(), mesh->GetVertex(e, 1).Index()});
            }
            return result;
        });

    /*
     * Operators consume only a private branch. A failed offset never exposes
     * a zero-width intermediate wall or overwrites the control mesh.
     */
    module
        .Bind(
            "extrude",
            [type](const Mesh& source, const Indices& faces, float distance) {
                auto       mesh      = Branch(source);
                const auto selection = Selection<Surface::Face>(*mesh, faces);
                auto       context   = std::make_shared<Ops::OPExtrudeContext>(mesh);
                if (!std::isfinite(distance) ||
                    !Ops::OP(mesh).Extrude(selection.data(), selection.size(), context) ||
                    !context->SetOffset(distance, true)) {
                    throw std::runtime_error("extrusion failed");
                }
                return SolidSurface(type, std::move(mesh));
            })
        .Bind(
            "inset",
            [type](const Mesh& source, const Indices& faces, float distance) {
                auto       mesh      = Branch(source);
                const auto selection = Selection<Surface::Face>(*mesh, faces);
                auto       context   = std::make_shared<Ops::OPHauloutContext>(mesh);
                if (!std::isfinite(distance) ||
                    !Ops::OP(mesh).Inset(selection.data(), selection.size(), false, context) ||
                    !context->SetOffset(distance)) {
                    throw std::runtime_error("inset failed");
                }
                return SolidSurface(type, std::move(mesh));
            })
        .Bind(
            "bevel",
            [type](
                const Mesh& source, const Indices& edges, float width, const Py::Arguments& args) {
                CheckArguments(args, {"segments"});
                const auto segments  = args.GetOr(0, "segments", 1u);
                auto       mesh      = Branch(source);
                const auto selection = Selection<Surface::Edge>(*mesh, edges);
                Surface::Chamfer::E::BevelOptions options;
                options.width_          = Positive(width);
                options.segments_count_ = segments;
                return SolidSurface(
                    type, Surface::Chamfer::E::BevelEdges(mesh.get(), selection, &options));
            })
        .Bind(
            "cut",
            [type](const Mesh& source, const Points& path, const Py::Arguments& args) {
                CheckArguments(args, {"closed"});
                const auto wire = StrokePath(path);
                auto       mesh = Branch(source);
                if (!Ops::Knife::Cut(*mesh, wire, args.GetOr(0, "closed", false))) {
                    throw std::runtime_error("stroke missed or could not split the surface");
                }
                return SolidSurface(type, std::move(mesh));
            })
        .Bind(
            "project",
            [type](
                const Mesh&          source,
                const Points&        path,
                const Point&         view,
                const Py::Arguments& args) {
                CheckArguments(args, {"closed", "through", "perspective"});
                const Ops::KnifeOptions options{
                    args.GetOr(0, "closed", false), args.GetOr(1, "through", false)};
                const auto wire = StrokePath(path);
                auto       mesh = Branch(source);
                const bool cut  = args.GetOr(2, "perspective", false)
                                      ? Ops::Knife::ProjectFrom(*mesh, wire, Vector(view), options)
                                      : Ops::Knife::Project(*mesh, wire, Vector(view), options);
                if (!cut) {
                    throw std::runtime_error("projection missed or could not split the surface");
                }
                return SolidSurface(type, std::move(mesh));
            })
        .Bind(
            "bisect",
            [type](
                const Mesh&          source,
                const Point&         point,
                const Point&         normal,
                const Py::Arguments& args) {
                CheckArguments(args, {"keep"});
                const auto keep = args.GetOr<std::string>(0, "keep", "both");
                auto       side = Ops::KnifeSide::BOTH;
                if (keep == "positive") {
                    side = Ops::KnifeSide::POSITIVE;
                } else if (keep == "negative") {
                    side = Ops::KnifeSide::NEGATIVE;
                } else if (keep != "both") {
                    throw std::invalid_argument("expected both, positive or negative");
                }
                auto mesh = Branch(source);
                if (!Ops::Knife::Bisect(*mesh, Vector(point), Vector(normal), side)) {
                    throw std::runtime_error("plane cut failed");
                }
                return SolidSurface(type, std::move(mesh));
            })
        .Bind(
            "triangulate",
            [type](const Mesh& source) {
                auto mesh = Branch(source);
                if (!Ops::OP(mesh).Triangulate()) {
                    throw std::runtime_error("surface triangulation failed");
                }
                return SolidSurface(type, std::move(mesh));
            })
        .Bind(
            "subdivide",
            [type](const Mesh& source) {
                auto mesh = Branch(source);
                if (!Ops::OP(mesh).CatmullClark()) {
                    throw std::runtime_error("surface subdivision failed");
                }
                return SolidSurface(type, std::move(mesh));
            })
        .Bind("smooth", [type](const Mesh& source, unsigned iterations) {
            auto mesh = Branch(source);
            if (!Surface::TryExplicitSmoothing(*mesh, iterations, false)) {
                throw std::runtime_error("smoothing failed");
            }
            return SolidSurface(type, std::move(mesh));
        });
}

}
