/**
 * @file section-trial.h
 * @brief Serializes section, picking and sketch projection witnesses for comparison.
 */

#ifndef TS_TEST_SOLID_SECTION_TRIAL_H
#define TS_TEST_SOLID_SECTION_TRIAL_H

#include <solid/solid.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace XOS::TS::Solid::Trial {

/**
 * @brief Emits the complete editable image including explicit knots and homogeneous weights.
 * @param items Ordered sketch geometry.
 */
inline void WriteImages(std::span<const SketchProjection> items) {
    const auto xy = [](glm::dvec2 v) { std::cout << ' ' << v.x << ' ' << v.y; };
    std::cout << ' ' << items.size();
    for (const auto& item : items) {
        std::cout << ' ' << item.index();
        if (const auto* p = std::get_if<glm::dvec2>(&item)) {
            xy(*p);
        } else if (const auto* line = std::get_if<PlanarLine>(&item)) {
            xy((*line)[0]);
            xy((*line)[1]);
        } else if (const auto* s = std::get_if<ProjectedSpline>(&item)) {
            std::cout << ' ' << s->degree_ << ' ' << s->implicit_ << ' ' << s->points_.size() << ' '
                      << s->knots_.size() << ' ' << s->weights_.size();
            for (double v : s->knots_) {
                std::cout << ' ' << v;
            }
            for (double v : s->weights_) {
                std::cout << ' ' << v;
            }
            for (auto v : s->points_) {
                xy(v);
            }
        } else if (const auto* conic = std::get_if<ProjectedConic>(&item)) {
            xy(conic->start_);
            xy(conic->apex_);
            xy(conic->end_);
            std::cout << ' ' << conic->rho_;
        } else {
            const auto& ellipse = std::get<ProjectedEllipse>(item);
            xy(ellipse.center_);
            xy(ellipse.major_end_);
            std::cout << ' ' << ellipse.minor_;
        }
    }
}

/**
 * @brief Times whole and retraced positive-weight cubic images with known endpoint extrema.
 * @throws std::runtime_error When a reported line fails to enclose its analytic diameter.
 */
inline void MeasureLinearImage() {
    for (const unsigned n : {64u, 512u, 4096u, 16384u}) {
        for (bool retraced : {false, true}) {
            // Three equal interior knots interpolate the turning control exactly.
            const auto              turn  = n / 2;
            auto                    basis = Basis::Uniform(3, n).value();
            std::vector<double>     knots(basis.Knots().begin(), basis.Knots().end()), weights;
            std::vector<glm::dvec2> points;
            if (retraced) {
                knots[turn + 1] = knots[turn + 3] = knots[turn + 2];
            }
            for (unsigned j = 0; j < n; ++j) {
                const auto x =
                    retraced ? (j <= turn ? double(j) / turn : double(n - 1 - j) / (n - 1 - turn))
                             : double(j) / (n - 1);
                points.emplace_back(x, 0.);
                weights.push_back(.5 + double(j % 13) / 8.);
            }
            const auto compute = [&] {
                const auto  value   = LinearImage(points, 3, knots, weights, 1.e-12).value();
                const auto& ends    = std::get<PlanarLine>(value);
                const auto [lo, hi] = std::minmax(ends[0].x, ends[1].x);
                if (!(lo <= 0. && hi >= 1. && hi - lo <= 1. + 3.e-10 && ends[0].y == 0. &&
                      ends[1].y == 0.)) {
                    throw std::runtime_error("lost linear extent");
                }
                return hi - lo;
            };
            double                sum     = compute();
            const auto            repeats = std::max(1u, 8192u / n);
            std::array<double, 5> trials;
            for (auto& ns : trials) {
                const auto start = std::chrono::steady_clock::now();
                for (unsigned j = 0; j < repeats; ++j) {
                    sum += compute();
                }
                ns = std::chrono::duration<double, std::nano>(
                         std::chrono::steady_clock::now() - start)
                         .count() /
                     repeats;
            }
            std::ranges::sort(trials);
            std::cout << n << ' ' << retraced << ' ' << trials[2] << ' ' << sum << '\n';
        }
    }
}

