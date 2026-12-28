/**
 * @file dxf-path.cc
 * @brief Admits sketches and preserves exact planar DXF curves at writer precision.
 * @details C++20 adaptation of SolidCore path conversion. See solid/NOTICE.
 */

#include "dxf-conversion.h"

#include "solid/curve/ellipse-number.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace {
using Point  = glm::dvec2;
using Number = Detail::EllipseNumber;
using Path   = std::span<const SketchSegment>;

/**
 * @brief One full revolution in sketch radians.
 */
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Checks complete planar coordinates.
 * @param p Input point.
 * @return True if both components are finite.
 */
bool Finite(Point p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y);
}

/**
 * @brief Decodes a single field at output precision.
 * @param v Source value.
 * @param encode Optional round-trip function.
 * @return Finite written field or no value.
 */
std::optional<double> Written(double v, DxfEncoding encode) {
    auto out = encode ? encode(v) : std::optional(v);
    return out && std::isfinite(*out) ? out : std::nullopt;
}

/**
 * @brief Reduces angles using a positive modulus.
 * @param angle Angular field.
 * @param period Positive period in matching units.
 * @return Nonnegative remainder.
 */
double Wrap(double angle, double period) noexcept {
    const double r = std::fmod(angle, period);
    return r < 0. ? r + period : r;
}

/**
 * @brief Compares both endpoints and the unwrapped span in degree space.
 * @param arc Admitted source arc.
 * @param start Written counterclockwise start.
 * @param end Written counterclockwise end.
 * @return True when all three residuals are certified.
 */
bool Certified(const CircularArc& arc, double start, double end) noexcept {
    static const Number scale =
        Number{180.} / Number{std::numbers::pi, 1.2246467991473532e-16, 2.465190328815662e-32};
    constexpr auto kEps = std::numeric_limits<double>::epsilon();
    const auto     limit =
        Number::Up(Number::Up(Number::Up(kEps / (1. - kEps)) * 360.) + Number::Radius(360.));
    const Number first{arc.start_}, last = first + Number{arc.sweep_};
    const auto   matches = [&](const Number& source, double written) {
        const Number turns{std::round((source.high_ * (180. / std::numbers::pi) - written) / 360.)};
        return (source * scale - turns * Number{360.} - Number{written}).Fits(limit);
    };
    const auto span = Number{end} - Number{start} + Number{end < start ? 360. : 0.};
    return matches(first, arc.sweep_ > 0. ? start : end) &&
           matches(last, arc.sweep_ > 0. ? end : start) &&
           (Number{std::abs(arc.sweep_)} * scale - span).Fits(Number::Up(2. * limit));
}

/**
 * @brief Checks that a writer preserves the endpoints and both axes of an ellipse.
 * @param e Candidate parameters.
 * @param options Scalar callbacks and minimum ratio.
 * @return True if the support and encoded fields are usable.
 */
bool Representable(const EllipseArc& e, const DxfOptions& options) {
    const auto major = Detail::DxfEncoded(e.major_, options.length_);
    const auto a = Written(e.start_, options.scalar_), b = Written(e.end_, options.scalar_);
    const auto extent = glm::abs(e.major_) + glm::abs(Point(-e.major_.y, e.major_.x) * e.ratio_);
    return e.ratio_ >= options.min_ratio_ && e.ratio_ <= 1. &&
           Detail::DxfEncoded(e.center_, options.length_) && major && *major != Point{} &&
           e.major_ != Point{} && a && b && *a != *b && Finite(e.center_ - extent) &&
           Finite(e.center_ + extent);
}

/**
 * @brief Converts one admitted segment, keeping original geometry after certification.
 * @param piece Source curve.
 * @param index Original index.
 * @param total Original path size.
 * @param options Encoding policy.
 * @return Entity or refusal with its source index.
 */
