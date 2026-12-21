/**
 * @file smooth-piece.cc
 * @brief Bounds and evaluates local pieces without sampling for extrema.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "smooth-piece.h"

#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/bezier-span.h"
#include "solid/nurbs/homogeneous.h"

namespace XOS::TS::Solid {
namespace {

using XYZ               = glm::dvec3;
using H                 = glm::dvec4;
using Net               = std::array<H, 17>;
constexpr double kRound = kHermiteRounding;

/**
 * @brief Bounds quotient derivatives by differencing a centered homogeneous net.
 * @param net Local control polygon.
 * @param width Native parameter width.
 * @param largest Maximum homogeneous numerator length of the source.
 * @param weight Maximum absolute source weight.
 * @param rates Receives derivative bounds.
 * @param slack Receives the extraction allowance.
 * @return Whether a positive denominator and finite bounds were found.
 */
bool Bound(
    std::span<const H> net,
    double             width,
    double             largest,
    double             weight,
    DerivativeRates&   rates,
    double&            slack) noexcept {
    const auto   degree = net.size() - 1;
    const XYZ    center = XYZ(net.front()) / net.front().w;
    const double length = glm::length(center);
    double       light = net.front().w, heavy = 0., size = 0., far = 0., reach = 0.;
    Net          differences;
    for (std::size_t i = 0; i < net.size(); ++i) {
        const auto h = net[i];
        if (!(h.w > std::numeric_limits<double>::min() && std::isfinite(h.w))) {
            return false;
        }
        const XYZ p = XYZ(h) / h.w;
        if (!Detail::Finite(p)) {
            return false;
        }
        light          = std::min(light, h.w);
        heavy          = std::max(heavy, h.w);
        size           = std::max(size, glm::length(XYZ(h)) + length * h.w);
        far            = std::max(far, glm::length(p));
        reach          = std::max(reach, glm::distance(p, center));
        differences[i] = H(XYZ(h) - h.w * center, h.w);
    }
    light -= kRound * heavy;
    if (!(light > 0. && width > 0. && std::isfinite(width))) {
        return false;
    }
    slack = 5. * static_cast<double>(degree) * kRound * (largest + far * weight) / light *
            (1. + kRound);
    std::array<double, 5> d{reach + kRound * (length + far)}, w{};
    double                falling = 1., power = 1.;
    for (unsigned order = 1; order <= 4; ++order) {
        double sum = 0.;
        if (order <= degree) {
            double spatial = 0., scalar = 0.;
            for (std::size_t i = 0; i <= degree - order; ++i) {
                differences[i] = differences[i + 1] - differences[i];
                spatial        = std::max(spatial, glm::length(XYZ(differences[i])));
                scalar         = std::max(scalar, std::abs(differences[i].w));
            }
            falling *= static_cast<double>(degree + 1 - order);
            power *= width;
            const double scale  = falling / power,
                         spread = static_cast<double>(1u << order) * kRound;
            sum                 = scale * (spatial + spread * size);
            w[order]            = scale * (scalar + spread * heavy);
        }
        for (unsigned j = 1; j <= order; ++j) {
            sum += Detail::kBinomial[order][j] * w[j] * d[order - j];
        }
        d[order]         = sum / light * (1. + kRound);
        rates[order - 1] = d[order];
    }
    return std::isfinite(slack) &&
           std::all_of(rates.begin(), rates.end(), [](double v) { return std::isfinite(v); });
}

}

/**
 * @brief Computes a position and first derivative without scratch allocation.
 * @param t Native parameter.
 * @return One-sided values on this interval or no value outside it.
 */
std::optional<std::pair<glm::dvec3, glm::dvec3>> SmoothPiece::At(double t) const noexcept {
    if (!(t >= span_.x && t <= span_.y)) {
        return {};
    }
    XYZ point, derivative;
    if (const auto* line = std::get_if<SpatialLine>(&local_)) {
        derivative = (*line)[1];
        point      = (*line)[0] + (t - origin_) * derivative;
    } else if (const auto* arc = std::get_if<AngularConic>(&local_)) {
        const double s = std::sin(t), c = std::cos(t);
        point      = arc->center_ + c * arc->x_ + s * arc->y_;
        derivative = c * arc->y_ - s * arc->x_;
    } else {
        const auto& net = std::get<std::vector<H>>(local_);
        if (net.size() < 2) {
            return {};
        }
        Net row;
        std::copy(net.begin(), net.end(), row.begin());
        const double width = span_.y - span_.x, u = (t - span_.x) / width;
        for (std::size_t n = net.size() - 1; n > 1; --n) {
            for (std::size_t i = 0; i < n; ++i) {
                row[i] = (1. - u) * row[i] + u * row[i + 1];
            }
        }
        const auto h  = (1. - u) * row[0] + u * row[1];
        const auto dh = (row[1] - row[0]) * (static_cast<double>(net.size() - 1) / width);
        point         = XYZ(h) / h.w;
        derivative    = (XYZ(dh) - point * dh.w) / h.w;
    }
    if (!Detail::Finite(point) || !Detail::Finite(derivative)) {
        return {};
    }
    return std::pair{point, derivative};
}