/**
 * @brief Runs the same native control data through every section and projection entry point.
 * @param timing Measure operations on validated inputs instead of emitting witnesses.
 */
inline void SectionTrial(bool timing) {
    using Point       = glm::dvec3;
    using UV          = glm::dvec2;
    const auto scalar = [](auto x) { std::cout << ' ' << x; };
    const auto xy     = [&](UV p) {
        scalar(p.x);
        scalar(p.y);
    };
    const auto xyz = [&](Point p) {
        scalar(p.x);
        scalar(p.y);
        scalar(p.z);
    };
    const auto hits = [&](const auto& points) {
        scalar(points.size());
        for (auto p : points) {
            xy(p);
        }
    };
    const PlaneForm source{};
    const auto arc = Curve::Arc({0., 0., 0.}, {2., 0., 0.}, {0., 0., 1.}, std::acos(0.)).value();
    const auto net = [](unsigned n) {
        const std::vector<glm::dvec4> poles(n, {0., 0., 0., 1.});
        return Curve::Create(*Basis::Uniform(1, n), poles).value();
    };
    const auto small = net(4096), big = net(4097);
    unsigned   id;
    while (std::cin >> id) {
        unsigned n, d;
        double   lo, hi, x, y, cosine, sine, angle, step, w;
        UV       q;
        std::cin >> n >> d >> lo >> hi >> x >> y >> cosine >> sine >> angle >> step >> w >> q.x >>
            q.y;
        if (!std::cin || n < 4 || n > 16384 || d > 9 || !d || d >= n) {
            throw std::runtime_error("invalid section input");
        }
        std::vector<double> knots(n + d + 1), weights(n);
        for (auto& v : knots) {
            std::cin >> v;
        }
        for (auto& v : weights) {
            std::cin >> v;
        }
        std::vector<glm::dvec4> controls;
        std::vector<UV>         p;
        for (double weight : weights) {
            Point v;
            if (!(std::cin >> v.x >> v.y >> v.z)) {
                throw std::runtime_error("missing pole");
            }
            controls.emplace_back(v * weight, weight);
            p.emplace_back(v);
        }
        const auto      curve = Curve::Create(Basis::Create(d, knots).value(), controls).value();
        const PlaneForm target{
            { x,      y,   1.},
            {1.,     0.,   0.},
            {0., cosine, sine}
        };
        const UV   range(lo, hi);
        const auto ray = id % 7 == 0 ? Point(0.) : Point(0., 0., 1.);
        const auto explicitKnots =
            id % 3 == 1 ? std::span<const double>(knots) : std::span<const double>{};
        if (timing) {
            double     sum     = 0.;
            const auto measure = [&](const auto& operation) {
                const auto start = std::chrono::steady_clock::now();
                for (unsigned i = 0; i < 16; ++i) {
                    sum += operation();
                }
                const auto elapsed = std::chrono::steady_clock::now() - start;
                scalar(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
            };
            std::cout << id;
            measure([&] {
                const auto r = SectionByPlane(curve, source, range).value();
                return r.in_plane_ ? 1. : double(r.points_.size() + r.parts_.size());
            });
            measure([&] {
                return ClosestToRay(curve, Point(q, x), ray, 1.e-7).value().curve_.distance_;
            });
            measure([&] {
                return BSplineClosest(p, d, q, id % 3 == 0, explicitKnots).value().signed_distance_;
            });
            scalar(sum);
            std::cout << '\n';
            continue;
        }
        const auto emit = [&](unsigned op, const auto& result, const auto& write) {
            std::cout << id << ' ' << op;
            if (result) {
                write(*result);
            }
            std::cout << '\n';
        };
        emit(0, SectionByPlane(curve, source, range), [&](const PlaneSection& result) {
            scalar(result.in_plane_);
            if (result.in_plane_) {
                return;
            }
            hits(result.points_);
            scalar(result.parts_.size());
            for (const auto& part : result.parts_) {
                xy(part.range_);
                xyz(part.ends_[0]);
                xyz(part.ends_[1]);
            }
        });
        emit(1, PlaneCrossings(curve, source, range), hits);
        const auto                         line = Curve::Line(Point(q, -1.), Point(q, 1.)).value();
        const std::array<CurveInterval, 3> pieces{
            {{curve, range}, {line, {0., 1.}}, {line, {0., 1.}}}
        };
        emit(2, PiecePlaneCrossings(pieces, source), hits);
        emit(3, ClosestToRay(curve, Point(q, x), ray, 1.e-7), [&](const CurveRayPoint& hit) {
            scalar(hit.curve_.parameter_);
            xyz(hit.curve_.point_);
            xyz(hit.on_ray_);
            scalar(hit.curve_.distance_);
        });
        const auto mapped = ProjectPoints(source, target, p);
        emit(4, LinearImage(mapped, d, knots, weights, 1.e-11), [&](const LinearExtent& value) {
            scalar(value.index());
            if (const auto* ends = std::get_if<PlanarLine>(&value)) {
                xy((*ends)[0]);
                xy((*ends)[1]);
            }
        });
        const PlanarCubic cubic{p[0], p[1], p[2], p[3]};
        emit(5, std::optional(ControlBoxDistanceSquared(cubic, q)), scalar);
        auto moved = p;
        for (auto& v : moved) {
            v += UV(step, -step);
        }
        emit(6, OrderedNearbyPoints(p, moved, 1.e-4, id % 9 == 0 ? n - 1 : n * n), scalar);
        emit(
            7,
            BSplineClosest(
                p,
                d,
                q,
                id % 3 == 0,
                id % 3 == 1 ? std::span<const double>(knots) : std::span<const double>{}),
            [&](const PlanarClosest& v) {
                scalar(v.signed_distance_);
                xy(v.normal_);
                scalar(v.degree_);
                scalar(v.analytic_gradient_);
                for (unsigned i = 0; i <= d; ++i) {
                    scalar(v.indices_[i]);
                }
                for (unsigned i = 0; i <= d; ++i) {
                    scalar(v.basis_[i]);
                }
            });
        emit(8, ConicEllipseArc(p[0], p[1], p[2], w), [&](const EllipseArc& v) {
            xy(v.center_);
            xy(v.major_);
            scalar(v.ratio_);
            scalar(v.start_);
            scalar(v.end_);
        });
        emit(9, EllipseInterval(arc, {std::abs(step), 1. - std::abs(step)}, source, {2., 2.}), xy);
        emit(10, std::optional(ZoneTolerance()), scalar);
        emit(11, std::optional(IsBigNet(id % 2 == 0 ? small : big)), scalar);
        const auto relation = RelatePlanes(source, target);
        std::cout << id << " 12";
        scalar(relation.parallel_);
        scalar(relation.edge_on_);
        scalar(relation.flip_);
        std::cout << '\n' << id << " 13";
        hits(mapped);
        std::cout << '\n';
        const bool   collapse = id % 5 != 0;
        const double bound    = id % 31 == 0 ? .0001 : 1.e9;
        emit(
            14,
            ProjectControl(source, target, p, d, knots, weights, collapse, bound),
            [](const SketchProjection& image) { WriteImages(std::span(&image, 1)); });
        emit(
            15, ProjectBeziers(source, target, std::span(&cubic, 1), collapse, bound), WriteImages);
        emit(16, ProjectFit(source, target, p, false, 6, collapse, bound), WriteImages);
        const CircularArc segment{q, 2., 0., angle};
        emit(17, ProjectArcs(source, target, std::span(&segment, 1)), WriteImages);
        const auto other          = Curve::Line({q.x, -4., 0.}, {q.x, 4., 0.}).value();
        const auto along          = id % 4 != 1 ? std::optional(Point(0., 0., 1.)) : std::nullopt;
        const auto writeCrossings = [&](const auto& results) {
            scalar(results.size());
            for (const auto& hit : results) {
                xy(hit.parameters_);
                xyz(hit.on_a_);
                xyz(hit.on_b_);
            }
        };
        emit(18, Crossings(curve, other, along, 1.e-7), writeCrossings);
        const std::array<glm::dvec4, 2> poles{
            {{q.x, -4., 0., 1.}, {q.x, 4., 0., 1.}}
        };
        const auto spline = Curve::Create(*Basis::Uniform(1), poles).value();
        emit(19, Crossings(curve, spline, along, 1.e-7), writeCrossings);
    }
}
}

#endif