DxfResult<DxfShape> Convert(
    const SketchSegment& piece,
    std::size_t          index,
    std::size_t          total,
    const DxfOptions&    options) {
    const auto fail = [&](const char* reason) {
        return DxfRefusal{
            std::pair{index, total},
            reason
        };
    };
    const auto encode = [&](Point p) { return Detail::DxfEncoded(p, options.length_); };
    if (const auto* line = std::get_if<PlanarLine>(&piece)) {
        const auto a = encode(line->front()), b = encode(line->back());
        if (!a || !b) {
            return fail("line endpoint cannot be encoded");
        }
        if (line->front() != line->back() && a == b) {
            return fail("line endpoints collapse at writer precision");
        }
        return DxfShape{*line};
    }
    if (const auto* arc = std::get_if<CircularArc>(&piece)) {
        if (!encode(arc->center_)) {
            return fail("arc centre cannot be encoded");
        }
        if (!(Written(arc->radius_, options.length_).value_or(0.) > 0.)) {
            return fail("arc radius is not positive at writer precision");
        }
        if (std::abs(arc->sweep_) == kTurn) {
            return DxfShape{
                SketchCircle{arc->center_, arc->radius_}
            };
        }
        double start = arc->start_, end = start + arc->sweep_;
        if (end < start) {
            std::swap(start, end);
        }
        start = Wrap(start * (180. / std::numbers::pi), 360.);
        end   = Wrap(end * (180. / std::numbers::pi), 360.);
        if (!Certified(*arc, start, end)) {
            return fail("arc degree endpoints exceed the angular rounding budget");
        }
        const auto a = Written(start, options.scalar_), b = Written(end, options.scalar_);
        if (!a || !b) {
            return fail("arc angle cannot be encoded");
        }
        if (Wrap(*a, 360.) == Wrap(*b, 360.)) {
            return fail("arc endpoints collapse in the angular representation");
        }
        return DxfShape{
            DxfArc{arc->center_, arc->radius_, start, end}
        };
    }

    DxfSpline spline{};
    if (const auto* q = std::get_if<ConicSegment>(&piece)) {
        if (auto e = ConicEllipseArc(q->start_, q->apex_, q->end_, q->weight_)) {
            if (e->start_ > e->end_) {
                std::swap(e->start_, e->end_);
            }
            for (double* t : {&e->start_, &e->end_}) {
                *t = Wrap(*t, kTurn);
                if (*t > kTurn - options.turn_snap_) {
                    *t = 0.;
                }
            }
            if (Representable(*e, options)) {
                return DxfShape{*e};
            }
        }
        if (!(Written(q->weight_, options.scalar_).value_or(0.) > 0.)) {
            return fail("conic weight is not positive at writer precision");
        }
        if (q->weight_ != 1.) {
            spline.weights_ = {1., q->weight_, 1.};
        }
    }
    std::array<Point, 3> buffer;
    const auto           controls = Detail::DxfControls(piece, buffer);
    const auto           first    = encode(controls.front());
    bool                 distinct = false, collapsed = true;
    for (const auto p : controls) {
        const auto stored = encode(p);
        if (!first || !stored) {
            return fail("spline control cannot be encoded");
        }
        distinct |= p != controls.front();
        collapsed &= stored == first;
    }
    if (distinct && collapsed) {
        return fail("spline controls collapse at writer precision");
    }
    spline.degree_ = unsigned(controls.size() - 1);
    spline.controls_.assign(controls.begin(), controls.end());
    spline.knots_.resize(2 * controls.size(), 1.);
    std::fill_n(spline.knots_.begin(), controls.size(), 0.);
    return DxfShape{std::move(spline)};
}

/**
 * @brief Recognizes an already admitted closed path without a second source scan.
 * @param path Borrowed closed path.
 * @param options Encoding policy.
 * @return Recognized entity, empty match or failure.
 */
