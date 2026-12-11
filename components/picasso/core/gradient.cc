/**
 * @file gradient.cc
 * @brief Gradient stop ownership, extension and premultiplied color interpolation.
 */

#include "gradient.h"
#include "composite.h"
#include "failure.h"

#include "../geometry/gradient-geometry.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief A non-premultiplied word reserved to mark intervals requiring interpolation.
 */
constexpr std::uint32_t kVaryingColor = 1;

/**
 * @brief Checks gradient points and radii against the finite raster domain.
 * @param value Coordinate or radius in device units.
 * @return Whether the value is bounded and finite.
 */
bool IsBounded(double value) noexcept {
    return std::abs(value) <= 1048576.0;
}

/**
 * @brief Validates a premultiplied stop color.
 * @param color Packed ARGB stop.
 * @return Whether each color channel is covered by its alpha.
 */
bool IsPremultiplied(std::uint32_t color) noexcept {
    const unsigned alpha = color >> 24;
    return ((color >> 16) & 255) <= alpha && ((color >> 8) & 255) <= alpha &&
           (color & 255) <= alpha;
}

/**
 * @brief Converts a straight sRGB value to premultiplied ARGB.
 * @param color Straight ARGB color with byte precision.
 * @return Native premultiplied color.
 */
std::uint32_t PremultiplyStop(std::uint32_t color) noexcept {
    return (color & 0xff000000u) | Detail::ScalePixel(color & 0x00ffffffu, color >> 24);
}

/**
 * @brief Interpolates straight sRGB and alpha, then premultiplies before rounding.
 * @param from Color of the preceding stop.
 * @param to Color of the following stop.
 * @param fraction Relative position in [0, 1].
 * @return Native premultiplied color.
 */
std::uint32_t InterpolateStraight(std::uint32_t from, std::uint32_t to, double fraction) noexcept {
    const double  alpha  = std::lerp(double(from >> 24), double(to >> 24), fraction);
    const double  factor = alpha / 255.0;
    std::uint32_t result = static_cast<std::uint32_t>(alpha + 0.5) << 24;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        const double a = (from >> shift) & 255;
        const double b = (to >> shift) & 255;
        result |= static_cast<std::uint32_t>(std::lerp(a, b, fraction) * factor + 0.5) << shift;
    }
    return result;
}

/**
 * @brief Interpolates each premultiplied channel independently.
 * @param from Color of the preceding gradient stop.
 * @param to Color of the following gradient stop.
 * @param fraction Interpolation position in [0, 1].
 * @return Rounded premultiplied ARGB result.
 */
std::uint32_t Interpolate(std::uint32_t from, std::uint32_t to, double fraction) noexcept {
    std::uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const double a = (from >> shift) & 255;
        const double b = (to >> shift) & 255;
        result |= static_cast<std::uint32_t>(std::lerp(a, b, fraction) + 0.5) << shift;
    }
    return result;
}

}

/**
 * @brief Creates a projected gradient with copied stops.
 * @param from Start of the linear axis.
 * @param to End of the linear axis.
 * @param stops Stops to retain.
 * @param extend Extension behavior.
 * @param interpolation Stop format and interpolation method.
 * @return Configured linear gradient.
 */
Gradient Gradient::Linear(
    Point                      from,
    Point                      to,
    std::span<const ColorStop> stops,
    GradientExtend             extend,
    GradientInterpolation      interpolation) {
    return Gradient(Kind::LINEAR, from, to, 0.0, 0.0, stops, extend, interpolation);
}

/**
 * @brief Validates the circles and creates a radial gradient.
 * @param from Initial center.
 * @param fromRadius Initial radius.
 * @param to Final center.
 * @param toRadius Final radius.
 * @param stops Stops to retain.
 * @param extend Extension behavior.
 * @param interpolation Stop format and interpolation method.
 * @return Configured radial gradient.
 */
Gradient Gradient::Radial(
    Point                      from,
    double                     fromRadius,
    Point                      to,
    double                     toRadius,
    std::span<const ColorStop> stops,
    GradientExtend             extend,
    GradientInterpolation      interpolation) {
    if (fromRadius < 0.0 || toRadius < 0.0 || !IsBounded(fromRadius) || !IsBounded(toRadius)) {
        Detail::Fail<std::invalid_argument>("Picasso radial gradient radius out of range");
    }
    return Gradient(Kind::RADIAL, from, to, fromRadius, toRadius, stops, extend, interpolation);
}

/**
 * @brief Creates an angular gradient with a periodic seam.
 * @param center Angular origin.
 * @param startAngle Direction of the zero offset in radians.
 * @param stops Stops to retain.
 * @return Configured conic gradient.
 */
Gradient Gradient::Conic(Point center, double startAngle, std::span<const ColorStop> stops) {
    if (!std::isfinite(startAngle)) {
        Detail::Fail<std::invalid_argument>("Picasso conic gradient angle must be finite");
    }
    return Gradient(
        Kind::CONIC,
        center,
        {},
        std::remainder(startAngle, 2.0 * std::numbers::pi),
        0.0,
        stops,
        GradientExtend::REPEAT);
}

