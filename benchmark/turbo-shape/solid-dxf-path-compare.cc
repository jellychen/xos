/**
 * @file solid-dxf-path-compare.cc
 * @brief Replays independent planar export and bulge enclosure fixtures.
 * @details C++20 adaptation of SolidCore path conversion. See solid/NOTICE.
 */

#include <solid/io/dxf-path.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {

using namespace XOS::TS::Solid;
using Point = glm::dvec2;

/**
 * @brief Asserts a regression invariant.
 * @param ok Required condition.
 * @throws std::runtime_error On an unexpected kernel result.
 */
void Require(bool ok) {
    if (!ok) {
        throw std::runtime_error("DXF path regression");
    }
}

/**
 * @brief Tests work budgets, atomic rejection, angular precision and ownership.
 */
void Check() {
    const std::array<DxfVertex, 2> segment{
        {{{0., 0.}, 1.}, {{2., 0.}, 0.}}
    };
    Require(std::holds_alternative<DxfRefusal>(DxfPath::BulgedBounds(segment, false, 1)));
    Require(std::holds_alternative<DxfRefusal>(DxfPath::BulgedBounds(segment, false, 2, 513)));
    Require(std::holds_alternative<DxfBounds>(DxfPath::BulgedBounds(segment, false, 2, 514)));
    auto invalid             = segment;
    invalid.front().point_.x = NAN;
    Require(std::holds_alternative<DxfRefusal>(DxfPath::BulgedBounds(invalid)));

    const SketchSegment        line = PlanarLine{Point(0.), Point(1.)};
    std::vector<SketchSegment> pieces(200001, line);
    Require(DxfPath::AdmitPath(pieces).has_value());
    pieces.resize(200000);
    Require(
        !DxfPath::AdmitPath(pieces) && std::holds_alternative<DxfRefusal>(DxfPath::PathShapes(
                                           pieces, false, {DxfStyle::POLYLINE})));
    pieces.resize(2);
    pieces.back() = CircularArc{
        {0., 0.},
        1., 1.e30, 1.
    };
    const auto error = DxfPath::PathShapes(pieces);
    Require(std::get<DxfRefusal>(error).piece_ == std::pair<std::size_t, std::size_t>{1, 2});
    Require(!DxfPath::AdmitPiece(pieces.front()));
    pieces.back() = ConicSegment{
        {0., 0.},
        {1., 1.},
        {2., 0.},
        INFINITY
    };
    Require(DxfPath::AdmitPiece(pieces.back()).has_value());
    std::array<Point, 5> points{};
    points[1].x       = 7.;
    const auto result = DxfPath::ExactPiece(std::span<const Point>(points));
    points[1].x       = 8.;
    Require(std::get<DxfSpline>(std::get<DxfShape>(result)).controls_[1].x == 7.);
}

/**
 * @brief Reads one finite scalar.
 * @return Source field.
 */
double Number() {
    std::string token;
    Require(bool(std::cin >> token));
    char*        end   = nullptr;
    const double value = std::strtod(token.c_str(), &end);
    Require(end == token.c_str() + token.size());
    return value;
}

/**
 * @brief Reads the next two coordinates.
 * @return Source point.
 */
Point Read() {
    return {Number(), Number()};
}

/**
 * @brief Decodes one fixture segment.
 * @param storage Stable storage for borrowed controls.
 * @return Borrowed or inline curve.
 */
SketchSegment Piece(std::array<Point, 10>& storage) {
    char tag;
    std::cin >> tag;
    switch (tag) {
    case 'L': return PlanarLine{Read(), Read()};
    case 'A': return CircularArc{Read(), Number(), Number(), Number()};
    case 'Q': return ConicSegment{Read(), Read(), Read(), Number()};
    case 'C': return PlanarCubic{Read(), Read(), Read(), Read()};
    default:  {
        const auto count = std::size_t(Number()) + 1;
        Require(tag == 'B' && count <= storage.size());
        for (auto& p : std::span(storage).first(count)) {
            p = Read();
        }
        return std::span<const Point>(storage).first(count);
    }
    }
}

/**
 * @brief Writes one coordinate pair.
 * @param p Stored point.
 */
void Print(Point p) {
    std::cout << ' ' << p.x << ' ' << p.y;
}

/**
 * @brief Writes a complete entity in source order.
 * @param shape Converted geometry.
 */
