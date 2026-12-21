/**
 * @file affine-trial.h
 * @brief Replays affine, banded system and profile cases.
 */

#ifndef TS_TEST_SOLID_AFFINE_TRIAL_H
#define TS_TEST_SOLID_AFFINE_TRIAL_H

#include <solid/solid.h>

#include <deque>

#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace XOS::TS::Solid::Trial {

/**
 * @brief Compares affine and profile operations using the same numeric stream as the reference.
 * @param timing Repeat nontrivial queries sixteen times and record aggregate nanoseconds.
 */
inline void AffineTrial(bool timing) {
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

        if (kind != 2) {
            write(0);
            write(0);
        }
        if (kind == 0) {
            const auto   x = point(), y = point(), z = point();
            const double u = number(), v = number(), tol = number();
            const auto   vector = [&](const auto& p) {
                if (p) {
                    world(*p);
                } else {
                    write('x');
                }
            };
            world(CanonicalAxisDirection(x));
            vector(UnitAxisDirection(x, tol));
            vector(SameSense(x, y));
            value(SignedUnitAngle(z, x, y));
            for (auto basis : {OrthonormalAxes(x, y), AxisSquaredAxes(x, y, tol)}) {
                if (basis) {
                    world((*basis)[0]);
                    world((*basis)[1]);
                } else {
                    write('x');
                }
            }
            for (auto r : {TurnBetween(x, y), ComposeTurn({x, u}, {y, v})}) {
                if (r) {
                    world(r->axis_);
                    write(r->angle_);
                } else {
                    write('x');
                }
            }
        } else if (kind == 1) {
            const auto matrix = [&]() {
                glm::dmat4 m;
                for (int i = 0; i < 4; ++i) {
                    for (int j = 0; j < 4; ++j) {
                        m[i][j] = number();
                    }
                }
                return m;
            };
            const auto m = matrix(), n = matrix();
            const auto low = point(), high = point(), p = point(), d = point(), z = point();
            for (const auto& r : {Scaling(p, number()), Inverse(m), InverseUnchecked(m)}) {
                if (!r) {
                    write('x');
                    continue;
                }
                for (int i = 0; i < 4; ++i) {
                    for (int j = 0; j < 4; ++j) {
                        write((*r)[i][j]);
                    }
                }
            }
            write(IsRigid(m, 1.e-9, 1.e-12));
            if (auto change = ProjectionMotion(
                    m,
                    n,
                    PlaneForm{
                        p, {1., 0., 0.},
                         {0., 1., 0.}
            })) {
                for (int i = 0; i < 2; ++i) {
                    for (int j = 0; j < 2; ++j) {
                        write(change->linear_[j][i]);
                    }
                }
                pair(change->shift_);
            } else {
                write('x');
            }
            for (auto l : {LineInFrame(m, {p, d}), PlacedAxis(m, n, {p, d})}) {
                if (l) {
                    world(l->origin_);
                    world(l->direction_);
                } else {
                    write('x');
                }
            }
            if (auto delta = PivotDisplacement(m, p)) {
                world(*delta);
            } else {
                write('x');
            }
            pair(SpanAlong(low, high, p, d));
            value(ExtentAlong(low, high, m, d));
            value(AlongOwnAxes(m, d));
            value(SquarePlaneOffset(m, p, z, d));
        } else if (kind == 2) {
            const auto size = count(), band = count();
            if (band > 256) {
                throw std::runtime_error("invalid bandwidth");
            }
            const auto          threshold = number();
            std::vector<double> rows(size * (2 * band + 1)), right(size);
            for (auto& x : rows) {
                x = number();
            }
            for (auto& x : right) {
                x = number();
            }
            const auto [solution, elapsed] =
                measured([&]() { return SolveBanded(size, band, rows, right, threshold); });
            const auto factor = BandedFactor::Create(size, band, rows, threshold);
            const auto [repeat, reuse] =
                measured([&]() { return factor ? factor->Solve(right) : std::nullopt; });
            if (bool(solution) != bool(repeat) ||
                (solution &&
                 (solution->size() != repeat->size() ||
                  std::memcmp(
                      solution->data(), repeat->data(), solution->size() * sizeof(double)) != 0))) {
                throw std::runtime_error("inconsistent band solve");
            }
            write(elapsed);
            write(reuse);
            if (solution) {
                for (auto x : *solution) {
                    write(x);
                }
            } else {
                write('x');
            }
        } else if (kind == 3) {
            const auto   p = uv(), q = uv(), u = uv(), v = uv(), c = uv();
            const double r = number(), s = number(), tol = number();
            const auto   samples = chain();
            pair(ChordCoordinates(c, p.x, q.x));
            value(CounterclockwiseSweep(c, p, q));
            write(SameCircle({p, r}, {u, s}, tol));
            pair(NoteBeside({p, r}, tol));
            const auto cuts = PointsAlongSegment({p, q}, samples, tol);
            write(cuts.size());
            for (double cut : cuts) {
                write(cut);
            }
            if (const auto split = OpposedSegmentSplits({p, q}, {u, v}, cuts, tol)) {
                for (auto foot : split->feet_) {
                    pair(foot);
                }
                for (auto t : split->cuts_) {
                    value(t);
                }
            } else {
                write('x');
                write('x');
                write('x');
            }
        } else if (kind == 4) {
            const auto                  p = uv(), d = uv();
            const double                t = number(), eps = number();
            std::deque<std::vector<UV>> nets;
            const auto                  loop = [&]() {
                std::vector<SketchSegment> segments(count());
                if (segments.empty()) {
                    throw std::runtime_error("empty affine test loop");
                }
                for (auto& s : segments) {
                    switch (count()) {
                    case 0: s = PlanarLine{uv(), uv()}; break;
                    case 1: s = CircularArc{uv(), number(), number(), number()}; break;
                    case 2: s = PlanarCubic{uv(), uv(), uv(), uv()}; break;
                    case 3: s = ConicSegment{uv(), uv(), uv(), number()}; break;
                    case 4: {
                        auto& points = nets.emplace_back(count() + 1);
                        for (auto& entry : points) {
                            entry = uv();
                        }
                        s = std::span<const UV>(points);
                        break;
                    }
                    default: throw std::runtime_error("invalid affine test segment");
                    }
                }
                return segments;
            };
            const auto  a = loop(), b = loop();
            const auto& x = a.front();
            const auto& y = b.front();
            pair(SegmentPoint(x, t));
            write(CubicContains(x, y));
            if (const auto area = LoopSignedArea(a)) {
                write(area->value_);
                write(area->bound_);
            } else {
                write('x');
            }
            value(LoopCrossesItself(a, eps));
            circle(LoopCircle(a));
            pair(RegionExtentAlong(a, d, eps));
            value(LoopHolds(a, p));
            value(SegmentDistance(x, p));
            const auto hits = SegmentCrossings(x, y);
            write(hits.count_);
            for (std::size_t i = 0; i < hits.count_; ++i) {
                pair(hits.points_[i]);
            }
            value(LoopDistance(a, b, eps));
            if (const auto relation = LoopPlacement(a, b, eps)) {
                write(static_cast<unsigned>(*relation));
            } else {
                write('x');
            }
        } else {
            throw std::runtime_error("invalid affine query");
        }
        std::cout << '\n';
    }
}

}

#endif