/**
 * @brief Validates coordinates and sorts copied stops without changing coincident stop order.
 * @param kind Gradient geometry.
 * @param from Start point or angular origin.
 * @param to End point.
 * @param first Start radius or angular direction.
 * @param second End radius.
 * @param stops Input stop sequence.
 * @param extend Extension behavior.
 * @param interpolation Stop format and interpolation method.
 */
Gradient::Gradient(
    Kind                       kind,
    Point                      from,
    Point                      to,
    double                     first,
    double                     second,
    std::span<const ColorStop> stops,
    GradientExtend             extend,
    GradientInterpolation      interpolation)
    : kind_(kind),
      extend_(extend),
      from_(from),
      to_(to),
      first_(first),
      second_(second),
      interpolation_(interpolation),
      stops_(stops.begin(), stops.end()) {
    if (!IsBounded(from.x_) || !IsBounded(from.y_) || !IsBounded(to.x_) || !IsBounded(to.y_)) {
        Detail::Fail<std::invalid_argument>("Picasso gradient coordinate out of range");
    }
    for (const auto& stop : stops_) {
        if (!(stop.offset_ >= 0.0 && stop.offset_ <= 1.0) ||
            (interpolation_ == GradientInterpolation::PREMULTIPLIED &&
             !IsPremultiplied(stop.color_))) {
            Detail::Fail<std::invalid_argument>("Picasso gradient stop out of range");
        }
    }
    if (!std::ranges::is_sorted(stops_, {}, &ColorStop::offset_)) {
        std::ranges::stable_sort(stops_, {}, &ColorStop::offset_);
    }
}

/**
 * @brief Prepares pixel runs or a horizontal period with the ordinary color evaluator.
 */
void Gradient::PrepareSamples() {
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    const bool diagonal = kind_ == Kind::LINEAR && from_.x_ != to_.x_ && from_.y_ != to_.y_;
    const bool centered = kind_ == Kind::RADIAL && from_.x_ == to_.x_ && from_.y_ == to_.y_ &&
                          first_ == 0 && second_ > 0;
    if (!to_user_ &&
        (kind_ == Kind::CONIC || ((diagonal || centered) && extend_ == GradientExtend::PAD &&
                                  interpolation_ == GradientInterpolation::PREMULTIPLIED))) {
        PrepareColorRuns();
        return;
    }
    if (kind_ != Kind::LINEAR || from_.y_ != to_.y_ || to_user_ || !horizontal_row_.empty()) {
        return;
    }
    const int left  = static_cast<int>(std::floor(std::min(from_.x_, to_.x_)));
    const int right = static_cast<int>(std::ceil(std::max(from_.x_, to_.x_)));
    if (right - left < 8 || right - left > 4096) {
        return;
    }
    horizontal_left_ = left;
    horizontal_row_.resize(static_cast<std::size_t>(right - left));
    SampleRow({left + 0.5, from_.y_}, horizontal_row_, {}, nullptr);
    horizontal_opaque_ =
        std::ranges::all_of(horizontal_row_, [](std::uint32_t p) { return p >> 24 == 255; });
#endif
}

/**
 * @brief Associates gradient coordinates with the draw's user coordinate system.
 * @param transform Gradient-to-user mapping applied by the Canvas.
 */
void Gradient::SetUserTransform(const Affine& transform) noexcept {
    to_user_ = transform;
}

/**
 * @brief Maps a sample to its gradient position before selecting a color stop interval.
 * @param point Sample point in device units.
 * @return Premultiplied ARGB sample color.
 */
std::uint32_t Gradient::Sample(Point point) const noexcept {
    if (stops_.empty() || !std::isfinite(point.x_) || !std::isfinite(point.y_)) {
        return 0;
    }

    std::size_t next = 0;
    return SamplePosition(Position(point), next);
}

/**
 * @brief Selects the exact geometry mapping for the source kind.
 * @param point Device-space point.
 * @return Unextended sampling parameter.
 */
double Gradient::Position(Point point) const noexcept {
    switch (kind_) {
    case Kind::LINEAR: return Detail::LinearPosition(point, from_, to_);
    case Kind::RADIAL: return Detail::RadialPosition(point, from_, first_, to_, second_);
    case Kind::CONIC:  return Detail::ConicPosition(point, from_, first_);
    }
    return 0.0;
}

/**
 * @brief Reuses the same linear geometry and the currently active interval across one row.
 * @param first First device pixel center.
 * @param pixels Output colors at consecutive centers.
 * @param table Exact-color cells prepared for large spans.
 * @param mapping Optional inverse map into gradient coordinates.
 */
