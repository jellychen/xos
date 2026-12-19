/**
 * @file triangularization.cc
 * @brief Minimizes the squared triangle areas over admissible polygon diagonals.
 */

#include "triangularization.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace XOS::TS::Surface {
namespace {

/**
 * @brief Retains the working storage while processing consecutive faces.
 */
class Triangulation {
public:

    /**
     * @brief Records a writable surface without detaching its position pages.
     * @param mesh Candidate receiving the new faces and diagonals.
     */
    explicit Triangulation(Mesh& mesh) : mesh_(mesh) {
    }

    /**
     * @brief Plans a complete split before changing the face.
     * @param face Live face on a manifold surface.
     * @return True when the face is a triangle or was fully split.
     */
    bool Apply(Face face) {
        const auto first = mesh_.GetHalfedge(face);
        if (mesh_.NextHalfedge(mesh_.NextHalfedge(first)) == mesh_.PrevHalfedge(first)) {
            return true;
        }
        sides_.clear();
        auto side = first;
        do {
            sides_.push_back(side);
            side = mesh_.NextHalfedge(side);
        } while (side != first);

        const auto n = sides_.size();
        if (n < 3 || !Prepare()) {
            return false;
        }
        if (n == 4) {
            return SplitQuad();
        }

        /*
         * An existing chord cannot be shared by two more faces. Check it once
         * per interval instead of walking three vertex fans for every split.
         */
        costs_.assign(n * n, kInvalid);
        splits_.resize(n * n);
        for (size_t i = n - 1; i-- > 0;) {
            auto* best               = costs_.data() + i * n;
            auto* middle             = splits_.data() + i * n;
            best[i + 1]              = 0;
            const auto outgoing      = mesh_.NextHalfedge(sides_[i]);
            const bool hasOtherEdges = mesh_.NextHalfedge(mesh_.OppositeHalfedge(outgoing)) !=
                                       mesh_.OppositeHalfedge(sides_[i]);
            /*
             * At split m, all intervals [i,m] and [m,j] are final. Updating
             * all j together streams two contiguous rows in ascending order.
             * Strict improvement keeps the original tie break.
             */
            for (size_t m = i + 1; m < n; ++m) {
                if (hasOtherEdges && m > i + 1 && (i != 0 || m != n - 1) && Occupied(i, m)) {
                    best[m] = kInvalid;
                }
                const auto left = best[m];
                if (!std::isfinite(left)) {
                    continue;
                }
                const auto* right = costs_.data() + m * n;
#if defined(__clang__)
#pragma clang loop vectorize(enable)
#endif
                for (size_t j = m + 1; j < n; ++j) {
                    const auto value   = left + Weight(i, m, j) + right[j];
                    const bool improve = value < best[j];
                    best[j]            = improve ? value : best[j];
                    middle[j]          = improve ? m : middle[j];
                }
            }
        }
        if (!std::isfinite(costs_[n - 1])) {
            return false;
        }

        pending_.clear();
        pending_.reserve(n);
        pending_.emplace_back(0, n - 1);
        while (!pending_.empty()) {
            const auto [i, j] = pending_.back();
            pending_.pop_back();
            const auto m = splits_[i * n + j];
            Cut(i, m);
            Cut(m, j);
        }
        return true;
    }

private:

    /**
     * @brief Rejects impossible subproblems without a sentinel vertex index.
     */
    static constexpr Scalar kInvalid = std::numeric_limits<Scalar>::infinity();

    /**
     * @brief Caches coordinates and bounds the fourth powers used by the objective.
     * @return True for finite coordinates.
     */
    bool Prepare() {
        points_.clear();
        Scalar maximum = 0;
        for (auto side : sides_) {
            const auto& p = mesh_.ToVertexPosition(side);
            points_.push_back(p);
            for (int axis = 0; axis < 3; ++axis) {
                if (!std::isfinite(p[axis])) {
                    return false;
                }
                maximum = std::max(maximum, std::abs(p[axis]));
            }
        }

        /*
         * Scaling by a power of two preserves the legacy tie order. Avoid a
         * reciprocal here since even finite subnormal coordinates are valid.
         */
        int exponent = 0;
        std::frexp(maximum, &exponent);
        if (exponent > 20 || exponent < -20) {
            for (auto& p : points_) {
                for (int axis = 0; axis < 3; ++axis) {
                    p[axis] = std::scalbn(p[axis], -exponent);
                }
            }
        }
        normal_ = Point(0, 0, 0);
        for (size_t i = 2; i < points_.size(); ++i) {
            normal_ += Cross(points_[i - 1] - points_[0], points_[i] - points_[0]);
        }
        return true;
    }

