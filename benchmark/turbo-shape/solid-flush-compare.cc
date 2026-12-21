/**
 * @file solid-flush-compare.cc
 * @brief Exercises open-face overlap and planar area moments on closed solids.
 */

#include <solid/solid.h>
#include <solid/query/box-trim.h>
#include <solid/query/contact-face.h>
#include <solid/query/round-trim.h>

#include <chrono>
#include <glm/geometric.hpp>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Reads one box, cylinder, frustum, notched plate or rectangular frame.
 * @return Closed native body.
 */
Body Read() {
    unsigned  kind;
    PlaneForm frame;
    auto&     p = frame.origin_;
    double    x, y, h;
    if (!(std::cin >> kind >> p.x >> p.y >> p.z >> x >> y >> h)) {
        throw std::runtime_error("bad fixture");
    }
    if (kind == 5 || kind == 6) {
        auto& u = frame.du_;
        auto& v = frame.dv_;
        if (!(std::cin >> u.x >> u.y >> u.z >> v.x >> v.y >> v.z)) {
            throw std::runtime_error("missing cap frame");
        }
        kind -= 4;
    }
    if (kind == 0) {
        return Box({x, y, h}, p);
    }
    if (kind == 1) {
        return Cylinder(x, h, frame);
    }
    if (kind == 2) {
        return Frustum(x, y, h, frame);
    }
    Region r;
    r.frame_ = frame;
    if (kind == 3) {
        r.outer_ = {
            {    0.,     0.},
            {     x,     0.},
            {     x, .4 * y},
            {.4 * x, .4 * y},
            {.4 * x,      y},
            {    0.,      y}
        };
    } else {
        r.outer_ = {
            {0., 0.},
            { x, 0.},
            { x,  y},
            {0.,  y}
        };
        r.holes_ = {
            {{.2 * x, .2 * y}, {.2 * x, .8 * y}, {.8 * x, .8 * y}, {.8 * x, .2 * y}}
        };
    }
    return Extrude(r, h);
}

/**
 * @brief Emits oriented normals with area and centroid for every planar face.
 * @return True when every input is closed and all its expected planes integrate.
 */
bool Planes() {
    while (std::cin >> std::ws && !std::cin.eof()) {
        const auto body = Read();
        if (!body || !body.Shell().IsClosedManifold()) {
            return false;
        }
        const BodyQuery query(body);
        for (std::size_t f = 0; f < body.Shell().faces_.size(); ++f) {
            const auto plane = query.FacePlane(f);
            if (!plane) {
                continue;
            }
            const auto value = query.PlanarFaceProperties(f);
            if (!value) {
                return false;
            }
            const auto  normal = glm::cross(plane->du_, plane->dv_);
            const auto& p      = value->second;
            std::cout << normal.x << ' ' << normal.y << ' ' << normal.z << ' ' << value->first
                      << ' ' << p.x << ' ' << p.y << ' ' << p.z << '\n';
        }
    }
    return std::cin.eof() && std::cout.flush();
}

/**
 * @brief Replays exported source trims without building or fitting a solid.
 * @return True for complete input and successful integration.
 */
bool Replay() {
    PlanarChart chart;
    const auto  read = [](auto& p) { std::cin >> p.x >> p.y >> p.z; };
    while (std::cin >> std::ws && !std::cin.eof()) {
        read(chart.frame_.origin_);
        read(chart.frame_.du_);
        read(chart.frame_.dv_);
        std::cin >> chart.scale_.x >> chart.scale_.y;
        read(chart.low_);
        read(chart.high_);
        unsigned count;
        if (!(std::cin >> chart.minimum_v_ >> count) || count > 1024) {
            return false;
        }
        std::vector<UVSpline> trims;
        trims.reserve(count);
        for (unsigned i = 0; i < count; ++i) {
            unsigned degree, n;
            bool     rational;
            if (!(std::cin >> degree >> n >> rational) || degree > 16 || n > 4096) {
                return false;
            }
            std::vector<double> knots(n + degree + 1);
            for (auto& value : knots) {
                std::cin >> value;
            }
            std::optional<UVSpline> curve;
            if (rational) {
                std::vector<glm::dvec3> controls(n);
                for (auto& p : controls) {
                    read(p);
                }
                curve = UVSpline::Rational(knots, controls);
            } else {
                std::vector<glm::dvec2> controls(n);
                for (auto& p : controls) {
                    double weight;
                    if (!(std::cin >> p.x >> p.y >> weight) || weight != 1.) {
                        return false;
                    }
                }
                curve = UVSpline::Create(knots, controls);
            }
            if (!std::cin || !curve) {
                return false;
            }
            trims.push_back(std::move(*curve));
        }
        const auto value = chart.Properties(trims);
        if (!value) {
            return false;
        }
        const auto& p = value->second;
        std::cout << value->first << ' ' << p.x << ' ' << p.y << ' ' << p.z << '\n';
    }
    return std::cin.eof() && std::cout.flush();
}

