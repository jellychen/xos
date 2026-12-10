/**
 * @file
 * @brief Tracks printable connections between sampled sites on successively advancing roofs.
 */

#include "surface-contacts.h"

#include "support-footprint.h"

#include <cmath>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Maps a local site to a pitch-sized spatial bucket.
 * @param point Local XY in millimeters.
 * @param spacing Cell size.
 * @return Signed cell coordinates.
 */
std::array<std::int64_t, 2> Cell(glm::dvec2 point, double spacing) noexcept {
    return {
        static_cast<std::int64_t>(std::floor(point.x / spacing)),
        static_cast<std::int64_t>(std::floor(point.y / spacing))};
}

}

/**
 * @brief Credits a previous site only across an unbroken, pitch-limited surface path.
 * @param point Candidate in local XY.
 * @param roof Candidate model underside layer.
 * @param spacing Contact pitch.
 * @param sections Local model geometry, ordered by height.
 * @param layers Print intervals.
 * @param stop Cancellation token.
 * @return True if the candidate is already sampled by an adjacent portion of the same surface.
 */
bool SurfaceContacts::Samples(
    glm::dvec2                 point,
    std::size_t                roof,
    double                     spacing,
    std::span<const EdgeIndex> sections,
    std::span<const Layer>     layers,
    std::stop_token            stop) const {
    const auto   cell   = Cell(point, spacing);
    const double radius = 0.8 * spacing;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const auto found = cells_.find({cell[0] + x, cell[1] + y});
            if (found == cells_.end()) {
                continue;
            }
            for (auto it = found->second.rbegin(); it != found->second.rend(); ++it) {
                const auto& [base, start] = *it;
                const double dz           = layers[roof].bottom_z_ - layers[base].bottom_z_;
                if (dz > radius || stop.stop_requested()) {
                    break;
                }
                const auto delta = point - start;
                if (base == roof || glm::dot(delta, delta) + dz * dz > radius * radius) {
                    continue;
                }
                // At each step the receiving model section must connect the previous site to
                // the next. A hole, a detached shell or a separate ceiling breaks the chain.
                auto a         = start;
                bool connected = true;
                for (std::size_t j = base + 1; j <= roof && connected; ++j) {
                    const auto t = (layers[j].bottom_z_ - layers[base].bottom_z_) / dz;
                    const auto b = start + t * delta;
                    connected    = !stop.stop_requested() &&
                                FitsSupportSection(sections[j], {a, b, 1e-8}, 0.0, true);
                    a = b;
                }
                if (connected) {
                    return true;
                }
            }
        }
    }
    return false;
}

/**
 * @brief Keeps the local site in its height-ordered spatial bucket.
 * @param point Local contact XY.
 * @param roof Underside layer.
 * @param spacing Spatial cell size.
 */
void SurfaceContacts::Add(glm::dvec2 point, std::size_t roof, double spacing) {
    cells_[Cell(point, spacing)].emplace_back(roof, point);
}

}