void Print(const DxfShape& shape) {
    if (const auto* line = std::get_if<PlanarLine>(&shape)) {
        std::cout << " L";
        Print(line->front());
        Print(line->back());
    } else if (const auto* circle = std::get_if<SketchCircle>(&shape)) {
        std::cout << " O";
        Print(circle->center_);
        std::cout << ' ' << circle->radius_;
    } else if (const auto* arc = std::get_if<DxfArc>(&shape)) {
        std::cout << " A";
        Print(arc->center_);
        std::cout << ' ' << arc->radius_ << ' ' << arc->start_ << ' ' << arc->end_;
    } else if (const auto* ellipse = std::get_if<EllipseArc>(&shape)) {
        std::cout << " E";
        Print(ellipse->center_);
        Print(ellipse->major_);
        std::cout << ' ' << ellipse->ratio_ << ' ' << ellipse->start_ << ' ' << ellipse->end_;
    } else if (const auto* spline = std::get_if<DxfSpline>(&shape)) {
        std::cout << " S " << spline->degree_ << ' ' << !spline->weights_.empty();
        for (auto p : spline->controls_) {
            Print(p);
        }
        for (double k : spline->knots_) {
            std::cout << ' ' << k;
        }
        for (double w : spline->weights_) {
            std::cout << ' ' << w;
        }
    } else {
        const auto& run = std::get<DxfPolyline>(shape);
        std::cout << " P " << run.closed_ << ' ' << run.vertices_.size();
        for (const auto& v : run.vertices_) {
            Print(v.point_);
            std::cout << ' ' << v.bulge_;
        }
    }
}

/**
 * @brief Preserves the source position and the complete failure reason.
 * @param error Original refusal.
 */
void Reject(const DxfRefusal& error) {
    const auto [index, total] = error.piece_.value_or(std::pair{0u, 0u});
    auto reason               = error.reason_;
    std::ranges::replace(reason, ' ', '_');
    std::cout << "R " << index << ' ' << total << ' ' << reason;
}

/**
 * @brief Decodes a fixture and writes exactly one operation result.
 * @param op Selected path operation.
 * @param elapsed Accumulates public path conversion time, including refusals.
 */
void Run(const std::string& op, std::chrono::steady_clock::duration& elapsed) {
    bool        closed;
    char        style, precision;
    std::size_t count;
    Require(bool(std::cin >> closed >> style >> precision >> count));
    if (op == "bounds") {
        const auto             limit = std::size_t(Number());
        std::vector<DxfVertex> vertices(count);
        for (auto& v : vertices) {
            v = {Read(), Number()};
        }
        const auto result = DxfPath::BulgedBounds(vertices, closed, 200000, limit);
        if (const auto* b = std::get_if<DxfBounds>(&result)) {
            std::cout << "D";
            Print(b->min_);
            Print(b->max_);
        } else {
            Reject(std::get<DxfRefusal>(result));
        }
        return;
    }
    DxfOptions options{
        style == 'P'   ? DxfStyle::POLYLINE
        : style == 'E' ? DxfStyle::EXACT
                       : DxfStyle::ARCS,
        style == 'X' ? 1.e-12 : 1.e-3};
    if (precision == 'R') {
        options.length_ = [](double x) -> std::optional<double> {
            return std::round(x * 100.) / 100.;
        };
    }
    if (precision == 'F') {
        options.length_ = [](double x) {
            return std::abs(x) < 10. ? std::optional(x) : std::nullopt;
        };
    }
    options.scalar_    = options.length_;
    options.min_ratio_ = 1.e-6;
    options.turn_snap_ = 1.e-10;
    std::vector<std::array<Point, 10>> controls(count);
    std::vector<SketchSegment>         path;
    path.reserve(count);
    for (auto& storage : controls) {
        path.push_back(Piece(storage));
    }
    if (op == "path") {
        const auto start  = std::chrono::steady_clock::now();
        const auto result = DxfPath::PathShapes(path, closed, options);
        elapsed += std::chrono::steady_clock::now() - start;
        if (const auto* values = std::get_if<std::vector<DxfShape>>(&result)) {
            std::cout << "K " << values->size();
            for (const auto& shape : *values) {
                Print(shape);
            }
        } else {
            Reject(std::get<DxfRefusal>(result));
        }
    } else if (op == "match") {
        const auto result = DxfPath::RecognizedPath(path, closed, options);
        if (const auto* shape = std::get_if<std::optional<DxfShape>>(&result)) {
            std::cout << "K " << shape->has_value();
            if (*shape) {
                Print(**shape);
            }
        } else {
            Reject(std::get<DxfRefusal>(result));
        }
    } else if (op == "exact") {
        const auto result = DxfPath::ExactPiece(path.at(0), 7, 13, options);
        if (const auto* shape = std::get_if<DxfShape>(&result)) {
            std::cout << "K 1";
            Print(*shape);
        } else {
            Reject(std::get<DxfRefusal>(result));
        }
    } else {
        const auto error = op == "piece" ? DxfPath::AdmitPiece(path.at(0), 7, 13)
                                         : DxfPath::AdmitPath(path, options);
        if (error) {
            Reject(*error);
        } else {
            std::cout << "K 0";
        }
    }
}

}

/**
 * @brief Runs fixed adversarial checks followed by streamed fixtures.
 * @return Zero after complete input.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    Check();
    std::chrono::steady_clock::duration elapsed{};
    std::string                         op;
    while (std::cin >> op) {
        Run(op, elapsed);
        std::cout << '\n';
    }
    std::cerr << "path_ns " << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()
              << '\n';
}