/**
 * @brief Exports the directed UV spline and integration frame of both circular caps.
 * @return True for closed solids with two readable end faces.
 */
bool RoundCharts() {
    const auto xyz = [](glm::dvec3 p) { std::cout << p.x << ' ' << p.y << ' ' << p.z << ' '; };
    while (std::cin >> std::ws && !std::cin.eof()) {
        const auto body = Read();
        if (!body || !body.Shell().IsClosedManifold()) {
            return false;
        }
        const Detail::FaceIndex index(body);
        const BodyQuery         query(body);
        for (unsigned f = 0; f < 2; ++f) {
            const auto face = Detail::ContactFace::Read(query, index, f);
            if (!face) {
                return false;
            }
            const auto data = Detail::RoundTrim::Read(*face);
            if (!data) {
                return false;
            }
            const auto& chart = data->chart_;
            const auto& curve = data->curve_;
            xyz(chart.frame_.origin_);
            xyz(chart.frame_.du_);
            xyz(chart.frame_.dv_);
            std::cout << chart.scale_.x << ' ' << chart.scale_.y << ' ';
            xyz(chart.low_);
            xyz(chart.high_);
            std::cout << chart.minimum_v_ << " 1 " << curve.Space().Degree() << ' '
                      << curve.Controls().size() << ' ' << (curve.Controls()[1].z != 1.);
            for (double knot : curve.Space().Knots()) {
                std::cout << ' ' << knot;
            }
            for (auto p : curve.Controls()) {
                std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
            }
            std::cout << '\n';
        }
    }
    return std::cin.eof() && std::cout.flush();
}

/**
 * @brief Emits each fixed-storage chart and its four degree-one spline records.
 * @return True for complete canonical boxes with six readable charts.
 */
bool BoxCharts() {
    const auto xyz = [](glm::dvec3 p) { std::cout << p.x << ' ' << p.y << ' ' << p.z << ' '; };
    while (std::cin >> std::ws && !std::cin.eof()) {
        const auto body = Read();
        if (!body || !body.Shell().IsClosedManifold()) {
            return false;
        }
        const Detail::FaceIndex index(body);
        const BodyQuery         query(body);
        for (unsigned f = 0; f < 6; ++f) {
            const auto face = Detail::ContactFace::Read(query, index, f);
            if (!face) {
                return false;
            }
            const auto data = Detail::BoxTrim::Read(*face);
            if (!data) {
                return false;
            }
            const auto& chart = data->chart_;
            xyz(chart.frame_.origin_);
            xyz(chart.frame_.du_);
            xyz(chart.frame_.dv_);
            std::cout << chart.scale_.x << ' ' << chart.scale_.y << ' ';
            xyz(chart.low_);
            xyz(chart.high_);
            std::cout << chart.minimum_v_ << ' ' << data->ends_.size();
            for (unsigned j = 0; j < data->ends_.size(); ++j) {
                const auto end = data->ends_[j];
                std::cout << " 1 2 0 0 0 " << end << ' ' << end;
                for (const auto p : data->poles_[j]) {
                    std::cout << ' ' << p.x << ' ' << p.y << " 1";
                }
            }
            std::cout << '\n';
        }
    }
    return std::cin.eof() && std::cout.flush();
}

}

/**
 * @brief Reports query time separately from construction and independent checks.
 * @param argc Number of command-line arguments.
 * @param argv UV replay or all-plane comparison mode.
 * @return Nonzero on a construction, integration or manifold failure.
 */
int main(int argc, char** argv) {
    std::cout << std::setprecision(17);
    if (argc == 2 && std::string_view(argv[1]) == "--uv") {
        return !Replay();
    }
    if (argc == 2 && std::string_view(argv[1]) == "--planes") {
        return !Planes();
    }
    if (argc == 2 && std::string_view(argv[1]) == "--box-uv") {
        return !BoxCharts();
    }
    if (argc == 2 && std::string_view(argv[1]) == "--round-uv") {
        return !RoundCharts();
    }
    unsigned id;
    while (std::cin >> id) {
        const auto a = Read(), b = Read();
        if (!a || !b || !a.Shell().IsClosedManifold() || !b.Shell().IsClosedManifold()) {
            return 1;
        }
        const auto      start = std::chrono::steady_clock::now();
        const BodyQuery target(a), tool(b);
        const auto      points  = target.FlushContactPoints(tool);
        const auto      elapsed = std::chrono::steady_clock::now() - start;
        const auto      cap     = tool.PlanarFaceProperties(0);
        if (!cap) {
            std::cerr << "cap " << id << '\n';
            return 2;
        }
        const auto& center = cap->second;
        std::cout << id << ' '
                  << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << ' '
                  << cap->first << ' ' << center.x << ' ' << center.y << ' ' << center.z;
        if (!points) {
            std::cout << " -1\n";
            continue;
        }
        std::cout << ' ' << points->size();
        for (const auto& p : *points) {
            std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
        }
        std::cout << '\n';
    }
    return !std::cin.eof() || !std::cout.flush();
}
