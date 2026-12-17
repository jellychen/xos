/**
 * @file subdivision-stencils.cc
 * @brief Uniform semi-sharp stencils for corners, creases, darts and open contour curves.
 */

#include "subdivision-stencils.h"

#include "base/parallel/parallel.h"
#include "surface/algorithms/misc.h"
#include "surface/property-pages.h"

namespace XOS::TS::Surface::Detail {

namespace {

/**
 * @brief Borrows the optional scalar and permanent feature channels of one immutable cage.
 */
struct Creases {
    /**
     * @brief Point and edge sharpness in levels, followed by legacy feature flags.
     */
    VertexProperty<Scalar> vertices_;
    EdgeProperty<Scalar>   edges_;
    VertexProperty<bool>   points_;
    EdgeProperty<bool>     lines_;

    /**
     * @brief Gives implicit boundary creases and legacy feature edges priority.
     * @param mesh Parent version.
     * @param edge Incident edge.
     * @return Effective crease strength for both the edge and its endpoints.
     */
    Scalar Strength(const Mesh& mesh, Edge edge) const {
        if (mesh.IsBoundary(edge) || (lines_ && lines_[edge])) {
            return kPermanentCrease;
        }
        return edges_ ? edges_[edge] : 0;
    }
};

/**
 * @brief Uses the original accumulation order for an interior smooth point or dart.
 * @param mesh Immutable parent cage.
 * @param vertex Interior point.
 * @param centers One face average per parent slot.
 * @return Smooth Catmull-Clark position.
 */
Point Smooth(const Mesh& mesh, Vertex vertex, std::span<const Point> centers) {
    const Scalar degree = mesh.Valence(vertex);
    Point        sum(0, 0, 0);
    for (auto other : mesh.Vertices(vertex)) {
        sum += mesh.GetPosition(other);
    }
    for (auto face : mesh.Faces(vertex)) {
        sum += centers[face.Index()];
    }
    sum /= degree * degree;
    return sum + ((degree - 2) / degree) * mesh.GetPosition(vertex);
}

/**
 * @brief Blends the old and new vertex rules only when sharpness expires at this level.
 * @param mesh Immutable parent cage.
 * @param vertex Original control point.
 * @param weights Borrowed crease columns.
 * @param boundary Open rim policy.
 * @param centers Precomputed face averages.
 * @return Updated position in the local frame.
 */
Point VertexPoint(
    const Mesh&                  mesh,
    Vertex                       vertex,
    const Creases&               weights,
    FaceOps::SubdivisionBoundary boundary,
    std::span<const Point>       centers) {
    const auto& point = mesh.GetPosition(vertex);
    const bool  rim   = mesh.IsBoundary(vertex);
    if (rim &&
        (boundary == FaceOps::SubdivisionBoundary::FIXED ||
         (boundary == FaceOps::SubdivisionBoundary::KEEP_CORNERS && mesh.Valence(vertex) == 2))) {
        return point;
    }
    const Scalar pin = weights.vertices_ ? weights.vertices_[vertex] : 0;
    /*
     * A pin of exactly one expires alongside any incident fractional edges.
     * Include it in their joint transition instead of freezing the point early.
     */
    if (pin > 1) {
        return point;
    }
    if (!rim && !weights.lines_ && !weights.edges_ &&
        !(weights.points_ && weights.points_[vertex])) {
        const auto smooth = Smooth(mesh, vertex, centers);
        return pin > 0 ? smooth * (1 - pin) + point * pin : smooth;
    }

    /*
     * Two incident creases use the cubic curve stencil. Three or more pin a corner.
     * Track both masks in one fan traversal, including the edges surviving this step.
     */
    Point  current = point * 6;
    Point  next    = current;
    size_t count = 0, retained = 0, features = 0;
    size_t transitions = pin > 0;
    Scalar fraction    = pin;
    for (auto side : mesh.Halfedges(vertex)) {
        const auto   edge  = mesh.GetEdge(side);
        const Scalar value = weights.Strength(mesh, edge);
        if (value == 0) {
            continue;
        }
        features += weights.lines_ && weights.lines_[edge];
        const auto& other = mesh.GetPosition(mesh.ToVertex(side));
        if (++count <= 2) {
            current += other;
        }
        if (value > 1) {
            if (++retained <= 2) {
                next += other;
            }
        } else {
            fraction += value;
            ++transitions;
        }
    }
    if (retained > 2 || (!rim && weights.points_ && weights.points_[vertex] && features != 2)) {
        return point;
    }
    if (count < 2 && pin == 0) {
        return Smooth(mesh, vertex, centers);
    }

    /*
     * At a junction the last fractional edges can turn a corner into a curve,
     * or a curve into a smooth point. Average only the sharpness that expires.
     */
    const Point sharp = pin > 0 || count > 2 ? point : current * Scalar(0.125);
    if (transitions == 0 || fraction >= transitions) {
        return sharp;
    }
    const Scalar blend   = fraction / Scalar(transitions);
    const Point  relaxed = retained == 2 ? next * Scalar(0.125) : Smooth(mesh, vertex, centers);
    return relaxed * (1 - blend) + sharp * blend;
}

}

/**
 * @brief Evaluates three independent passes over face, edge and vertex slots.
 * @param source Parent cage borrowed read-only by the workers.
 * @param child Version receiving updated original positions.
 * @param boundary Interpolation rule on open contours.
 * @param centers Face means, indexed by parent slot.
 * @param midpoints Edge samples, indexed by parent slot.
 */
void EvaluateStencils(
    const Mesh&                  source,
    Mesh&                        child,
    FaceOps::SubdivisionBoundary boundary,
    std::span<Point>             centers,
    std::span<Point>             midpoints) {
    const Creases weights{
        source.GetVertexProperty<Scalar>("v:crease"),
        source.GetEdgeProperty<Scalar>("e:crease"),
        source.GetVertexProperty<bool>("v:feature"),
        source.GetEdgeProperty<bool>("e:feature")};

    Base::ParallelFor(centers.size(), 1024, [&](size_t index) {
        const Face face(index);
        if (!source.IsDeleted(face)) {
            centers[index] = Centroid(source, face);
        }
    });
    Base::ParallelFor(midpoints.size(), 2048, [&](size_t index) {
        const Edge edge(index);
        if (source.IsDeleted(edge)) {
            return;
        }
        const auto endpoints = source.GetPosition(source.GetVertex(edge, 0)) +
                               source.GetPosition(source.GetVertex(edge, 1));
        const Scalar strength = weights.Strength(source, edge);
        if (strength >= 1) {
            midpoints[index] = endpoints * Scalar(0.5);
            return;
        }
        const auto smooth = (endpoints + centers[source.GetFace(edge, 0).Index()] +
                             centers[source.GetFace(edge, 1).Index()]) *
                            Scalar(0.25);
        midpoints[index] =
            strength == 0 ? smooth : smooth * (1 - strength) + endpoints * (Scalar(0.5) * strength);
    });

    auto positions = child.GetVertexProperty<Point>("v:point");
    EditPropertyPages(
        positions, source.VerticesSize(), 2, [&](size_t first, std::span<Point> page) {
            for (size_t i = 0; i < page.size(); ++i) {
                const Vertex vertex(first + i);
                if (!source.IsDeleted(vertex)) {
                    page[i] = VertexPoint(source, vertex, weights, boundary, centers);
                }
            }
        });
}

}
