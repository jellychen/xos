/**
 * @file sketch-trial.h
 * @brief Replays planar construction, section and footprint cases.
 */

#ifndef TS_TEST_SOLID_SKETCH_TRIAL_H
#define TS_TEST_SOLID_SKETCH_TRIAL_H

#include <solid/sketch/arc.h>
#include <solid/sketch/footprint.h>
#include <solid/sketch/frame.h>
#include <solid/sketch/section.h>

#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace XOS::TS::Solid::Trial {

/**
 * @brief Compares all planar operations using the same numeric stream as the reference.
 * @param timing Repeat nontrivial queries sixteen times and record aggregate nanoseconds.
 */
inline void SketchTrial(bool timing) {
    using UV          = glm::dvec2;
    using XYZ         = glm::dvec3;
    const auto number = []() {
        double v;
        if (!(std::cin >> v) || !std::isfinite(v)) {
            throw std::runtime_error("invalid sketch value");
        }
        return v;
    };
    const auto count = []() {
        unsigned n;
        if (!(std::cin >> n) || n > 65536) {
            throw std::runtime_error("invalid sketch count");
        }
        return n;
    };
    const auto uv    = [&]() { return UV{number(), number()}; };
    const auto point = [&]() { return XYZ{number(), number(), number()}; };
    const auto plane = [&]() { return PlaneForm{point(), point(), point()}; };
    const auto chain = [&]() {
        std::vector<UV> points(count());
        for (auto& p : points) {
            p = uv();
        }
        return points;
    };
    const auto write = [](auto v) { std::cout << ' ' << v; };
    const auto value = [&](const auto& v) {
        if (v) {
            write(*v);
        } else {
            write('x');
        }
    };
    const auto pair = [&](const std::optional<UV>& p) {
        if (p) {
            write(p->x);
            write(p->y);
        } else {
            write('x');
        }
    };
    const auto world = [&](XYZ p) {
        write(p.x);
        write(p.y);
        write(p.z);
    };
    const auto circle = [&](const auto& c) {
        if (c) {
            pair(c->center_);
            write(c->radius_);
        } else {
            write('x');
        }
    };
    /*
     * Timed queries are external calls without link-time optimization. Report
     * the last result so it is checked against the reference after timing.
     */
    const auto measured = [&](const auto& query) {
        if (!timing) {
            return std::pair{query(), 0LL};
        }
        const auto start  = std::chrono::steady_clock::now();
        auto       result = query();
        for (unsigned i = 1; i < 16; ++i) {
            result = query();
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        return std::pair{
            result,
            static_cast<long long>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count())};
    };

    std::size_t id;
    while (std::cin >> id) {
        const auto kind = count();
        std::cout << id;
        if (kind == 0) {
            const auto   a = uv(), b = uv(), through = uv(), pick = uv(), dir = uv(), center = uv();
            const double radius = number(), other = number(), sweep = number(), tol = number();
            const auto   mode = count();
            write(0);
            pair(UnitBetween(a, b));
            pair(LeftNormalBetween(a, b));
            circle(TangentArcCenter(a, b, dir));
            pair(BisectorCenter(a, b, pick));
            write(IsSquareToRadius(center, a, dir));
            write(OnLine(pick, a, dir, tol));
            pair(Circumcenter(a, b, through));
            const auto arc = ThreePointCircle(a, b, through);
            circle(arc);
            if (arc) {
                write(std::abs(arc->sweep_));
            }
            pair(ArcThirdPoint(
                a,
                b,
                pick,
                mode & 1 ? std::optional(radius) : std::nullopt,
                mode & 2 ? std::optional(sweep) : std::nullopt));
            write(SketchDistance(a, b));
            value(LeftSideAlongLine({a, b}, {through, pick}, tol));
            value(LeftSideInsideCircle({center, radius, 0., sweep}, {through, other}, tol));
            pair(ShorterPieceMiddle({center, radius}, b, pick));
            value(JointTurn(b - a, dir));
        } else if (kind == 1) {
            const auto   a = plane(), b = plane();
            const UV     c = uv(), p = uv();
            const double radius = number(), start = number();
            write(0);
            for (auto q : CirclePoints(a, radius, start)) {
                world(q);
            }
            for (auto q : ArcCirclePoints(c, p, a)) {
                world(q);
            }
            write(SamePlane(a, b));
            world(PlaneNormal(a));
            world(PlanePoint(a, p));
        } else if (kind == 2) {
            const auto                     n = count();
            std::vector<SketchSegment>     segments;
            std::vector<std::array<UV, 5>> controls;
            segments.reserve(n);
            controls.reserve(n);
            for (unsigned j = 0; j < n; ++j) {
                switch (count()) {
                case 0: segments.emplace_back(PlanarLine{uv(), uv()}); break;
                case 1:
                    segments.emplace_back(CircularArc{uv(), number(), number(), number()});
                    break;
                case 2: segments.emplace_back(PlanarCubic{uv(), uv(), uv(), uv()}); break;
                case 3: segments.emplace_back(ConicSegment{uv(), uv(), uv(), number()}); break;
                case 4:
                    controls.push_back({uv(), uv(), uv(), uv(), uv()});
                    segments.emplace_back(std::span<const UV>(controls.back()));
                    break;
                default: throw std::runtime_error("unknown sketch piece");
                }
            }
            write(0);
            for (bool flag : InsideCornerArcs(segments)) {
                write(flag);
            }
            write(IsOpenSection(segments));
        } else if (kind == 3) {
            const auto   end = point(), dir = point();
            const double limit = number();
            const auto   box   = [&]() { return SectionBox{point(), point(), point(), point()}; };
            const auto   rect  = box();
            std::vector<SectionBox> sections(count());
            for (auto& section : sections) {
                section = box();
            }
            std::vector<RoundBar> rounds(count());
            for (auto& bar : rounds) {
                bar = {point(), point(), number()};
            }
            const auto result =
                measured([&]() { return ReachThroughRounds(end, dir, sections, rounds, limit); });
            write(result.second);
            value(ReachThroughBox(end, dir, sections, rect));
            value(result.first);
        } else if (kind == 4) {
            const double                         margin = number();
            const auto                           path   = chain();
            std::vector<std::vector<UV>>         points;
            std::vector<std::vector<SketchLoop>> loops(count());
            std::vector<SketchRegion>            regions;
            for (auto& region : loops) {
                region.resize(count());
                for (auto& loop : region) {
                    points.push_back(chain());
                    loop = points.back();
                }
                regions.push_back(region);
            }
            const auto result = measured([&]() { return PathRunsInside(path, regions, margin); });
            write(result.second);
            write(result.first);
        } else if (kind == 5) {
            const auto              tol = number();
            std::vector<PlanarLine> lines(count());
            for (auto& line : lines) {
                line = {uv(), uv()};
            }
            const auto result = measured([&]() { return LinesOnCircle(lines, tol); });
            write(result.second);
            circle(result.first);
        } else {
            throw std::runtime_error("unknown sketch trial");
        }
        std::cout << '\n';
    }
}
}
#endif
