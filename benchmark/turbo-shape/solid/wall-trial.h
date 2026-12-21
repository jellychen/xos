/**
 * @file wall-trial.h
 * @brief Replays world-space face selections and wall scans on closed native solids.
 */

#ifndef TS_TEST_SOLID_WALL_TRIAL_H
#define TS_TEST_SOLID_WALL_TRIAL_H

#include <solid/solid.h>

#include <chrono>
#include <cmath>
#include <glm/geometric.hpp>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace XOS::TS::Solid::Trial {

/**
 * @brief Measures the same selected face and material samples as SolidCore.
 * @param id Fixture number.
 * @param probe Prepared native query.
 * @param q Selected face and plane points.
 * @param picks Original selection rays.
 * @throws std::runtime_error On inconsistent topology or an unresolved classification.
 */
inline void MeasureSelection(
    std::size_t              id,
    const BodyQuery&         probe,
    const WallQuery&         q,
    std::span<const PickRay> picks) {
    const auto& [start, dir]     = picks.front();
    const auto              f    = q.faces_.front();
    const double            tol  = probe.ZoneTolerance();
    const auto              hits = probe.Ray(start, dir, tol).value();
    const auto              p    = hits.at(0).point_;
    std::vector<glm::dvec3> points{start, p, p + .001 * dir, p - .001 * dir};
    for (const auto xy : q.points_) {
        points.push_back(q.origin_ + q.x_ * xy.x + q.y_ * xy.y);
    }
    const auto classes   = probe.PointClasses(points).value();
    const auto distances = probe.FaceDistances(f, points).value();
    const auto picked    = probe.FireRays(picks);
    const auto normal    = probe.OutwardNormal(f, p, tol).value();
    const auto level     = probe.FaceSquareLevel(f, dir, start);
    const auto line      = probe.FaceLineHit(f, points[2], dir, tol).value();
    const auto closest   = probe.ClosestToPoint(start, q.faces_.first(1)).value();
    const auto c         = probe.Classify(p).value();
    const auto plane     = probe.FacePlane(f);
    if (picked.empty() || picked[0].status_ != PickStatus::HIT || picked[0].hit_.face_ != f ||
        glm::distance(picked[0].normal_, normal) > 1.e-8 ||
        (plane && glm::distance(glm::cross(plane->du_, plane->dv_), normal) > 1.e-8)) {
        throw std::runtime_error("Selection orientation or ray failure");
    }
    std::cout << id << ' ' << int(c.location_) << ' ' << (c.face_ == f) << ' ' << hits.size() << ' '
              << picked[0].hit_.distance_ << ' ' << (level ? level->x : -1.) << ' '
              << (level ? level->y : -1.) << ' ' << closest.second << ' ' << bool(plane);
    for (const auto xyz : {p, normal, line, closest.first}) {
        std::cout << ' ' << xyz.x << ' ' << xyz.y << ' ' << xyz.z;
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto sides = probe.MaterialSidesAt(points[i], dir).value();
        std::cout << ' ' << int(classes.at(i)) << ' ' << distances.at(i) << ' '
                  << bool(probe.PointOnFace(f, points[i], tol)) << ' '
                  << bool(probe.PointOnFace(f, points[i], tol, true)) << ' ' << sides.negative_
                  << ' ' << sides.positive_;
    }
    std::cout << '\n';
}

/**
 * @brief Reads one wall query per row and writes all point and interval results.
 * @param measure Read selection measurements instead of wall classifications.
 * @throws std::runtime_error On a malformed fixture or a failed face selection.
 */
inline void WallTrial(bool measure) {
    using Clock      = std::chrono::steady_clock;
    const auto value = []() {
        double x;
        if (!(std::cin >> x) || !std::isfinite(x)) {
            throw std::runtime_error("Invalid wall fixture");
        }
        return x;
    };
    const auto count = [&]() {
        const auto n = value();
        if (n < 0. || n > 65536. || n != std::floor(n)) {
            throw std::runtime_error("Invalid wall count");
        }
        return std::size_t(n);
    };
    const auto point = [&]() { return glm::dvec3{value(), value(), value()}; };
    const auto uv    = [&]() { return glm::dvec2{value(), value()}; };
    const auto ring  = [&]() {
        std::vector<glm::dvec2> vertices(count());
        for (auto& p : vertices) {
            p = uv();
        }
        return vertices;
    };
    std::cout << std::setprecision(17);
    std::size_t id;
    while (std::cin >> id) {
        const auto height = value();
        const auto rings  = count();
        Body       body;
        if (rings) {
            Region region;
            region.outer_ = ring();
            for (std::size_t i = 1; i < rings; ++i) {
                region.holes_.push_back(ring());
            }
            body = Extrude(region, height);
        } else {
            body = Cylinder(value(), height);
        }
        if (!body || !body.Shell().IsClosedManifold()) {
            throw std::runtime_error("Non-manifold wall fixture");
        }
        const BodyQuery          probe(body);
        std::vector<std::size_t> faces(count());
        std::vector<PickRay>     picks;
        for (auto& f : faces) {
            const auto start     = point();
            const auto direction = point();
            picks.emplace_back(start, direction);
            const auto hits = probe.Ray(start, direction, 1.e-8);
            if (!hits || hits->empty()) {
                throw std::runtime_error("Missing wall face");
            }
            f = hits->front().face_;
        }
        WallQuery q;
        q.faces_        = faces;
        q.origin_       = point();
        q.x_            = point();
        q.y_            = point();
        q.section_axis_ = point();
        q.front_        = value();
        q.reach_        = value();
        std::vector<glm::dvec2> points(count());
        for (auto& p : points) {
            p = uv();
        }
        std::vector<WallLine> lines(count());
        for (auto& line : lines) {
            line = {uv(), uv()};
        }
        q.points_ = points;
        q.lines_  = lines;
        if (measure) {
            MeasureSelection(id, probe, q, picks);
            continue;
        }
        const auto start  = Clock::now();
        const auto result = probe.ScanWall(q);
        const auto ns =
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        std::cout << id << ' ' << ns << ' ' << probe.ZoneTolerance();
        if (result) {
            std::cout << ' ' << result->thickness_ << ' ' << result->tube_ << ' ' << result->taper_;
            for (std::size_t i = 0; i < points.size(); ++i) {
                std::cout << ' ' << int(result->points_.at(i)) << ' ' << result->exits_.at(i);
            }
            for (const auto& line : result->lines_) {
                std::cout << ' ' << line.size();
                for (const auto& run : line) {
                    std::cout << ' ' << run.from_ << ' ' << int(run.verdict_);
                }
            }
        }
        std::cout << '\n';
    }
}

}

#endif
