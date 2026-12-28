/**
 * @file face-index.h
 * @brief Indexes conservative face bounds for repeated queries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_FACE_INDEX_H
#define TS_SOLID_QUERY_FACE_INDEX_H

#include "contour-index.h"
#include "sweep-profile.h"

#include "solid/surface/projector.h"
#include "solid/topo/round-profile.h"

#include <limits>
#include <mutex>
#include <glm/common.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Flat preorder node containing one face or a range of children.
 */
struct FaceBox {
    /**
     * @brief Conservative Cartesian limits including the face representation error.
     */
    glm::dvec3 low_{std::numeric_limits<double>::max()}, high_{-std::numeric_limits<double>::max()};

    /**
     * @brief Original face number at a leaf and first node beyond this subtree.
     */
    std::size_t face_ = 0, skip_ = 0;

    /**
     * @brief Tests a point against the expanded box.
     * @param p Query location.
     * @param pad Nonnegative distance slack.
     * @return True if the box cannot exclude the location.
     */
    [[nodiscard]] bool Near(glm::dvec3 p, double pad) const noexcept {
        for (int i = 0; i < 3; ++i) {
            if (p[i] < low_[i] - pad || p[i] > high_[i] + pad) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Tests a bounded forward ray by clipping its distance interval.
     * @param origin Ray start.
     * @param direction Unit direction.
     * @param pad Model distance padding.
     * @param reach Last distance of interest.
     * @return False only when disjoint.
     */
    [[nodiscard]] bool Reached(glm::dvec3 origin, glm::dvec3 direction, double pad, double reach)
        const noexcept;
};

/**
 * @brief Keeps the source body alive for all cached geometric references.
 */
class FaceIndex {
public:

    /**
     * @brief Builds a balanced tree with one leaf per face.
     * @param body Valid immutable source.
     */
    explicit FaceIndex(const Body& body);

    /**
     * @brief Lazily measures the tight body box for repeated pick queries.
     * @return Diagonal length or no value if bounds cannot be resolved.
     */
    [[nodiscard]] std::optional<double> Diagonal() const;

    /**
     * @brief Caches the vertex and quarter-edge span used for interactive picks.
     * @return Finite positive model size with a unit fallback.
     */
    [[nodiscard]] double PickSize() const;

    /**
     * @brief Reads the natural parameterization, before orienting the normal.
     * @param face Valid face number.
     * @return Borrowed frame or null for a curved support.
     */
    [[nodiscard]] const PlaneForm* Plane(std::size_t face) const noexcept {
        const auto& shell = body_.Shell();
        return shell.geometry_ ? std::get_if<PlaneForm>(shell.geometry_->surfaces_[face].Form())
                               : &shell.faces_[face].plane_;
    }

    /**
     * @brief Whether a bounded analytic intersection is available.
     * @param face Valid face number.
     * @return True for plane polygons or a recognized round solid.
     */
    [[nodiscard]] bool Exact(std::size_t face) const noexcept {
        return round_.has_value() || polygon_[face];
    }

    /**
     * @brief Distinguishes a verified closed wall from its two-chart counterpart.
     * @return True for a recognized cylinder or straight tube with paired seam uses.
     */
    [[nodiscard]] bool PeriodicRound() const noexcept {
        return round_ && body_.Shell().geometry_->turn_;
    }

    /**
     * @brief Maps a round face to its role in the analytic split-wall calculations.
     * @param face Valid native face number.
     * @return Zero or one for the decks, two or three outside and four or five inside.
     */
    [[nodiscard]] std::size_t RoundSlot(std::size_t face) const noexcept {
        if (!PeriodicRound()) {
            return face;
        }
        constexpr std::array<std::size_t, 4> kSlots{0, 2, 1, 4};
        return kSlots[face];
    }

    /**
     * @brief Looks up an optional straight-edge contour hierarchy.
     * @param face Native face number.
     * @return Borrowed hierarchy or null for a small or curved face.
     */
    [[nodiscard]] const ContourIndex* Contour(std::size_t face) const noexcept;

    /**
     * @brief Visits candidates without allocating a traversal stack.
     * @param test Conservative node predicate.
     * @param visit Leaf callback taking a face index.
     */
    template <class Test, class Visit>
    void Walk(const Test& test, const Visit& visit) const {
        for (std::size_t i = 0; i < tree_.size();) {
            const auto& node = tree_[i];
            if (!test(node)) {
                i = node.skip_;
                continue;
            }
            if (++i == node.skip_) {
                visit(node.face_);
            }
        }
    }

    /**
     * @brief Snapshot followed by optional borrowed supports for complete round walls.
     */
    Body                        body_;
    std::optional<RoundProfile> round_;

    /**
     * @brief Unpadded world limits, present only when vertices give every extremum.
     */
    std::optional<std::array<glm::dvec3, 2>> polygon_bounds_;

    /**
     * @brief Outward planar unit normals and projector starts for freeform faces.
     */
    std::vector<glm::dvec3>                        normals_;
    std::vector<std::unique_ptr<SurfaceProjector>> projectors_;

    /**
     * @brief Sparse crossing indices for large polygons in increasing face order.
     */
    std::vector<ContourIndex> contours_;

    /**
     * @brief Looks up checked trim data for mixed line and arc distance queries.
     * @return Borrowed data for a supported straight sweep or null.
     */
    [[nodiscard]] const SweepQuery* Sweep() const noexcept {
        return sweep_.get();
    }

    /**
     * @brief Projects onto a supported trimmed face, clamping to the boundary.
     * @param face Face number accepted by Exact.
     * @param point Finite world position.
     * @param outlineOnly Ignore interior loops for an outline projection.
     * @return Closest point on the closed trim.
     */
    [[nodiscard]] glm::dvec3 Foot(std::size_t face, glm::dvec3 point, bool outlineOnly = false)
        const noexcept;

private:

    /**
     * @brief Shared by all readers of this immutable snapshot.
     */
    mutable std::once_flag        diagonal_once_, pick_once_;
    mutable double                pick_size_ = 1.;
    mutable std::optional<double> diagonal_;

    /**
     * @brief Preorder hierarchy and exact straight-edged plane flags indexed by face.
     */
    std::vector<FaceBox>       tree_;
    std::vector<unsigned char> polygon_;

    /**
     * @brief Optional verified sweep profile for shell distance and containment.
     */
    std::shared_ptr<const SweepQuery> sweep_;

    /**
     * @brief Partitions a nonempty leaf range along its widest coordinate.
     * @param leaves Mutable candidate range during construction.
     */
    void Build(std::span<FaceBox> leaves);
};

}

#endif
