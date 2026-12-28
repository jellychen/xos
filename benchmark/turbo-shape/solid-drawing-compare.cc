/**
 * @file solid-drawing-compare.cc
 * @brief Compares native parameters, classification, knot splits and edge budgets.
 */

#include <solid/curve/drawing-angle.h>
#include <solid/solid.h>

#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::TS::Solid;
using Clock = std::chrono::steady_clock;
using Point = glm::dvec3;

/**
 * @brief Reads a required test field.
 * @return Numeric value.
 * @throws std::runtime_error On truncated input.
 */
double Number() {
    double v;
    if (!(std::cin >> v)) {
        throw std::runtime_error("truncated projection");
    }
    return v;
}

/**
 * @brief Reads a bounded array size or work allowance.
 * @return Unsigned value.
 * @throws std::runtime_error For an invalid field.
 */
std::size_t Count() {
    const double n = Number();
    if (!(n >= 0. && n <= 1.e9 && n == std::floor(n))) {
        throw std::runtime_error("drawing count");
    }
    return std::size_t(n);
}

/**
 * @brief Reads a planar coordinate.
 * @return Point in local axes.
 */
glm::dvec2 UV() {
    return {Number(), Number()};
}

/**
 * @brief Reads a world coordinate.
 * @return Spatial point.
 */
Point XYZ() {
    return {Number(), Number(), Number()};
}

/**
 * @brief Reads a count-prefixed array.
 * @param read Element reader.
 * @return Owned test data.
 */
template <class Reader>
auto Array(Reader read) {
    const auto count = Count();
    if (count > 262144) {
        throw std::runtime_error("oversized drawing");
    }
    std::vector<decltype(read())> out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        out.push_back(read());
    }
    return out;
}

/**
 * @brief Reads an explicit planar net.
 * @return Source record.
 */
ProjectedSpline Net() {
    const auto degree = Count();
    return {Array(UV), Array(Number), Array(Number), unsigned(degree), false};
}

/**
 * @brief Reads a projection primitive.
 * @return Unclassified piece.
 */
PlanarPiece Piece() {
    switch (Count()) {
    case 1: return PlanarLine{UV(), UV()};
    case 2: return CircularArc{UV(), Number(), Number(), Number()};
    case 3: return Net();
    case 4:
        return ProjectedSpline{
            {UV(), UV(), UV(), UV()},
            {},
            {},
            3, true
        };
    default: throw std::runtime_error("drawing piece");
    }
}

/**
 * @brief Prints poles and metadata without dropping implicit or unit weights.
 * @param net Output control spline.
 */
void Record(const ProjectedSpline& net) {
    std::cout << " 3 " << net.degree_ << ' ' << net.implicit_ << ' ' << net.points_.size();
    for (auto p : net.points_) {
        std::cout << ' ' << p.x << ' ' << p.y;
    }
    for (auto* list : {&net.knots_, &net.weights_}) {
        std::cout << ' ' << list->size();
        for (double t : *list) {
            std::cout << ' ' << t;
        }
    }
}

/**
 * @brief Prints the tagged union shared by raw and classified projections.
 * @param image Planar image.
 */
void Print(const auto& image) {
    std::visit(
        [](const auto& value) {
            using T       = std::decay_t<decltype(value)>;
            const auto uv = [](glm::dvec2 p) { std::cout << ' ' << p.x << ' ' << p.y; };
            if constexpr (std::is_same_v<T, ProjectedSpline>) {
                Record(value);
            } else if constexpr (std::is_same_v<T, glm::dvec2>) {
                std::cout << " 0";
                uv(value);
            } else if constexpr (std::is_same_v<T, PlanarLine>) {
                std::cout << " 1";
                uv(value[0]);
                uv(value[1]);
            } else if constexpr (std::is_same_v<T, CircularArc>) {
                std::cout << " 2";
                uv(value.center_);
                std::cout << ' ' << value.radius_ << ' ' << value.start_ << ' ' << value.sweep_;
            } else if constexpr (std::is_same_v<T, ProjectedConic>) {
                std::cout << " 4";
                uv(value.start_);
                uv(value.apex_);
                uv(value.end_);
                std::cout << ' ' << value.rho_;
            } else {
                std::cout << " 5";
                uv(value.center_);
                uv(value.major_end_);
                std::cout << ' ' << value.minor_;
            }
        },
        image);
}

/**
 * @brief Exports the exact directed edge for a reference process with unrelated indices.
 * @param body Checked source.
 * @param index Native edge index.
 */
void Export(const Body& body, std::size_t index) {
    const auto ids = body.EdgeVertices(index);
    if (!ids) {
        std::cout << "0\n";
        return;
    }
    const auto& shell = body.Shell();
    const auto* curve = shell.geometry_ && shell.geometry_->curves_[index]
                            ? &*shell.geometry_->curves_[index]
                            : nullptr;
    std::cout << (curve ? 2 : 1);
    for (auto p : {shell.vertices_[ids->x], shell.vertices_[ids->y]}) {
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z;
    }
    std::cout << ' ' << body.EdgeTolerance(index).value();
    if (!curve) {
        std::cout << " 0 1\n";
        return;
    }
    const auto range = curve->Space().Range();
    const auto knots = curve->Space().Knots();
    std::cout << ' ' << range.x << ' ' << range.y << ' ' << knots.size();
    for (double t : knots) {
        std::cout << ' ' << t;
    }
    std::cout << ' ' << curve->Controls().size();
    for (auto p : curve->Controls()) {
        std::cout << ' ' << p.x << ' ' << p.y << ' ' << p.z << ' ' << p.w;
    }
    std::cout << '\n';
}

