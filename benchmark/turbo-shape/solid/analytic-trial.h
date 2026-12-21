/**
 * @file analytic-trial.h
 * @brief Measures ellipse contacts and sketch placement against shared geometric cases.
 */

#ifndef TS_TEST_SOLID_ANALYTIC_TRIAL_H
#define TS_TEST_SOLID_ANALYTIC_TRIAL_H

#include <solid/curve/ellipse-distance.h>

#include <chrono>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace XOS::TS::Solid::Trial {

/**
 * @brief Reads one world vector from the row.
 * @param point Destination.
 */
inline void ReadWorld(glm::dvec3& point) {
    std::cin >> point.x >> point.y >> point.z;
}

/**
 * @brief Compares native geometric data and the two closest point witnesses without timing text
 * output.
 */
inline void AnalyticTrial() {
    using Clock      = std::chrono::steady_clock;
    const auto write = [](glm::dvec3 p) { std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z; };
    unsigned   id, kind;
    while (std::cin >> id >> kind) {
        SpatialEllipse source, other;
        glm::dvec2     range;
        glm::dvec3     normal;
        double         angle;
        unsigned       count;
        for (auto* e : {&source, &other}) {
            ReadWorld(e->frame_.origin_);
            ReadWorld(e->frame_.du_);
            ReadWorld(e->frame_.dv_);
            std::cin >> e->radii_.x >> e->radii_.y;
        }
        ReadWorld(normal);
        if (!(std::cin >> range.x >> range.y >> angle >> count) || count < 4 || count > 11 ||
            kind > 9) {
            throw std::runtime_error("invalid analytic case");
        }
        std::vector<glm::dvec2> p(count);
        for (auto& x : p) {
            if (!(std::cin >> x.x >> x.y)) {
                throw std::runtime_error("missing planar control");
            }
        }
        const auto& frame = other.frame_;
        std::cout << id;
        if (kind < 5) {
            EllipseTarget target = frame.origin_;
            switch (kind) {
            case 1: target = SpatialLine{frame.origin_, frame.du_}; break;
            case 2: target = frame; break;
            case 3:
                target = SpatialArc{frame.origin_, normal, frame.du_, other.radii_.x, 0., angle};
                break;
            case 4:  target = other; break;
            default: break;
            }
            unsigned                    polls  = 0;
            const std::function<bool()> cancel = [&] {
                ++polls;
                return false;
            };
            const auto start = Clock::now();
            const auto r     = EllipseClosest(source, range, target, cancel);
            const auto ns =
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
            std::cout << ' ' << ns << ' ' << polls;
            if (r) {
                std::cout << ' ' << r->parameter_ << ' ' << r->distance_ << ' ' << r->gap_ << ' '
                          << r->certified_;
                write(r->on_ellipse_);
                write(r->on_target_);
            }
        } else {
            SketchSegment segment = PlanarLine{p[0], p[1]};
            switch (kind) {
            case 6:  segment = CircularArc{p[0], other.radii_.x, range.x, angle}; break;
            case 7:  segment = PlanarCubic{p[0], p[1], p[2], p[3]}; break;
            case 8:  segment = ConicSegment{p[0], p[1], p[2], other.radii_.x}; break;
            case 9:  segment = std::span<const glm::dvec2>(p); break;
            default: break;
            }
            const auto start  = Clock::now();
            const auto placed = SegCurve(segment, source.frame_);
            const auto ns =
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
            std::cout << ' ' << ns << " 0";
            if (placed) {
                if (const auto* line = std::get_if<SpatialLine>(&*placed)) {
                    std::cout << " 0";
                    write(line->front());
                    write(line->back());
                } else if (const auto* arc = std::get_if<SpatialArc>(&*placed)) {
                    std::cout << " 1";
                    write(arc->center_);
                    write(arc->axis_);
                    write(arc->reference_);
                    std::cout << ' ' << arc->radius_ << ' ' << arc->start_ << ' ' << arc->end_;
                } else {
                    const auto& spline = std::get<Curve>(*placed);
                    std::cout << " 2 " << spline.Space().Degree();
                    for (double k : spline.Space().Knots()) {
                        std::cout << ' ' << k;
                    }
                    for (auto h : spline.Controls()) {
                        write(glm::dvec3(h) / h.w);
                        std::cout << ' ' << h.w;
                    }
                }
            }
        }
        std::cout << '\n';
    }
}

}

#endif
