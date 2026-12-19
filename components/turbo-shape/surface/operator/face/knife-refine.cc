/**
 * @file knife-refine.cc
 * @brief Preserves the actual modeled triangles when a section intersects a folded polygon.
 */

#include "knife-plan.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Surface::FaceOps::Detail {
namespace {

/**
 * @brief Detects a nonplanar face using its actual modeling diagonal and local extent.
 * @param source Immutable input geometry.
 * @param first One nondegenerate triangle of the polygon.
 * @return True if a straight chord could change the original surface.
 */
bool Warped(const Mesh& source, const Triangle& first) {
    const auto [i, j, k] = first.vertices_;
    const auto a         = Position(source, i);
    const auto normal =
        glm::normalize(glm::cross(Position(source, j) - a, Position(source, k) - a));
    double scale = 0, deviation = 0;
    for (auto vertex : source.Vertices(first.owner_)) {
        const auto delta = Position(source, vertex) - a;
        scale            = std::max(scale, glm::dot(delta, delta));
        deviation        = std::max(deviation, std::abs(glm::dot(normal, delta)));
    }
    return deviation >
           std::sqrt(scale) * std::max(1.e-10, 4. * std::numeric_limits<Scalar>::epsilon());
}

/**
 * @brief Splits one face along its validated internal diagonals without changing any positions.
 * @param mesh Private topology branch.
 * @param triangles Original triangle run of the face.
 * @param children Receives the original face and all new descendants.
 * @return True only for the full decomposition.
 */
bool RestoreDiagonals(
    Mesh&                     mesh,
    std::span<const Triangle> triangles,
    std::vector<Face>&        children) {
    children.assign(1, triangles.front().owner_);
    for (const auto& triangle : triangles) {
        for (unsigned i = 0; i < 3; ++i) {
            if (triangle.edges_ & (1u << i)) {
                continue;
            }
            /*
             * The other triangle presents the diagonal in reverse order.
             * Insert it once into whichever child still owns both endpoints.
             */
            const auto a = triangle.vertices_[(i + 1) % 3], b = triangle.vertices_[(i + 2) % 3];
            if (b < a) {
                continue;
            }
            if (mesh.FindHalfedge(a, b).IsValid()) {
                return false;
            }
            Halfedge cut;
            for (auto piece : children) {
                cut = mesh.InsertEdge(piece, a, b);
                if (cut.IsValid()) {
                    break;
                }
            }
            if (!cut.IsValid()) {
                return false;
            }
            children.push_back(mesh.GetFace(mesh.OppositeHalfedge(cut)));
        }
    }
    return children.size() == triangles.size() &&
           std::all_of(
               children.begin(), children.end(), [&](Face f) { return mesh.Valence(f) == 3; });
}

}

/**
 * @brief Refines intersected polygons only when a single supporting plane is insufficient.
 * @param index Verified source index with triangles grouped by owner.
 * @param faces Affected source faces, followed on return by new polygon handles.
 * @param distances Plane classifications. Empty for freehand and projected wires.
 * @param force Restore diagonals even on planar source polygons.
 * @param refined Optional working mesh allocated on the first required change.
 * @return True on successful refinement or if the original polygons can be used unchanged.
 */
bool RefineCutFaces(
    const Surface::Detail::ContactIndex& index,
    std::vector<Face>&                   faces,
    std::span<const double>              distances,
    bool                                 force,
    std::shared_ptr<Mesh>&               refined) {
    const auto&       source    = *index.source_;
    const auto&       triangles = index.triangles_;
    const size_t      originals = faces.size();
    std::vector<Face> children;
    for (size_t i = 0; i < originals; ++i) {
        const auto face = faces[i];
        if (source.Valence(face) == 3) {
            continue;
        }
        if (!distances.empty()) {
            bool positive = false, negative = false;
            for (auto vertex : source.Vertices(face)) {
                positive |= distances[vertex.Index()] > 0;
                negative |= distances[vertex.Index()] < 0;
            }
            if (!positive || !negative) {
                continue;
            }
        }
        const auto first = std::lower_bound(
            triangles.begin(), triangles.end(), face, [](const Triangle& triangle, Face key) {
                return triangle.owner_ < key;
            });
        if (first == triangles.end() || first->owner_ != face) {
            return false;
        }
        if (!force && !Warped(source, *first)) {
            continue;
        }
        auto last = first + 1;
        while (last != triangles.end() && last->owner_ == face) {
            ++last;
        }
        if (!refined) {
            refined = source.MakeSnapshot();
        }
        if (!RestoreDiagonals(*refined, std::span(first, last), children)) {
            return false;
        }
        faces.insert(faces.end(), children.begin() + 1, children.end());
    }
    return true;
}

}