/**
 * @brief Verifies analytic line containment, independent cut locations and input preservation.
 * @throws std::runtime_error If an invariant fails.
 */
void Check() {
    for (double sign : {-1., 1.}) {
        const auto direction = Detail::DrawingDirection(sign * 0x1.c463abeccb2bcp+2);
        if (direction.x != 0x1.6a09e667f3bc9p-1 || direction.y != sign * 0x1.6a09e667f3bd0p-1) {
            throw std::runtime_error("oblique conic quadrant");
        }
    }

    const ProjectedSpline net{
        {{0., 0.}, {1., 2.}, {2., 0.}},
        {0., 0., 0., 1., 1., 1.},
        {},
        2, false
    };
    const std::array picks{glm::dvec2(1., 1.), glm::dvec2(0., 0.), glm::dvec2(1., 1.)};
    auto             pieces = SplitSplineAt(net, picks, 1.e-8);
    if (!pieces || pieces->size() != 2 || pieces->front().points_.back() != picks[0] ||
        pieces->back().points_.front() != picks[0] || net.points_[1].y != 2. ||
        SplitSplineAt(net, picks, -1.)) {
        throw std::runtime_error("quadratic split");
    }
    const PlanarPiece p = net;
    if (ClassifyPieces({}, std::span(&p, 1), 2, 100.)) {
        throw std::runtime_error("control allowance");
    }
    const auto body   = Box({2., 3., 4.});
    const auto volume = body.Volume();
    for (std::size_t i = 0; i < body.Shell().edges_.size(); ++i) {
        const auto image = ProjectedEdge(body, {}, i, 1.e-6, 16, 100.);
        if (!image || image->size() != 1) {
            throw std::runtime_error("box edge");
        }
    }
    if (!body.Check() || !body.Shell().IsClosedManifold() || body.Volume() != volume) {
        throw std::runtime_error("source modified");
    }
}

}

/**
 * @brief Replays any combination of projection operations.
 * @param argc Number of command arguments.
 * @param argv Optional edge export or timing flag.
 * @return Zero after successful replay.
 */
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    const std::string_view flag = argc > 1 ? argv[1] : "";
    Check();
    Clock::duration elapsed{};
    int             mode;
    while (std::cin >> mode) {
        const PlaneForm plane{XYZ(), XYZ(), XYZ()};
        const double    tol   = Number();
        const auto      limit = Count();
        const double    cap   = Number();
        auto            work = Count(), nets = Count();
        const auto      run = [&](auto call) {
            const auto begin = Clock::now();
            const auto items = call();
            elapsed += Clock::now() - begin;
            std::cout << work << ' ' << nets << ' ';
            if (!items) {
                std::cout << (mode == 3 || mode == 4 ? 0 : -1);
            } else {
                std::cout << items->size();
                for (const auto& item : *items) {
                    if constexpr (std::is_same_v<std::decay_t<decltype(item)>, ProjectedSpline>) {
                        Record(item);
                    } else {
                        Print(item);
                    }
                }
            }
            std::cout << '\n';
        };

        if (mode <= 1) {
            const auto pieces = Array(Piece);
            run([&] {
                return mode == 0 ? ClassifyPieces(plane, pieces, limit, cap)
                                 : ClassifyPiecesWithin(plane, pieces, limit, cap, nets);
            });
        } else if (mode == 2) {
            const auto s     = Net();
            const auto picks = Array(UV);
            run([&] { return SplitSplineAt(s, picks, tol); });
        } else if (mode <= 5) {
            const auto knots = Array(Number);
            const auto h = Array([] { return glm::dvec4{Number(), Number(), Number(), Number()}; });
            const auto basis = Basis::Create(unsigned(knots.size() - h.size() - 1), knots).value();
            const auto curve = Curve::Create(basis, h).value();
            const auto range = UV();
            const bool forward = Count() != 0;
            const SpatialLine ends{XYZ(), XYZ()};
            if (mode == 5) {
                run([&] { return ProjectedPart(curve, range, ends, plane, tol, limit, cap); });
            } else {
                run([&] {
                    return mode == 3 ? ProjectCurve(curve, range, forward, ends, plane, tol, work)
                                     : ProjectCurveWithin(
                                           curve, range, forward, ends, plane, tol, work, nets);
                });
            }
        } else {
            const auto      kind = Count(), index = Count();
            const auto      p = XYZ(), size = XYZ();
            const PlaneForm frame{
                p, {1., 0., 0.},
                 {0., 1., 0.}
            };
            const auto body = kind == 0   ? Box(size, p)
                              : kind == 1 ? Cylinder(size.x, size.z, frame)
                                          : Frustum(size.x, size.y, size.z, frame);
            if (!body || !body.Check() || !body.Shell().IsClosedManifold()) {
                return 2;
            }
            if (flag == "--export") {
                Export(body, index);
                continue;
            }
            run([&] {
                return mode == 6 ? ProjectedEdge(body, plane, index, tol, limit, cap)
                                 : ProjectedEdgeWithin(body, plane, index, tol, limit, cap, nets);
            });
        }
    }
    if (flag == "--timing") {
        std::cerr << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() << '\n';
    }
}
