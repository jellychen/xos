/**
 * @file query-trial.h
 * @brief Replays the same body queries as the pinned SolidCore reference.
 */

#ifndef TS_TEST_SOLID_QUERY_TRIAL_H
#define TS_TEST_SOLID_QUERY_TRIAL_H

#include <solid/solid.h>

#include <array>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Trial {

/**
 * @brief Builds the cross-kernel fixtures in a common world frame.
 * @param kind Box, cylinder, truncated cone or notched prism with a through hole.
 * @param x Width or lower radius.
 * @param y Depth or upper radius.
 * @param z Height.
 * @return Closed analytic body.
 */
inline Body QueryShape(unsigned kind, double x, double y, double z) {
    if (!kind) {
        return Box({x, y, z});
    }
    if (kind == 1) {
        return Cylinder(x, z);
    }
    if (kind == 2) {
        return Frustum(x, y, z);
    }
    Region region;
    region.outer_ = {
        {    0.,     0.},
        {     x,     0.},
        {     x, .5 * y},
        {.6 * x, .5 * y},
        {.6 * x,      y},
        {    0.,      y}
    };
    region.holes_ = {
        {{.1 * x, .1 * y}, {.1 * x, .4 * y}, {.4 * x, .4 * y}, {.4 * x, .1 * y}}
    };
    return Extrude(region, z);
}

/**
 * @brief Checks complete and partial results, serializing only physical measurements.
 * @param timing Repeat the prepared ray query 64 times and output elapsed nanoseconds.
 * @throws std::runtime_error On invalid inputs or inconsistent query results.
 */
inline void QueryTrial(bool timing) {
    using Clock           = std::chrono::steady_clock;
    using P               = glm::dvec3;
    constexpr double tol  = 1.e-7;
    const auto       read = []() {
        double value;
        if (!(std::cin >> value) || !std::isfinite(value)) {
            throw std::runtime_error("Invalid query field");
        }
        return value;
    };
    const auto point  = [&]() { return P{read(), read(), read()}; };
    const auto write  = [](auto x) { std::cout << ' ' << x; };
    const auto triple = [&](P value) {
        write(value.x);
        write(value.y);
        write(value.z);
    };
    std::cout << std::setprecision(17);
    std::size_t id;
    unsigned    kind;
    while (std::cin >> id >> kind) {
        const auto   dims = point(), o = point(), d = point();
        const double reach = read();
        const auto   p     = point();
        const double r     = read();
        const auto   t     = point();
        const auto   body  = QueryShape(kind, dims.x, dims.y, dims.z);
        if (!body || !body.Shell().IsClosedManifold()) {
            throw std::runtime_error("Invalid query fixture");
        }
        const auto      start = Clock::now();
        const BodyQuery q(body);
        const auto      ready = Clock::now();
        auto            hits  = q.Ray(o, d, tol, reach);
        if (timing) {
            for (int j = 1; j < 64; ++j) {
                hits = q.Ray(o, d, tol, reach);
            }
        }
        const auto end = Clock::now();
        std::cout << id;
        write(
            timing ? std::chrono::duration_cast<std::chrono::nanoseconds>(ready - start).count()
                   : 0);
        write(
            timing ? std::chrono::duration_cast<std::chrono::nanoseconds>(end - ready).count() : 0);
        const auto known = q.RayKnown(o, d, tol, reach).value();
        if (!hits || known.second || hits->size() != known.first.size()) {
            throw std::runtime_error("Incomplete ray");
        }
        write(0);
        write(hits->size());
        for (const auto& h : *hits) {
            write(h.distance_);
            triple(h.point_);
        }
        const auto [best, unknown] = q.ClosestInBallKnown(p, r, tol).value();
        write(unknown.size());
        write(best ? best->distance_ : -1.);
        triple(best ? best->point_ : P{});
        const auto faces = q.FacesAt(t, tol).value();
        write(faces.size());
        const auto f  = faces.at(0).second;
        const auto uv = q.FaceUV(f, t, tol).value();
        triple(q.FaceSurface(f).Point(uv.x, uv.y).value());
        triple(q.FaceNormal(f, uv).value());
        write(q.Contains(f, t, tol).value());
        const std::array samples{
            std::pair{t, P{0., 1., 0.}}
        };
        write(q.FacesAgainst({1., 0., 0.}, samples, tol).value().size());
        const auto material = q.MaterialAt(p, tol);
        write(material ? int(*material) : -1);
        write(q.Contains(f, t, tol).value());
        triple(q.OutwardNormal(f, t, tol).value());
        write(hits->size());
        for (const auto& h : *hits) {
            write(h.distance_);
        }
        if (kind == 0 || kind == 3) {
            const auto sharp = q.SharpConvexEdges(.6, tol);
            write(sharp.size());
            write(q.PointNearEdges(sharp, p, r));
            for (std::size_t e = 0; e < body.Shell().edges_.size(); ++e) {
                const auto range         = q.EdgeInterval(e).value();
                const auto [center, dir] = q.EdgeAt(e, .5 * (range.x + range.y)).value();
                if (glm::distance(center, P{.5 * dims.x, 0., 0.}) >= tol) {
                    continue;
                }
                triple(center);
                write(glm::length(dir) * (range.y - range.x));
                const auto pair = body.EdgeFaces(e).value();
                write(pair.x != pair.y ? 2 : 1);
                const auto edge = q.EdgePoints(e, 1.e-3).value();
                write(edge.size());
                write(glm::distance(edge.front().second, edge.back().second));
                write(q.EdgeDistance(e, p).value());
                break;
            }
        }
        const auto [a, b] = q.UVBounds(f).value();
        const auto u      = a.x + .25 * (a.y - a.x);
        const auto mid    = q.Sample(f, {u, .5 * (b.x + b.y)}).value();
        const auto spans  = q.VSpans(f, u).value();
        double     width  = 0.;
        for (const auto span : spans) {
            width +=
                glm::distance(q.Sample(f, {u, span.x})->point_, q.Sample(f, {u, span.y})->point_);
        }
        const auto boundary = q.BoundarySamples(f, 5).value();
        bool       all      = !boundary.empty();
        for (const auto coord : boundary) {
            const auto sample = q.Sample(f, coord);
            all               = all && sample && std::abs(sample->point_.z - dims.z) < tol;
        }
        write((a.y - a.x) * (b.y - b.x) * mid.jacobian_);
        write(mid.normal_.z);
        write(mid.point_.z);
        write(spans.size());
        write(width / glm::distance(q.Sample(f, {u, b.x})->point_, q.Sample(f, {u, b.y})->point_));
        write(all);
        std::cout << '\n';
    }
}

}

#endif
