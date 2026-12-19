/**
 * @file tube-cap.cc
 * @brief Samples circular roundovers with a shared pole or a continuous rolled lip.
 */

#include "tube-cap.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <glm/geometric.hpp>

namespace XOS::TS::Lathe::Detail {

/**
 * @brief Extends the cap beyond the endpoint while preserving the original wall.
 * @param soup Destination buffers.
 * @param frame Orthonormal axes and radius of the last wall ring.
 * @param section Local offsets around the center.
 * @param ratio Inner radius divided by outer radius.
 * @param vertex First unused position.
 * @param quad First unused corner of the quad region.
 * @param disk First unused corner of the triangle region.
 */
void TubeCap::Emit(
    Soup&                      soup,
    const TubeFrame&           frame,
    std::span<const glm::vec2> section,
    double                     ratio,
    size_t&                    vertex,
    size_t&                    quad,
    size_t&                    disk) const {
    const bool   hollow    = bore_ != UINT32_MAX;
    const size_t sides     = section.size();
    const double radius    = frame.radius_ * scale_;
    const double fillet    = amount_ * (hollow ? .5 * (1 - ratio) : 1.);
    const auto   axis      = glm::cross(frame.x_, frame.y_) * (reverse_ ? -radius : radius);
    auto         positions = soup.Vertices().View();
    auto         indices   = soup.FacesIndices().View();
    auto         uv        = soup.FacesVerticesUv().View();
    float        extent    = 0;
    if (!uv.empty()) {
        for (const auto p : section) {
            extent = std::max({extent, std::abs(p.x), std::abs(p.y)});
        }
    }

    uint32_t   previous = ring_;
    double     last     = 1;
    const auto connect  = [&](uint32_t target, double radial, bool pole) {
        auto& cursor = pole ? disk : quad;
        for (uint32_t j = 0; j < sides; ++j) {
            const auto next = j + 1 == sides ? 0 : j + 1;
            const auto a = reverse_ ? next : j, b = reverse_ ? j : next;
            indices[cursor]     = previous + a;
            indices[cursor + 1] = previous + b;
            indices[cursor + 2] = pole ? target : target + b;
            if (!pole) {
                indices[cursor + 3] = target + a;
            }
            if (!uv.empty()) {
                const auto      p = section[a] / extent * .5f;
                const auto      q = section[b] / extent * .5f;
                const glm::vec2 center(.5f);
                uv[cursor]     = center + p * float(last);
                uv[cursor + 1] = center + q * float(last);
                uv[cursor + 2] = center + q * float(radial);
                if (!pole) {
                    uv[cursor + 3] = center + p * float(radial);
                }
            }
            cursor += pole ? 3 : 4;
        }
        previous = target;
        last     = radial;
    };

    /*
     * At full roundness both quarter arcs reach the same ring. Visit it
     * once. A full dome similarly ends at a single pole without a zero ring.
     */
    const size_t rings = Rings();
    for (size_t k = 1; k <= rings; ++k) {
        const bool   inside = k > steps_;
        const auto   step   = inside ? rings + 1 - k : k;
        const double angle  = std::numbers::pi * .5 * double(step) / steps_;
        const double delta  = fillet * (1 - std::cos(angle));
        const double radial = inside ? ratio + delta : 1 - delta;
        const auto   center = frame.center_ + axis * (fillet * std::sin(angle));
        const auto   x = frame.x_ * (radius * radial), y = frame.y_ * (radius * radial);
        const auto   ring = uint32_t(vertex);
        for (auto p : section) {
            positions[vertex++] = glm::vec3(center + x * double(p.x) + y * double(p.y));
        }
        connect(ring, radial, false);
    }
    if (hollow) {
        connect(bore_, ratio, false);
    } else {
        positions[vertex] = glm::vec3(frame.center_ + axis * fillet);
        connect(uint32_t(vertex++), 0, true);
    }
}

}
