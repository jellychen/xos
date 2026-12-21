/**
 * @file joint-trial.h
 * @brief Exercises spline editing and tolerance queries with native weighted inputs.
 */

#ifndef TS_TEST_SOLID_JOINT_TRIAL_H
#define TS_TEST_SOLID_JOINT_TRIAL_H

#include <solid/solid.h>

#include <chrono>
#include <iostream>
#include <stdexcept>

namespace XOS::TS::Solid::Trial {

/**
 * @brief Emits all knots and homogeneous controls in native order.
 * @param c Spatial curve being checked.
 */
inline void WriteSpline(const Curve& c) {
    std::cout << ' ' << c.Controls().size() << ' ' << c.Space().Knots().size();
    for (const auto k : c.Space().Knots()) {
        std::cout << ' ' << k;
    }
    for (auto h : c.Controls()) {
        std::cout << ' ' << h.x << ' ' << h.y << ' ' << h.z << ' ' << h.w;
    }
}

/**
 * @brief Reads the same data as the reference and checks complete spline representations.
 * @param timing Time only the queries on validated inputs.
 * @throws std::runtime_error On malformed trial input.
 */
inline void JointTrial(bool timing) {
    using Point = glm::dvec3;
    using UV    = glm::dvec2;
    unsigned id;
    while (std::cin >> id) {
        unsigned d, n, degree, mask;
        double   tol, budget;
        if (!(std::cin >> d >> n >> degree >> tol >> budget >> mask) || !d || d > 16 || n <= d ||
            n > 16384) {
            throw std::runtime_error("invalid spline case");
        }
        std::vector<double> knots(n + d + 1);
        for (auto& t : knots) {
            std::cin >> t;
        }
        std::vector<glm::dvec4> poles(n), weighted(n);
        std::vector<UV>         points(n);
        for (unsigned i = 0; i < n; ++i) {
            Point  p;
            double w;
            if (!(std::cin >> p.x >> p.y >> p.z >> w)) {
                throw std::runtime_error("missing control");
            }
            poles[i]    = {p, 1.};
            weighted[i] = {p * w, w};
            points[i]   = UV(p);
        }
        std::array<SpatialCubic, 3> cubics;
        std::vector<BezierPolygon>  polygons(3, BezierPolygon(4)), loose(6, BezierPolygon(4));
        for (unsigned i = 0; i < 3; ++i) {
            for (unsigned j = 0; j < 4; ++j) {
                auto& p = cubics[i][j];
                if (!(std::cin >> p.x >> p.y >> p.z)) {
                    throw std::runtime_error("missing cubic");
                }
                polygons[i][j] = UV(p);
            }
        }
        for (auto& polygon : loose) {
            for (auto& p : polygon) {
                if (!(std::cin >> p.x >> p.y)) {
                    throw std::runtime_error("missing chain");
                }
            }
        }
        const auto basis    = Basis::Create(d, knots).value();
        const auto spatial  = Curve::Create(basis, poles).value();
        const auto rational = Curve::Create(basis, weighted).value();
        const auto planar   = UVSpline::Create(knots, points).value();
        const auto uniform  = Basis::Uniform(3).value();
        const auto segment  = [&](const auto& cubic) {
            std::array<glm::dvec4, 4> p;
            for (unsigned i = 0; i < p.size(); ++i) {
                p[i] = {cubic[i], 1.};
            }
            return Curve::Create(uniform, p).value();
        };
        const auto first = segment(cubics[0]), second = segment(cubics[1]);
        const auto companion = UVSpline::Create(uniform.Knots(), polygons[0]).value();
        const std::array<std::pair<std::size_t, Point>, 2> near{
            {{0, cubics[0][0]}, {2, cubics[1][3] + Point(0., .013, 0.)}}
        };
        const auto fit = [&] {
            const auto start =
                (mask & 1) ? std::optional(Point(poles[1] - poles[0])) : std::nullopt;
            const auto end =
                (mask & 2) ? std::optional(Point(poles[n - 1] - poles[n - 2])) : std::nullopt;
            return RebuildWithin(spatial, degree, budget, start, end);
        };
        if (timing) {
            double     sum     = 0.;
            const auto measure = [&](const auto& query) {
                const auto start = std::chrono::steady_clock::now();
                for (unsigned i = 0; i < 8; ++i) {
                    sum += query();
                }
                const auto elapsed = std::chrono::steady_clock::now() - start;
                std::cout << ' '
                          << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
            };
            std::cout << id;
            measure([&] { return SplineDistanceBound(planar, companion).value(); });
            measure([&] { return FitSplineBounds(cubics, near).value().bulge_; });
            measure([&] { return fit().value().bound_; });
            measure([&] {
                return double(WithoutSmoothJoints(spatial, tol).value().curve_.Controls().size());
            });
            std::cout << ' ' << sum << '\n';
            continue;
        }
        const auto emit = [&](unsigned op, const auto& value, const auto& write) {
            std::cout << id << ' ' << op;
            if (value) {
                write(*value);
            }
            std::cout << '\n';
        };
        const auto scalar  = [](auto x) { std::cout << ' ' << x; };
        const auto changed = [](const CurveChange& c) { WriteSpline(c.curve_); };
        emit(0, CurveDistance(spatial, first), scalar);
        emit(1, SplineDistanceBound(planar, companion), scalar);
        emit(2, WithoutSmoothJoints(spatial, tol), changed);
        emit(3, WithoutSmoothJoints(rational, tol), changed);
        emit(4, DegreeReduced(planar), [&](const UVSpline& s) {
            scalar(s.Controls().size());
            scalar(s.Space().Knots().size());
            for (double t : s.Space().Knots()) {
                scalar(t);
            }
            for (auto p : s.Controls()) {
                scalar(p.x);
                scalar(p.y);
            }
        });
        emit(5, ElevateDegree(spatial, d + 1), WriteSpline);
        emit(6, JoinCurves(first, second, tol), WriteSpline);
        emit(7, FitSplineBounds(cubics, near), [&](const FitBounds& s) {
            scalar(s.deviation_);
            scalar(s.bulge_);
        });
        const auto chains = JoinBezierChains(loose, tol);
        std::cout << id << " 8";
        scalar(chains.size());
        for (const auto& chain : chains) {
            scalar(chain.pieces_.size());
            for (auto [i, back] : chain.pieces_) {
                scalar(i);
                scalar(back);
            }
        }
        std::cout << '\n';
        emit(9, fit(), [&](const CurveChange& result) {
            changed(result);
            scalar(result.bound_);
        });
        emit(10, JoinCurves(rational, first, tol), WriteSpline);
        emit(11, JoinBezierPieces(polygons, tol), changed);
    }
}
}

#endif
