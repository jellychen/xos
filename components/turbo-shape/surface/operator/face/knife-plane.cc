/**
 * @file knife-plane.cc
 * @brief Inserts complete unbounded sections and optionally retains one capped half-space.
 */

#include "knife.h"

#include "knife-plan.h"
#include "surface/algorithms/normals.h"
#include "surface/operator/edge/op-cut-context.h"
#include "surface/scoped-recycler.h"
#include "surface/topology-exception.h"
#include "base/parallel/parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <utility>

#include <glm/geometric.hpp>

namespace XOS::TS::Surface::FaceOps {
namespace {
using Detail::Position;
using EdgeOps::Detail::CutPoint;
using EdgeOps::Detail::Section;
using Vector = glm::dvec3;

/**
 * @brief Inserts each crossing once, even where multiple face charts meet at an edge.
 * @param source Immutable surface with original vertex and edge slots.
 * @param candidate Private branch accepting all splits.
 * @param distances Signed distances for the original vertex slots.
 * @param faces Only polygons whose bounds meet the infinite plane.
 * @return True when every requested chord is present, including an already aligned section.
 */
bool Split(
    const Mesh&             source,
    Mesh&                   candidate,
    std::span<const double> distances,
    std::span<const Face>   faces) {
    /*
     * Reuse each original edge handle as a stable key. New halfedges on
     * adjacent faces must see the exact same vertex and distinct corner UVs.
     */
    std::unordered_map<IndexType, Vertex> splits;
    splits.reserve(faces.size());
    const auto resolve = [&](const CutPoint& endpoint) {
        if (endpoint.vertex_.IsValid()) {
            return endpoint.vertex_;
        }
        const auto edge           = endpoint.edge_;
        const auto [it, inserted] = splits.try_emplace(edge.Index());
        if (inserted) {
            const auto& p = endpoint.position_;
            it->second    = candidate.AddVertex(p.x, p.y, p.z);
            candidate.InsertVertex(edge, it->second);
        }
        return it->second;
    };

    std::vector<Section>  sections;
    std::vector<Face>     pieces;
    std::vector<CutPoint> points;
    for (const auto face : faces) {
        if (!EdgeOps::Detail::SliceFace(source, face, distances, points, sections)) {
            continue;
        }
        pieces.assign(1, face);
        for (const auto& segment : sections) {
            const auto a = resolve(segment[0]);
            const auto b = resolve(segment[1]);
            if (a == b || candidate.FindHalfedge(a, b).IsValid()) {
                return false;
            }

            /*
             * Earlier chords may have placed this interval in either child.
             * Search only descendants of the original face.
             */
            Halfedge chord;
            for (const auto piece : pieces) {
                chord = candidate.InsertEdge(piece, a, b);
                if (chord.IsValid()) {
                    break;
                }
            }
            if (!chord.IsValid()) {
                return false;
            }
            pieces.push_back(candidate.GetFace(candidate.OppositeHalfedge(chord)));
        }
    }
    return true;
}

/**
 * @brief Deletes complete faces on the unwanted side after every crossing has been split.
 * @param candidate Fully sectioned solid.
 * @param distances Original vertex classifications, positive on the retained side.
 * @param inward Normal pointing into the desired half-space.
 * @param resolution Length resolution of the input surface.
 * @return True for a nonempty solid with every new opening sealed.
 */
bool KeepHalf(
    Mesh&                   candidate,
    std::span<const double> distances,
    Vector                  inward,
    double                  resolution) {
    std::vector<Face> discard;
    discard.reserve(candidate.FacesCount() / 2);
    for (auto face : candidate.Faces()) {
        /*
         * Vertices appended during Split belong to the plane by construction.
         * A child still straddling the plane would make this a partial cut.
         */
        bool positive = false, negative = false;
        for (auto v : candidate.Vertices(face)) {
            if (v.Index() < distances.size()) {
                positive |= distances[v.Index()] > 0;
                negative |= distances[v.Index()] < 0;
            }
        }
        if (positive && negative) {
            return false;
        }
        if (!positive && !negative) {
            /*
             * A coplanar wall belongs to the solid behind its outward normal.
             * Discarding all such faces would punch holes in tangent shells.
             */
            const auto anchor =
                Position(candidate, candidate.ToVertex(candidate.GetHalfedge(face)));
            Vector area(0);
            for (auto h : candidate.Halfedges(face)) {
                area += glm::cross(
                    Position(candidate, candidate.FromVertex(h)) - anchor,
                    Position(candidate, candidate.ToVertex(h)) - anchor);
            }
            negative = glm::dot(area, inward) > 0;
        }
        if (negative) {
            discard.push_back(face);
        }
    }
    if (discard.empty() || discard.size() == candidate.FacesCount()) {
        return false;
    }
    candidate.DeleteFaces(discard);
    return Detail::CapSection(candidate, -inward, resolution);
}

/**
 * @brief Computes the plane offset without losing the small term of a distant tangential point.
 * @param normal Direction scaled by an exact power of two.
 * @param point Any finite point on the infinite plane.
 * @return Compensated dot product.
 */
double Offset(Vector normal, Vector point) {
    /*
     * Recover product and sum roundoff separately. For example, choosing a
     * point (1e30, 1, -1e30) on x+y+z=1 must not move the cut to the origin.
     */
    std::array<double, 6> expansion{};
    size_t                size = 0;
    const auto            add  = [&](double term) {
        size_t out = 0;
        for (size_t i = 0; i < size; ++i) {
            const double other = expansion[i];
            const double sum   = term + other;
            const double tail  = sum - term;
            const double error = (term - (sum - tail)) + (other - tail);
            if (error != 0) {
                expansion[out++] = error;
            }
            term = sum;
        }
        expansion[out++] = term;
        size             = out;
    };
    for (int i = 0; i < 3; ++i) {
        const double product = normal[i] * point[i];
        add(std::fma(normal[i], point[i], -product));
        add(product);
    }
    double result = 0;
    for (size_t i = 0; i < size; ++i) {
        result += expansion[i];
    }
    return result;
}

/**
 * @brief Detects a missed interval after a sequence of chords in a concave polygon.
 * @param candidate Private branch before publication.
 * @param face Descendant to verify.
 * @param distances Signed distances of all original vertices.
 * @return True if no source corners remain on opposing sides of the same polygon.
 */
bool Separated(const Mesh& candidate, Face face, std::span<const double> distances) {
    bool positive = false, negative = false;
    for (auto v : candidate.Vertices(face)) {
        if (v.Index() < distances.size()) {
            positive |= distances[v.Index()] > 0;
            negative |= distances[v.Index()] < 0;
        }
    }
    return !positive || !negative;
}

/**
 * @brief Stages a complete set of plane sections, retrying only on fresh versions.
 * @param index Verified original surface.
 * @param distances One signed classification per original vertex.
 * @param touched Faces meeting the unbounded plane.
 * @param normal Unit direction toward retained material.
 * @param both Keep all geometry and insert edges only.
 * @param force Restore the original modeling triangles of crossing polygons.
 * @param status Distinguishes an existing seam from a checked new cut or failed candidate.
 * @return Private checked mesh, or null when nothing can be committed.
 */
std::shared_ptr<Mesh> Attempt(
    const Surface::Detail::ContactIndex& index,
    std::span<const double>              distances,
    const std::vector<Face>&             touched,
    Vector                               normal,
    bool                                 both,
    bool                                 force,
    PlaneCutStatus&                      status) {
    const auto&                           mesh = *index.source_;
    const Surface::Detail::ScopedRecycler isolated;
    status = PlaneCutStatus::UNSAFE_RESULT;
    try {
        std::vector<Face>     faces(touched);
        std::shared_ptr<Mesh> refined;
        if (!Detail::RefineCutFaces(index, faces, distances, force, refined)) {
            return {};
        }
        const Mesh& original  = refined ? *refined : mesh;
        auto        candidate = original.MakeSnapshot();
        if (!Split(original, *candidate, distances, faces)) {
            return {};
        }
        if (both) {
            /*
             * Every descendant must lie wholly on one side. An Euler check alone
             * cannot tell a skipped interval from a correct subdivision.
             */
            for (auto face : faces) {
                if (!Separated(*candidate, face, distances)) {
                    return {};
                }
            }
            for (size_t i = original.FacesSize(); i < candidate->FacesSize(); ++i) {
                if (!Separated(*candidate, Face(i), distances)) {
                    return {};
                }
            }
            if (candidate->FacesCount() == mesh.FacesCount()) {
                status = PlaneCutStatus::UNCHANGED;
                return {};
            }
            if (!Detail::SameEuler(mesh, *candidate) || !RefreshEditNormals(*candidate)) {
                return {};
            }
        } else {
            if (!KeepHalf(*candidate, distances, normal, index.minimum_length_) ||
                !RefreshEditNormals(*candidate)) {
                return {};
            }
        }
        status = PlaneCutStatus::CUT;
        return candidate;
    } catch (const TopologyException&) {
        return {};
    } catch (const std::domain_error&) {
        return {};
    }
}

}

/**
 * @brief Publishes an infinite plane section only after verifying every component.
 * @param mesh Editable original surface.
 * @param point A point on the plane.
 * @param normal Nonzero normal of arbitrary magnitude.
 * @param keep Which side of the cut to preserve.
 * @param tolerance Additional on-plane distance in model units.
 * @return Explicit status. Only CUT changes geometry, attributes or history.
 */
PlaneCutStatus
Knife::CutPlane(Mesh& mesh, Vector point, Vector normal, KnifeSide keep, double tolerance) {
    PlaneCutStatus status;
    if (auto result = Detail::Section(mesh, nullptr, point, normal, keep, tolerance, status)) {
        mesh = *result;
    }
    return status;
}

/**
 * @brief Retains the boolean command contract for callers interested only in a new edit.
 * @param mesh Surface to update after successful validation.
 * @param point A point on the plane in model units.
 * @param normal Plane normal of arbitrary length.
 * @param keep Both sides or the selected closed half.
 * @param tolerance Additional on-plane distance in model units.
 * @return True for a completed section with the requested boundary topology.
 */
bool Knife::Bisect(Mesh& mesh, Vector point, Vector normal, KnifeSide keep, double tolerance) {
    return CutPlane(mesh, point, normal, keep, tolerance) == PlaneCutStatus::CUT;
}

/**
 * @brief Evaluates the infinite plane equation directly without constructing a cutter.
 * @param mesh Original mesh.
 * @param index Optional spatial index of this exact version.
 * @param point Reference point.
 * @param normal Nonzero plane normal.
 * @param keep Side selection and orientation.
 * @param tolerance Additional on-plane tolerance.
 * @param status Output status of the complete operation.
 * @return Checked independent candidate, or null when no edit was made.
 */
std::shared_ptr<Mesh> Detail::Section(
    const Mesh&                          mesh,
    const Surface::Detail::ContactIndex* index,
    Vector                               point,
    Vector                               normal,
    KnifeSide                            keep,
    double                               tolerance,
    PlaneCutStatus&                      status) {
    status                 = PlaneCutStatus::INVALID_INPUT;
    const auto   magnitude = glm::abs(normal);
    const double maximum   = std::max({magnitude.x, magnitude.y, magnitude.z});
    if (!mesh.FacesCount() || !(maximum > 0) || !std::isfinite(maximum) ||
        !std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z) ||
        !(tolerance >= 0) || !std::isfinite(tolerance) ||
        (keep != KnifeSide::BOTH && keep != KnifeSide::POSITIVE && keep != KnifeSide::NEGATIVE)) {
        return {};
    }