    /**
     * @brief Checks a proposed internal diagonal against the existing mesh.
     * @param i First corner.
     * @param j Second corner.
     * @return True when the pair already has an edge outside the polygon.
     */
    bool Occupied(size_t i, size_t j) const {
        return mesh_.FindHalfedge(mesh_.ToVertex(sides_[i]), mesh_.ToVertex(sides_[j])).IsValid();
    }

    /**
     * @brief Ranks split costs with a preference for the polygon winding.
     * @param i First corner.
     * @param m Split corner.
     * @param j Last corner.
     * @return Finite cost even when the polygon has no preferred orientation.
     */
    Scalar Weight(size_t i, size_t m, size_t j) const {
        const auto cross = Cross(points_[m] - points_[i], points_[j] - points_[i]);
        /*
         * Keep occupied links as the only forbidden diagonals. A large
         * finite cost preserves the preferred ear order on concave rings
         * while permitting a split when the projection is ambiguous.
         */
        constexpr Scalar kAlternate = Scalar(1e29);
        return Dot(cross, normal_) > 0 ? Sqrnorm(cross) : kAlternate;
    }

    /**
     * @brief Solves the four-corner case without allocating a table. Ties favor BD.
     */
    bool SplitQuad() {
        const auto   bd    = Weight(0, 1, 3) + Weight(1, 2, 3);
        const auto   ac    = Weight(0, 1, 2) + Weight(0, 2, 3);
        const size_t first = bd <= ac ? 1 : 0;
        if (!Occupied(first, first + 2)) {
            mesh_.InsertEdge(sides_[first], sides_[first + 2]);
        } else if (!Occupied(1 - first, 3 - first)) {
            mesh_.InsertEdge(sides_[1 - first], sides_[3 - first]);
        } else {
            return false;
        }
        return true;
    }

    /**
     * @brief Inserts a planned chord in legacy order and queues its interior.
     * @param i First corner on the current interval.
     * @param j Last corner on the current interval.
     */
    void Cut(size_t i, size_t j) {
        if (i + 1 == j) {
            return;
        }
        /*
         * The first side may already belong to the preceding ear. The next
         * boundary side always lies inside this interval and locates its start.
         */
        const auto start = mesh_.PrevHalfedge(sides_[i + 1]);
        if (start == sides_[i]) {
            mesh_.InsertEdge(start, sides_[j]);
        } else {
            mesh_.InsertEdge(sides_[j], start);
        }
        if (i + 2 < j) {
            pending_.emplace_back(i, j);
        }
    }

    /**
     * @brief Polygon mesh under construction.
     */
    Mesh& mesh_;

    /**
     * @brief Original incoming halfedge of each corner.
     */
    std::vector<Halfedge> sides_;

    /**
     * @brief Local coordinates in contour order.
     */
    std::vector<Point> points_;

    /**
     * @brief Oriented area vector used to rank candidate ears.
     */
    Point normal_;

    /**
     * @brief Minimum weight of each contiguous interval in row-major order.
     */
    std::vector<Scalar> costs_;

    /**
     * @brief Best middle corner for each reachable interval.
     */
    std::vector<IndexType> splits_;

    /**
     * @brief Remaining intervals with at least four vertices.
     */
    std::vector<std::pair<size_t, size_t>> pending_;
};
}

/**
 * @brief Reports split failures in the original pass over source faces.
 * @param mesh Private candidate with valid face rings.
 * @return False when an input polygon has no available triangulation.
 */
bool Detail::SplitPolygons(Mesh& mesh) {
    Triangulation solver(mesh);
    for (auto face : mesh.Faces()) {
        if (!solver.Apply(face)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Triangulates every source face with a shared workspace.
 * @param mesh Candidate surface with valid face rings.
 */
void Triangulate(Mesh& mesh) {
    Triangulation solver(mesh);
    for (auto face : mesh.Faces()) {
        solver.Apply(face);
    }
}

/**
 * @brief Splits one live polygon when a complete admissible solution exists.
 * @param mesh Candidate surface with valid face rings.
 * @param face Polygon to triangulate.
 */
void Triangulate(Mesh& mesh, Face face) {
    if (mesh.Available(face)) {
        Triangulation(mesh).Apply(face);
    }
}

}
