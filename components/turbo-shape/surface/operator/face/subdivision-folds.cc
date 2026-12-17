/**
 * @file subdivision-folds.cc
 * @brief Repairs local overshoot along the segment from a smooth sample to its linear counterpart.
 */

#include "subdivision-folds.h"

#include "surface/doctor/doctor.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace XOS::TS::Surface::Detail {

namespace {

/**
 * @brief Stores only moving points of a failed child patch.
 */
struct Sample {
    /**
     * @brief Stable child slot and its smooth and linear positions in model coordinates.
     */
    Vertex vertex_;
    Point  smooth_;
    Point  linear_;
};

/**
 * @brief Reconstructs a linear sample from the unsplit endpoints of a control edge.
 * @param parent Control version whose original slots are retained in the child.
 * @param child Unpublished refined topology.
 * @param vertex Child point in the affected region.
 * @return Original control point, chord midpoint, or unchanged face centroid.
 */
Point LinearPoint(const Mesh& parent, const Mesh& child, Vertex vertex) {
    if (parent.Available(vertex)) {
        return parent.GetPosition(vertex);
    }
    Vertex first;
    for (auto neighbor : child.Vertices(vertex)) {
        if (parent.Available(neighbor)) {
            if (first.IsValid()) {
                return (parent.GetPosition(first) + parent.GetPosition(neighbor)) * Scalar(.5);
            }
            first = neighbor;
        }
    }
    return child.GetPosition(vertex);
}

/**
 * @brief Searches for the smallest verified retreat inside a sampled interval.
 * @param child Unpublished child with fixed connectivity.
 * @param samples Original and linear positions of the selected points.
 * @return Accepted interpolation parameter, or zero when no safe trial was found.
 */
Scalar Backtrack(Mesh& child, const std::vector<Sample>& samples) {
    const auto apply = [&](Scalar t) {
        for (const auto& sample : samples) {
            child.SetPosition(sample.vertex_, sample.smooth_ * (1 - t) + sample.linear_ * t);
        }
    };
    Doctor::Report trial;
    Scalar         low = 0;
    for (Scalar high = Scalar(1) / 16; high <= 1; high *= 2) {
        apply(high);
        if (!InspectSubdivision(child, trial)) {
            low = high;
            continue;
        }

        /*
         * Only retain inspected points. No monotonicity of intersections is assumed
         * beyond using the last verified upper endpoint as an admissible result.
         */
        for (int step = 0; step < 6; ++step) {
            const Scalar mid = (low + high) * Scalar(.5);
            apply(mid);
            if (InspectSubdivision(child, trial)) {
                high = mid;
            } else {
                low = mid;
            }
        }
        /*
         * Leave a small clearance for the next stencil instead of placing a
         * vertex at the first contact-free floating point position.
         */
        const auto safe = std::min(Scalar(1), high * Scalar(1.125));
        apply(safe);
        if (InspectSubdivision(child, trial)) {
            return safe;
        }
        apply(high);
        return high;
    }
    apply(0);
    return 0;
}

}

/**
 * @brief Audits open patches and closed solids without changing positions.
 * @param mesh Active or private version.
 * @param audit Full report including unresolved polygons.
 * @return Whether the surface is eligible for subdivision or publication.
 */
bool InspectSubdivision(const Mesh& mesh, Doctor::Report& audit) {
    audit = Doctor::Inspect(mesh);
    if (audit.open_halfedges_.empty()) {
        return audit.IsClean();
    }
    return audit.manifold_ && audit.complete_ && audit.intersections_.empty() &&
           audit.isolated_vertices_.empty() && audit.invalid_vertices_.empty() &&
           audit.degenerate_faces_.empty() && audit.degenerate_edges_.empty() &&
           audit.unresolved_faces_.empty();
}

/**
 * @brief Selects only the vertices of problematic faces, expanding by one ring if necessary.
 * @param parent Control cage at this level.
 * @param child Failed child with intact connectivity.
 * @param audit Initial rejection report.
 * @param report Correction summary for the complete operation.
 * @return True when verification succeeded with no connectivity changes.
 */
bool PreventFolds(
    const Mesh&                 parent,
    Mesh&                       child,
    const Doctor::Report&       audit,
    FaceOps::SubdivisionReport& report) {
    if (!audit.manifold_ || (audit.unresolved_faces_.empty() && audit.intersections_.empty())) {
        return false;
    }
    std::vector<Vertex> patch;
    const auto          collect = [&](const auto& faces) {
        for (auto face : faces) {
            for (auto vertex : child.Vertices(face)) {
                patch.push_back(vertex);
            }
        }
    };
    collect(audit.unresolved_faces_);
    for (const auto& region : audit.intersections_) {
        collect(region.faces_);
    }

    std::vector<Sample> samples;
    for (int ring = 0; ring <= 1; ++ring) {
        if (ring > 0) {
            const size_t count = patch.size();
            for (size_t i = 0; i < count; ++i) {
                for (auto neighbor : child.Vertices(patch[i])) {
                    patch.push_back(neighbor);
                }
            }
        }
        std::sort(patch.begin(), patch.end());
        patch.erase(std::unique(patch.begin(), patch.end()), patch.end());
        samples.clear();
        for (auto v : patch) {
            const auto& smooth = child.GetPosition(v);
            const auto  linear = LinearPoint(parent, child, v);
            if (!std::equal(smooth.data(), smooth.data() + 3, linear.data())) {
                samples.push_back({v, smooth, linear});
            }
        }
        if (samples.empty() || Backtrack(child, samples) == 0) {
            continue;
        }

        /*
         * Coordinates on permanent creases and face points already equal their linear
         * samples. UVs and discrete labels stay on the same original corners.
         */
        ++report.adjusted_levels_;
        for (const auto& sample : samples) {
            const auto& p = child.GetPosition(sample.vertex_);
            if (!std::equal(p.data(), p.data() + 3, sample.smooth_.data())) {
                ++report.adjusted_vertices_;
                const auto delta         = p - sample.smooth_;
                report.max_displacement_ = std::max(
                    report.max_displacement_,
                    std::hypot(double(delta[0]), double(delta[1]), double(delta[2])));
            }
        }
        return true;
    }
    return false;
}

}