    /*
     * A power of two preserves component ratios, even when the original
     * magnitude is too small or large for a squared length computation.
     */
    int exponent = 0;
    std::frexp(maximum, &exponent);
    for (int i = 0; i < 3; ++i) {
        normal[i] = std::scalbn(normal[i], -exponent - 2);
    }
    if (keep == KnifeSide::NEGATIVE) {
        normal = -normal;
    }
    const double length = glm::length(normal);
    if (!std::isfinite(length) || !(length > 0)) {
        return {};
    }
    const auto   weights   = glm::abs(normal);
    const double offset    = Offset(normal, point);
    const double threshold = tolerance * length;
    const bool   both      = keep == KnifeSide::BOTH;

    /*
     * Classify each original vertex once, independent of face traversal
     * order. Never enlarge the weld radius according to the distance of
     * the supplied plane point along its tangent directions.
     */
    std::vector<double> distances(mesh.VerticesSize());
    Base::ParallelFor(distances.size(), 4096, [&](size_t i) {
        const Vertex v(i);
        if (mesh.IsDeleted(v)) {
            return;
        }
        const auto   p = Position(mesh, v);
        const double d = glm::dot(normal, p) - offset;
        /*
         * The rim of an earlier cut is rounded once to the storage scalar.
         * Its projected rounding interval must still contain the same plane.
         * Otherwise a second identical cut may delete and recreate the cap.
         */
        const auto   scale = glm::dot(weights, glm::abs(p));
        const double error =
            8 * std::numeric_limits<double>::epsilon() * (scale + std::abs(offset)) +
            .5 * std::numeric_limits<Scalar>::epsilon() * scale;
        distances[i] = std::abs(d) <= std::max(threshold, error) ? 0. : d;
    });
    const auto [low, high] = std::minmax_element(distances.begin(), distances.end());
    if (low == distances.end() || !(*low < 0 && *high > 0)) {
        status = PlaneCutStatus::UNCHANGED;
        return {};
    }

