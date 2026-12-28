#pragma once
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <numbers>

namespace XOS::Sr3d::Detail {
// Distances are model units. Ring dimensions stay in logical screen points.
struct ContactDial {
    static constexpr float radius = 36.f;
    glm::vec2 center_{};
    bool hot_{}, active_{};
    bool operator==(const ContactDial&) const = default;

    bool Hit(glm::vec2 cursor) const {
        return std::abs(glm::distance(cursor, center_) - radius) <= 6.f;
    }
};

struct ContactTurn {
    glm::vec2 center_{};
    std::optional<glm::vec2> previous_;
    double distance_{}, first_{}, aspect_{1.};

    // A ring rotates the section angle atan(second / first). Measure the
    // pointer angle in viewport coordinates, keeping hit testing in points.
    void Start(glm::vec2 center, glm::vec2 cursor, double first, double second, double aspect = 1.) {
        center_ = center;
        previous_ = cursor - center;
        first_ = first;
        distance_ = second;
        aspect_ = aspect > 0. && std::isfinite(aspect) ? aspect : 1.;
    }

    void StartAngle(glm::vec2 center, glm::vec2 cursor, double degrees, double aspect = 1.) {
        Start(center, cursor, 0., degrees, aspect);
    }

    double Move(glm::vec2 cursor, bool fine, bool snap, std::optional<double> limit = {}) {
        if (limit) distance_ = *limit;
        const auto next = cursor - center_;
        // Ignore the singularity even when a fast move skips the center sample.
        if (glm::length(next) < 8.f) {
            previous_.reset();
        } else {
            if (previous_) {
                const auto p = glm::dvec2(*previous_);
                const auto q = glm::dvec2(next);
                const double cross = p.y * q.x - p.x * q.y;
                if (glm::dot(p, q) >= 0. || std::abs(cross) >= 8. * glm::length(q - p)) {
                    const double delta = std::atan2(cross * aspect_,
                        p.x * q.x + p.y * q.y * aspect_ * aspect_) * (fine ? .1 : 1.);
                    if (first_ > 0.) {
                        const double angle = std::atan2(distance_, first_) + delta;
                        // Stop before the tangent wraps. Solid can impose a tighter
                        // bound later, in which case the next sample starts there.
                        distance_ = angle >= std::atan2(1.e6, first_) ? 1.e6
                                  : angle <= 0. ? .001 : first_ * std::tan(angle);
                    } else {
                        distance_ += delta * 180. / std::numbers::pi;
                    }
                }
            }
            previous_ = next;
        }
        const double maximum = first_ > 0. ? 1.e6 : 89.999;
        distance_ = std::clamp(distance_, .001, maximum);
        return snap ? std::clamp(std::round(distance_), .001, maximum) : distance_;
    }
};
}