DxfResult<std::optional<DxfShape>> Recognize(Path path, const DxfOptions& options) {
    if (auto circle = LoopCircle(path)) {
        const auto first = std::pair<std::size_t, std::size_t>{0, path.size()};
        if (!Detail::DxfEncoded(circle->center_, options.length_)) {
            return DxfRefusal{first, "circle centre cannot be encoded"};
        }
        if (!(Written(circle->radius_, options.length_).value_or(0.) > 0.)) {
            return DxfRefusal{first, "circle radius is not positive at writer precision"};
        }
        return std::optional<DxfShape>{*circle};
    }
    if (options.style_ != DxfStyle::ARCS) {
        if (auto e = Detail::DxfEllipse(path); e && Representable(*e, options)) {
            return std::optional<DxfShape>{*e};
        }
    }
    return std::optional<DxfShape>{};
}
}

namespace Detail {
/**
 * @brief Selects the Cartesian control polygon, copying only a conic's three stored points.
 * @param piece Borrowed noncircular piece.
 * @param buffer Scratch storage for rational quadratics.
 * @return A view valid until the inputs change.
 */
std::span<const glm::dvec2> DxfControls(
    const SketchSegment&       piece,
    std::array<glm::dvec2, 3>& buffer) noexcept {
    if (const auto* line = std::get_if<PlanarLine>(&piece)) {
        return *line;
    }
    if (const auto* cubic = std::get_if<PlanarCubic>(&piece)) {
        return *cubic;
    }
    if (const auto* q = std::get_if<ConicSegment>(&piece)) {
        buffer = {q->start_, q->apex_, q->end_};
        return buffer;
    }
    if (const auto* controls = std::get_if<std::span<const Point>>(&piece)) {
        return *controls;
    }
    return {};
}

/**
 * @brief Tests a Cartesian point after both coordinates pass through a scalar writer.
 * @param point Source coordinates.
 * @param encode Optional decode-after-write function.
 * @return Finite written point or no value.
 */
std::optional<glm::dvec2> DxfEncoded(glm::dvec2 point, DxfEncoding encode) {
    const auto x = Written(point.x, encode);
    if (x) {
        if (const auto y = Written(point.y, encode)) {
            return Point{*x, *y};
        }
    }
    return {};
}
}

/**
 * @brief Checks a source segment without consulting a writer.
 * @param piece Borrowed sketch geometry.
 * @param index Zero-based source index.
 * @param total Original path size.
 * @return First refusal or no value on success.
 */
std::optional<DxfRefusal>
DxfPath::AdmitPiece(const SketchSegment& piece, std::size_t index, std::size_t total) {
    const auto fail = [&](std::string reason) {
        return DxfRefusal{
            std::pair{index, total},
            std::move(reason)
        };
    };
    if (const auto* arc = std::get_if<CircularArc>(&piece)) {
        const auto [center, radius, start, sweep] = *arc;
        if (!Finite(center) || !std::isfinite(radius) || !std::isfinite(start) ||
            !std::isfinite(sweep)) {
            return fail("non-finite circular arc");
        }
        if (radius <= 0.) {
            return fail("arc radius must be positive");
        }
        if (sweep == 0.) {
            return fail("arc sweep must be nonzero");
        }
        if (std::abs(sweep) > kTurn) {
            return fail("arc sweep exceeds one turn");
        }
        if (!std::isfinite(start + sweep) || start + sweep == start) {
            return fail("arc end angle is non-finite or unresolved");
        }
        if (!std::isfinite(start * (180. / std::numbers::pi)) ||
            !std::isfinite((start + sweep) * (180. / std::numbers::pi))) {
            return fail("arc angles cannot be represented in degrees");
        }
        if (!Finite(center - radius) || !Finite(center + radius)) {
            return fail("circular support bounds are not finite");
        }
        return {};
    }
    if (const auto* q = std::get_if<ConicSegment>(&piece);
        q && !(q->weight_ > 0. && std::isfinite(q->weight_))) {
        return fail("conic weight must be finite and positive");
    }
    std::array<Point, 3> buffer;
    const auto           controls = Detail::DxfControls(piece, buffer);
    if (std::holds_alternative<std::span<const Point>>(piece) &&
        (controls.size() < 5 || controls.size() > 10)) {
        return fail(
            "unsupported Bezier degree " +
            std::to_string(controls.empty() ? 0 : controls.size() - 1));
    }
    if (controls.empty() || !std::ranges::all_of(controls, Finite)) {
        return fail("non-finite coordinate");
    }
    return {};
}