void Gradient::SampleRow(
    Point                          first,
    std::span<std::uint32_t>       pixels,
    std::span<const std::uint32_t> table,
    const Affine*                  mapping) const noexcept {
    if (stops_.empty()) {
        std::ranges::fill(pixels, 0);
        return;
    }
    /*
     * Other parameterizations use the same scalar mapping and interval
     * evaluation as individual samples.
     */
    std::size_t next = 0;
    if (mapping != nullptr) {
        for (std::size_t x = 0; x < pixels.size(); ++x) {
            const auto point = mapping->Map({first.x_ + static_cast<double>(x), first.y_});
            pixels[x]        = SamplePosition(Position(point), next, table);
        }
        return;
    }
#if defined(XOS_PICASSO_COVERAGE_CACHE)
    if (color_runs_ && SampleColorRuns(first, pixels)) {
        return;
    }
#endif
    if (kind_ != Kind::LINEAR) {
        for (std::size_t x = 0; x < pixels.size(); ++x) {
            const auto position = Position({first.x_ + static_cast<double>(x), first.y_});
            pixels[x]           = SamplePosition(position, next, table);
        }
        return;
    }

    /*
     * Avoid incremental position errors at repeat seams and hard stops.
     * Keep the arithmetic of LinearPosition, with shared row constants.
     */
    const double dx      = to_.x_ - from_.x_;
    const double dy      = to_.y_ - from_.y_;
    const double squared = dx * dx + dy * dy;
    if (squared == 0.0) {
        std::ranges::fill(pixels, Sample(first));
        return;
    }
    const double py = first.y_ - from_.y_;
    for (std::size_t x = 0; x < pixels.size(); ++x) {
        const double px = (first.x_ + static_cast<double>(x)) - from_.x_;
        pixels[x]       = SamplePosition((px * dx + py * dy) / squared, next, table);
    }
}

/**
 * @brief Extends the parameter and interpolates within the current color-stop interval.
 * @param position Unextended gradient parameter.
 * @param next Likely index of the first stop strictly after the parameter.
 * @param table Exact-color cells, or an empty span.
 * @return Sampled premultiplied color.
 */
std::uint32_t Gradient::SamplePosition(
    double                         position,
    std::size_t&                   next,
    std::span<const std::uint32_t> table) const noexcept {
    /*
     * Nonfinite results have no valid cone sample. Extension applies only
     * to valid positions on the gradient geometry.
     */
    if (!std::isfinite(position)) {
        return 0;
    }
    switch (extend_) {
    case GradientExtend::NONE:
        if (position < 0.0 || position > 1.0) {
            return 0;
        }
        break;
    case GradientExtend::PAD:     position = std::clamp(position, 0.0, 1.0); break;
    case GradientExtend::REPEAT:  position -= std::floor(position); break;
    case GradientExtend::REFLECT: position = std::abs(std::remainder(position, 2.0)); break;
    }

    if (!table.empty() && position < 1.0) {
        const auto slot  = static_cast<std::size_t>(position * static_cast<double>(table.size()));
        const auto color = table[slot];
        if (color != kVaryingColor) {
            return color;
        }
    }
    return ColorAt(position, next);
}

/**
 * @brief Evaluates the original interpolation between two selected stops.
 * @param position Parameter after extension.
 * @param next Current candidate for the first higher offset.
 * @return Exact rounded sample.
 */
std::uint32_t Gradient::ColorAt(double position, std::size_t& next) const noexcept {
    /*
     * Upper-bound keeps the last stop at a repeated offset on the outgoing side.
     * Interior samples usually stay within the same interval for many pixels.
     */
    if ((next != 0 && position < stops_[next - 1].offset_) ||
        (next != stops_.size() && position >= stops_[next].offset_)) {
        const auto upper = std::upper_bound(
            stops_.begin(), stops_.end(), position, [](double value, const ColorStop& stop) {
                return value < stop.offset_;
            });
        next = static_cast<std::size_t>(upper - stops_.begin());
    }
    const bool straight = interpolation_ == GradientInterpolation::STRAIGHT_SRGB;
    if (next == 0 || next == stops_.size()) {
        const auto color = next == 0 ? stops_.front().color_ : stops_.back().color_;
        return straight ? PremultiplyStop(color) : color;
    }
    const auto&  previous  = stops_[next - 1];
    const auto&  following = stops_[next];
    const double fraction  = (position - previous.offset_) / (following.offset_ - previous.offset_);
    return straight ? InterpolateStraight(previous.color_, following.color_, fraction)
                    : Interpolate(previous.color_, following.color_, fraction);
}

/**
 * @brief Precomputes only entries that have one exact result across the interval.
 * @param table Output slots for a power-of-two number of subdivisions.
 */
void Gradient::BuildColorTable(std::span<std::uint32_t> table) const noexcept {
    if (stops_.empty()) {
        std::ranges::fill(table, 0);
        return;
    }
    /*
     * Inside one stop interval every rounded channel is monotonic. Equal
     * endpoint words therefore prove that the interior has the same color.
     * Cells spanning hard stops use the original interpolation.
     */
    std::size_t next = 0;
    auto        left = ColorAt(0.0, next);
    for (std::size_t i = 0; i < table.size(); ++i) {
        const auto interval = next;
        const auto right =
            ColorAt(static_cast<double>(i + 1) / static_cast<double>(table.size()), next);
        table[i] = interval == next && left == right ? left : kVaryingColor;
        left     = right;
    }
}

}