/**
 * @brief Splits at every polyline vertex and nonempty knot cell.
 * @param source Original geometry.
 * @param span Requested native limits.
 * @return Owned pieces covering the exact interval or no value.
 */
std::optional<std::vector<SmoothPiece>> SmoothPieces(const SmoothSource& source, glm::dvec2 span) {
    if (!(span.x < span.y && std::isfinite(span.x) && std::isfinite(span.y))) {
        return {};
    }
    std::vector<SmoothPiece> result;
    const auto               appendLine = [&](XYZ a, XYZ b, double from, glm::dvec2 range) {
        const auto   d      = b - a;
        const double length = glm::length(d);
        const double far = std::max(std::abs(range.x - from), std::abs(range.y - from));
        SmoothPiece  piece;
        piece.span_     = range;
        piece.origin_   = from;
        piece.local_    = SpatialLine{a, d};
        piece.rates_[0] = length * (1. + kRound);
        piece.slack_    = kRound * (glm::length(a) + length * far);
        if (!(std::isfinite(piece.slack_) && std::isfinite(piece.rates_[0]))) {
            return false;
        }
        result.push_back(std::move(piece));
        return true;
    };
    if (const auto* line = std::get_if<SpatialLine>(&source)) {
        if (!appendLine((*line)[0], (*line)[1], 0., span)) {
            return {};
        }
    } else if (const auto* arc = std::get_if<AngularConic>(&source)) {
        const double radius = std::sqrt(
                                  std::max(glm::dot(arc->x_, arc->x_), glm::dot(arc->y_, arc->y_)) +
                                  std::abs(glm::dot(arc->x_, arc->y_))) *
                              (1. + kRound);
        SmoothPiece piece;
        piece.span_  = span;
        piece.local_ = *arc;
        piece.rates_.fill(radius);
        piece.slack_ = kRound * (glm::length(arc->center_) + radius);
        if (!std::isfinite(piece.slack_)) {
            return {};
        }
        result.push_back(std::move(piece));
    } else if (const auto* chain = std::get_if<std::span<const XYZ>>(&source)) {
        if (chain->size() < 2 || span.x < 0. || span.y > static_cast<double>(chain->size() - 1)) {
            return {};
        }
        const auto first = static_cast<std::size_t>(span.x),
                   last  = static_cast<std::size_t>(std::ceil(span.y));
        result.reserve(last - first);
        for (auto i = first; i < last; ++i) {
            const double from = static_cast<double>(i);
            if (!appendLine(
                    (*chain)[i],
                    (*chain)[i + 1],
                    from,
                    {std::max(from, span.x), std::min(from + 1., span.y)})) {
                return {};
            }
        }
    } else {
        const auto& spline   = std::get<std::reference_wrapper<const Curve>>(source).get();
        const auto& basis    = spline.Space();
        const auto  knots    = basis.Knots();
        const auto  controls = spline.Controls();
        if (span.x < basis.Range().x || span.y > basis.Range().y || basis.Degree() > 16) {
            return {};
        }
        double largest = 0., weight = 0.;
        for (const auto h : controls) {
            largest = std::max(largest, glm::length(XYZ(h)));
            weight  = std::max(weight, std::abs(h.w));
        }
        const auto first = Detail::SupportSpan(basis, span.x),
                   last  = Detail::SupportSpan(basis, span.y, true);
        if (last < first) {
            return {};
        }
        result.reserve(last - first + 1);
        Net net;
        for (auto i = first; i <= last; ++i) {
            const double a = std::max(span.x, knots[i]), b = std::min(span.y, knots[i + 1]);
            if (!(a < b)) {
                continue;
            }
            const auto count = basis.Degree() + 1;
            std::copy_n(controls.data() + i - basis.Degree(), count, net.begin());
            SmoothPiece piece;
            if (!Detail::BezierSpan(basis, i, a, b, net) ||
                !Bound({net.data(), count}, b - a, largest, weight, piece.rates_, piece.slack_)) {
                return {};
            }
            piece.span_  = {a, b};
            piece.local_ = std::vector<H>(net.begin(), net.begin() + count);
            result.push_back(std::move(piece));
        }
    }
    if (result.empty() || result.front().span_.x != span.x || result.back().span_.y != span.y) {
        return {};
    }
    return result;
}

}