/**
 * @brief Checks the budget and every source piece before conversion.
 * @param path Borrowed source pieces in traversal order.
 * @param options Path style and scalar policies.
 * @return First refusal or no value on success.
 */
std::optional<DxfRefusal> DxfPath::AdmitPath(
    std::span<const SketchSegment> path,
    const DxfOptions&              options) {
    if (options.style_ == DxfStyle::ARCS &&
        !(std::isfinite(options.tolerance_) && options.tolerance_ >= 1.e-9)) {
        return DxfRefusal{{}, "arc tolerance must be finite and at least 1e-9 mm"};
    }
    if (path.size() > 200000) {
        return DxfRefusal{{}, "input piece budget exceeded"};
    }
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (auto refusal = AdmitPiece(path[i], i, path.size())) {
            return refusal;
        }
    }
    return {};
}

/**
 * @brief Preserves an individual curve or returns its original source location.
 * @param piece Source curve or externally fitted piece.
 * @param index Zero-based source index.
 * @param total Number of source pieces.
 * @param options Writer precision callbacks.
 * @return Owned analytic entity, spline or refusal.
 */
DxfResult<DxfShape> DxfPath::ExactPiece(
    const SketchSegment& piece,
    std::size_t          index,
    std::size_t          total,
    const DxfOptions&    options) {
    if (auto refusal = AdmitPiece(piece, index, total)) {
        return std::move(*refusal);
    }
    return Convert(piece, index, total, options);
}

/**
 * @brief Looks for a complete circle or ellipse without sampling or fitting.
 * @param path Borrowed source geometry.
 * @param closed False skips recognition and admission.
 * @param options Writer style and encoding.
 * @return Single entity, empty optional for no match, or refusal.
 */
DxfResult<std::optional<DxfShape>> DxfPath::RecognizedPath(
    std::span<const SketchSegment> path,
    bool                           closed,
    const DxfOptions&              options) {
    if (!closed) {
        return std::optional<DxfShape>{};
    }
    if (auto refusal = AdmitPath(path, options)) {
        return std::move(*refusal);
    }
    return Recognize(path, options);
}

/**
 * @brief Converts all pieces atomically and retains source order.
 * @param path Sketch pieces borrowed until return.
 * @param closed Allows recognition and closing a continuous polyline.
 * @param options Precision and style. Fit free-form curves before requesting ARCS.
 * @return Owned geometry or the first refusal, without partial output.
 */
DxfResult<std::vector<DxfShape>>
DxfPath::PathShapes(std::span<const SketchSegment> path, bool closed, const DxfOptions& options) {
    if (auto refusal = AdmitPath(path, options)) {
        return std::move(*refusal);
    }

    std::vector<DxfShape> shapes;
    if (closed) {
        auto match = Recognize(path, options);
        if (auto* error = std::get_if<DxfRefusal>(&match)) {
            return std::move(*error);
        }
        if (auto& shape = std::get<std::optional<DxfShape>>(match)) {
            shapes.emplace_back(std::move(*shape));
            return shapes;
        }
    }

    if (options.style_ == DxfStyle::POLYLINE) {
        return Detail::DxfRuns(path, closed, options);
    }
    if (options.style_ == DxfStyle::ARCS && std::ranges::any_of(path, [](const auto& p) {
            return !std::holds_alternative<PlanarLine>(p) &&
                   !std::holds_alternative<CircularArc>(p);
        })) {
        return DxfRefusal{{}, "free-form arc fitting must precede exact conversion"};
    }

    shapes.reserve(path.size());
    for (std::size_t i = 0; i < path.size(); ++i) {
        auto shape = Convert(path[i], i, path.size(), options);
        if (auto* error = std::get_if<DxfRefusal>(&shape)) {
            return std::move(*error);
        }
        shapes.emplace_back(std::move(std::get<DxfShape>(shape)));
    }
    return shapes;
}

}