    Surface::Detail::ContactIndex fresh;
    if (!index) {
        if (!PrepareCut(mesh, fresh)) {
            return {};
        }
        index = &fresh;
    }
    if ((!both && !index->closed_) || !mesh.SharesStateWith(*index->source_)) {
        return {};
    }

    /*
     * A crossed polygon has a connected triangle cover meeting the plane.
     * Reject entire subtrees with the plane normal as separating axis.
     */
    std::vector<Face> faces;
    double            limit = 0;
    const auto        score = [&](const XOS::TS::Detail::Bounds& box) {
        const auto   center = (box.low_ + box.high_) * .5;
        const double reach  = glm::dot(weights, (box.high_ - box.low_) * .5);
        const double error  = 16 * std::numeric_limits<double>::epsilon() *
                             (glm::dot(weights, glm::abs(center)) + std::abs(offset) + reach);
        return std::abs(glm::dot(normal, center) - offset) <= reach + error + threshold ? 0. : 1.;
    };
    index->tree_.Search(limit, score, [&](size_t id) {
        const auto& triangle = index->triangles_[id];
        const auto [a, b, c] = triangle.vertices_;
        const auto da = distances[a.Index()], db = distances[b.Index()], dc = distances[c.Index()];
        if (std::min({da, db, dc}) <= 0 && std::max({da, db, dc}) >= 0) {
            faces.push_back(triangle.owner_);
        }
    });
    std::sort(faces.begin(), faces.end());
    faces.erase(std::unique(faces.begin(), faces.end()), faces.end());

    /*
     * Keep planar polygons intact whenever possible. A cut closer than
     * the input's minimum admissible edge length can collapse on storage.
     * Retry by reusing only those corners. Finally restore the existing
     * tessellation of crossed faces if direct concave chords are ambiguous.
     */
    const auto unit   = normal / length;
    auto       result = Attempt(*index, distances, faces, unit, both, false, status);
    if (status != PlaneCutStatus::UNSAFE_RESULT) {
        return result;
    }
    bool         snapped = false;
    const double minimum = index->minimum_length_ * length;
    for (auto& value : distances) {
        if (value != 0 && std::abs(value) <= minimum) {
            value   = 0;
            snapped = true;
        }
    }
    if (snapped) {
        const auto [a, b] = std::minmax_element(distances.begin(), distances.end());
        if (!(*a < 0 && *b > 0)) {
            status = PlaneCutStatus::UNCHANGED;
            return {};
        }
        result = Attempt(*index, distances, faces, unit, both, false, status);
        if (status != PlaneCutStatus::UNSAFE_RESULT) {
            return result;
        }
    }
    return Attempt(*index, distances, faces, unit, both, true, status);
}

}
