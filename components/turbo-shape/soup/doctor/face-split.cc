/**
 * @file face-split.cc
 * @brief Keeps temporary geometry consistent with the checked modeling triangulation.
 */

#include "face-split.h"

#include "tessellation/quad-split.h"

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Selects checked diagonals without flattening any output corner.
 * @param points Original coordinates.
 * @param ring Verified vertex slots in perimeter order.
 * @param output Receives complete triples, or an empty stream on failure.
 */
void FaceSplit::Split(
    std::span<const glm::vec3> points,
    std::span<const uint32_t>  ring,
    Ring&                      output) {
    output.clear();
    if (ring.size() == 3) {
        output.assign(ring.begin(), ring.end());
        return;
    }
    if (ring.size() == 4) {
        output.resize(6);
        const auto count = XOS::TS::Detail::SplitQuad(
            points[ring[0]],
            points[ring[1]],
            points[ring[2]],
            points[ring[3]],
            ring.data(),
            output.data());
        if (count != 6) {
            output.clear();
        }
        return;
    }

    /*
     * Distinct legal diagonals can change the actual surface of a warped polygon.
     * Use the same projected triangulation for validation, clipping and publication.
     */
    if (ring.size() < 3 || !validator_.Prepare(points, ring)) {
        return;
    }

    clipper_.SetPosition(glm::value_ptr(points.front()));
    clipper_.Subdivision(ring.data(), ring.size(), clipped_, TriangulationMode::CHECKED);
    if (clipped_.size() != ring.size() - 2) {
        return;
    }
    validator_.Stabilize(points, clipped_);
    const bool flip = validator_.Clockwise();
    output.reserve(3 * clipped_.size());
    for (const auto& triangle : clipped_) {
        output.push_back(triangle[0]);
        output.push_back(triangle[flip ? 2 : 1]);
        output.push_back(triangle[flip ? 1 : 2]);
    }
}

}
