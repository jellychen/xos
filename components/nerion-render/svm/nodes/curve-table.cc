/**
 * @file curve-table.cc
 * @brief Prepare the editable curve mapping for forward shading and traced hits.
 */

#include "curve-table.h"
#include "../../scene/image-sampler.h"

#include <glm/geometric.hpp>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief The end samples belong to both the lookup grid and its linear tails.
 */
constexpr unsigned kSteps = CurveTable::kIntervals;
constexpr unsigned kWidth = kSteps + 1;
using Samples             = std::array<glm::vec4, kWidth>;

/**
 * @brief One knot's incoming and outgoing Bezier control positions.
 */
struct CurveTangents {
    /**
     * @brief Handle toward the preceding knot.
     */
    glm::vec2 incoming_;

    /**
     * @brief Handle toward the following knot.
     */
    glm::vec2 outgoing_;
};

/**
 * @brief Fit a tangent to the normalized chords on either side of a knot.
 * @param prev Left neighbor, reflected at the beginning of the curve.
 * @param point Current point.
 * @param next Right neighbor, reflected at the end of the curve.
 * @param mode Handle type of the current point.
 * @param interior Whether both original neighbors exist.
 * @return Tangent endpoints before overlap correction.
 */
CurveTangents
FitTangent(glm::vec2 prev, glm::vec2 point, glm::vec2 next, CurveHandle mode, bool interior) {
    const auto before = point - prev, after = next - point;
    if (mode == CurveHandle::VECTOR) {
        return {point - before * (1.f / 3.f), point + after * (1.f / 3.f)};
    }

    /*
     * Scale the common bisector independently on each chord. Blender's
     * automatic handles span the chord length divided by 2.5614.
     */
    const auto distance = [](glm::vec2 delta) {
        const auto length = glm::length(delta);
        return length == 0.f ? 1.f : length;
    };
    const auto a = distance(before), b = distance(after);
    const auto axis   = before / a + after / b;
    const auto length = glm::length(axis) * 2.5614f;
    if (length == 0.f) {
        return {point, point};
    }
    CurveTangents result{point - axis * (a / length), point + axis * (b / length)};
    if (mode == CurveHandle::AUTO_CLAMPED && interior) {
        /*
         * A local maximum, minimum or plateau needs a horizontal
         * tangent. On a monotone span cap each side independently.
         */
        if ((before.y >= 0.f && after.y <= 0.f) || (before.y <= 0.f && after.y >= 0.f)) {
            result.incoming_.y = result.outgoing_.y = point.y;
        } else {
            result.incoming_.y = std::clamp(
                result.incoming_.y, std::min(prev.y, point.y), std::max(prev.y, point.y));
            result.outgoing_.y = std::clamp(
                result.outgoing_.y, std::min(point.y, next.y), std::max(point.y, next.y));
        }
    }
    return result;
}

/**
 * @brief Aim an unbounded automatic endpoint at the nearest interior handle.
 * @param end First or last authored point.
 * @param neighbor Closest handle of the next or previous point.
 * @param inner Handle that controls the interior chord.
 * @param outer Reflected handle that determines the exterior slope.
 */
void AlignEndpoint(glm::vec2 end, glm::vec2 neighbor, glm::vec2& inner, glm::vec2& outer) {
    const auto  ray    = neighbor - end;
    const float length = glm::length(ray);
    if (length > std::numeric_limits<float>::epsilon()) {
        const auto offset = ray * (glm::length(inner - end) / length);
        inner             = end + offset;
        outer             = end - offset;
    }
}

/**
 * @brief Resolve mixed handle types and avoid overlapping control polygons.
 * @param points Strictly ordered authored knots.
 * @param modes Per-point modes or an empty span for the vector-only fast path.
 * @return One pair per knot, empty when the chord formula is sufficient.
 */
std::vector<CurveTangents> BuildTangents(
    std::span<const glm::vec2>   points,
    std::span<const CurveHandle> modes) {
    if (modes.empty()) {
        return {};
    }
    std::vector<CurveTangents> tangents;
    tangents.reserve(points.size());
    const auto last = points.size() - 1;
    for (std::size_t i = 0; i <= last; ++i) {
        const auto prev = i == 0 ? 2.f * points[i] - points[i + 1] : points[i - 1];
        const auto next = i == last ? 2.f * points[i] - points[i - 1] : points[i + 1];
        tangents.push_back(FitTangent(prev, points[i], next, modes[i], i != 0 && i != last));
    }

    /*
     * Ordinary automatic handles at open ends point toward the nearest
     * handle. Clamped automatic ends keep the reflected chord direction.
     */
    if (last > 1 && modes.front() == CurveHandle::AUTO) {
        auto neighbor = tangents[1].incoming_;
        neighbor.x    = std::max(neighbor.x, points.front().x);
        auto& pair    = tangents.front();
        AlignEndpoint(points.front(), neighbor, pair.outgoing_, pair.incoming_);
    }
    if (last > 1 && modes.back() == CurveHandle::AUTO) {
        auto neighbor = tangents[last - 1].outgoing_;
        neighbor.x    = std::min(neighbor.x, points.back().x);
        auto& pair    = tangents.back();
        AlignEndpoint(points.back(), neighbor, pair.incoming_, pair.outgoing_);
    }

    /*
     * Shorten both handles by the same ratio only if they would cross in
     * X. This preserves the endpoint slopes while keeping X monotone.
     */
    for (std::size_t i = 1; i <= last; ++i) {
        auto&      left  = tangents[i - 1].outgoing_;
        auto&      right = tangents[i].incoming_;
        const auto a = left - points[i - 1], b = right - points[i];
        const auto reach = std::abs(a.x) + std::abs(b.x);
        const auto width = points[i].x - points[i - 1].x;
        if (reach > width) {
            const auto ratio = width / reach;
            left             = points[i - 1] + a * ratio;
            right            = points[i] + b * ratio;
        }
    }
    return tangents;
}

/**
 * @brief Compute the tangent of the reflected outer vector handle.
 * @param end First or last knot.
 * @param inner Neighbor of the endpoint.
 * @return Finite slope of the unbounded segment.
 */
float Tangent(glm::vec2 end, glm::vec2 inner) noexcept {
    const auto handle = end + ((2.f * end - inner) - end) * (1.f / 3.f);
    const auto delta  = handle - end;
    return delta.x == 0.f ? (inner.y - end.y) / (inner.x - end.x) : delta.y / delta.x;
}

/**
 * @brief Resample one Bezier channel on its independent raster grid.
 * @param points Ordered control vertices.
 * @param tangents Resolved handles, empty for straight segments.
 * @param lane Destination component of each texel.
 * @param range Domain and exterior slopes.
 * @param vertical Signed offsets for vertical handles at either end, zero for ordinary tails.
 * @param samples Full-precision grid retained until the trace mapping is composed.
 * @throws std::domain_error If a generated point is nonfinite.
 */
void Rasterize(
    std::span<const glm::vec2>     points,
    std::span<const CurveTangents> tangents,
    unsigned                       lane,
    glm::vec4                      range,
    glm::vec2                      vertical,
    Samples&                       samples) {
    const auto x = [range](unsigned i) {
        return range.x + (range.y - range.x) * (float(i) / kSteps);
    };
    unsigned   cursor = 0;
    auto       left   = points.front();
    const auto extend = [&](float v, float slope, float jump) {
        const auto offset = v - left.x;
        if (std::abs(offset) < 1.e-6f) {
            return left.y;
        }
        if (jump != 0.f) {
            return left.y + jump;
        }
        return left.y + offset * slope;
    };
    while (cursor < kWidth && x(cursor) < left.x) {
        samples[cursor][lane] = extend(x(cursor), range.z, vertical.x);
        ++cursor;
    }

    /*
     * Advance the two cubic coordinates in 31 equal steps to retain the rounding at half-texel
     * boundaries. Consume each chord immediately without a temporary mesh.
     */
    constexpr float kDivisions = 31.f;
    for (std::size_t i = 1; i < points.size() && cursor < kWidth; ++i) {
        const auto a = points[i - 1], b = points[i];
        const auto third     = (b - a) * (1.f / 3.f);
        const auto p         = tangents.empty() ? a + third : tangents[i - 1].outgoing_;
        const auto q         = tangents.empty() ? b - third : tangents[i].incoming_;
        const auto linear    = 3.f * (p - a) / kDivisions;
        const auto quadratic = 3.f * (a - 2.f * p + q) / (kDivisions * kDivisions);
        const auto cubic     = (b - a + 3.f * (p - q)) / (kDivisions * kDivisions * kDivisions);
        auto       step      = linear + quadratic + cubic;
        auto       delta     = 2.f * quadratic + 6.f * cubic;
        const auto change    = 6.f * cubic;
        auto       right     = a;
        for (unsigned j = 0; j <= 31 && cursor < kWidth; ++j) {
            if (!std::isfinite(right.x) || !std::isfinite(right.y)) {
                throw std::domain_error("Nonfinite curve subdivision");
            }
            while (cursor < kWidth && x(cursor) < right.x) {
                const auto width  = right.x - left.x;
                const auto weight = width > std::numeric_limits<float>::epsilon()
                                        ? (right.x - x(cursor)) / width
                                        : 0.f;

                /*
                 * Round the weighted terms separately before adding them. Contracting
                 * either side can flip a midpoint when uploading binary16 texels.
                 */
                const float first     = weight * left.y;
                const float second    = (1.f - weight) * right.y;
                samples[cursor][lane] = first + second;
                ++cursor;
            }
            left = right;
            right += step;
            step += delta;
            delta += change;
        }
    }
    for (; cursor < kWidth; ++cursor) {
        samples[cursor][lane] = extend(x(cursor), range.w, vertical.y);
    }
}

/**
 * @brief Interpolate a channel before converting its values to half precision.
 * @param samples Per-channel mapping grid.
 * @param range Domain and exterior slopes.
 * @param vertical Signed offsets if the endpoint tangents are vertical.
 * @param lane Selected grid component.
 * @param value Original input or combined curve result.
 * @return Extended channel value at the requested coordinate.
 */
float Interpolate(
    const Samples& samples,
    glm::vec4      range,
    glm::vec2      vertical,
    unsigned       lane,
    float          value) noexcept {
    if (value <= range.x) {
        if (vertical.x != 0.f && value < range.x) {
            return samples.front()[lane] + vertical.x;
        }
        return samples.front()[lane] + (value - range.x) * range.z;
    }
    if (value >= range.y) {
        if (vertical.y != 0.f && value > range.y) {
            return samples.back()[lane] + vertical.y;
        }
        return samples.back()[lane] + (value - range.y) * range.w;
    }
    const float v = (value - range.x) * (kSteps / (range.y - range.x));
    const auto  i = std::min(static_cast<unsigned>(v), kSteps - 1);
    const auto  t = v - float(i);
    return (1.f - t) * samples[i][lane] + t * samples[i + 1][lane];
}

/**
 * @brief Decide whether the short analytic expression preserves every corner on both grids.
 * @param curves Authoring control points.
 * @param table Prepared channel domains and common trace interval.
 * @return True when a sampled trace mapping is needed.
 */
bool NeedsTraceGrid(const ShaderNode::Curves& curves, const CurveTable& table) noexcept {
    if (table.horizontal_ ||
        std::ranges::any_of(curves.handles_, [](const auto& modes) { return !modes.empty(); })) {
        return true;
    }
    const auto onGrid = [](float x) { return x == std::floor(x); };
    for (unsigned lane = 0; lane < curves.size(); ++lane) {
        const auto& points = curves[lane];
        const auto  range  = table.ranges_[lane];

        /*
         * Composition can move a bend between two traced samples even
         * when both original sets of control points are aligned.
         */
        if (points.size() > 5 || (lane != 3 && points.size() > 2 && !curves[3].empty())) {
            return true;
        }
        for (std::size_t i = 1; i + 1 < points.size(); ++i) {
            const auto x = points[i].x;
            if (!onGrid((x - range.x) * (kSteps / (range.y - range.x))) ||
                !onGrid((x - table.trace_grid_.x) * table.trace_grid_.y)) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Pack a composed float table for portable nearest-texel SVM reads.
 * @param table Destination texture and component scales.
 * @param values Combined mapping over the common domain.
 * @param channels One scalar component or three color or vector components.
 * @throws std::domain_error For nonfinite mapped values.
 */
void PackTrace(CurveTable& table, const Samples& values, unsigned channels) {
    std::vector<std::uint16_t> texels(8 * kWidth);
    for (unsigned lane = 0; lane < channels; ++lane) {
        float peak = 0.f;
        for (const auto v : values) {
            if (!std::isfinite(v[lane])) {
                throw std::domain_error("Nonfinite traced curve sample");
            }
            peak = std::max(peak, std::abs(v[lane]));
        }

        /*
         * The same texture format is available on all compute devices.
         * The second row recovers the low bits before interpolation.
         */
        const float scale        = peak > 65504.f ? std::exp2(float(std::ilogb(peak) - 14)) : 1.f;
        table.trace_scale_[lane] = scale;
        for (unsigned i = 0; i < kWidth; ++i) {
            const float v                   = values[i][lane] / scale;
            const auto  high                = glm::packHalf1x16(v);
            const float error               = v - glm::unpackHalf1x16(high);
            texels[4 * i + lane]            = high;
            texels[4 * (i + kWidth) + lane] = glm::packHalf1x16(error * CurveTable::kResidualScale);
        }
    }
    TextureSampling nearest;
    nearest.magnification_ = nearest.minification_ = TextureSampling::Filter::NEAREST;
    table.trace_image_ = Texture::FromRgba16f({kWidth, 2}, std::move(texels), nearest);
}

/**
 * @brief Round an uploaded texture sample to nearest with ties to even.
 * @param v Finite scene-linear coordinate clamped to the representable range.
 * @return Binary16 texel bits.
 */
std::uint16_t TextureHalf(float v) noexcept {
    auto word = glm::packHalf1x16(v);
    if ((word & 1u) != 0u) {
        const auto middle = 0.5f * (glm::unpackHalf1x16(word) + glm::unpackHalf1x16(word - 1));
        if (v == middle) {
            --word;
        }
    }
    return word;
}

/**
 * @brief Encode one endpoint for the out-of-range branch of a single texture lookup.
 * @param dst Four binary16 components in the second texture row.
 * @param value Stored ordinate of the first or last curve sample.
 * @param slope Exterior slope per normalized unit of input.
 * @throws std::domain_error If magnifying the slope into normalized units overflows.
 */
void StoreEndpoint(std::uint16_t* dst, std::uint16_t value, float slope) {
    if (!std::isfinite(slope)) {
        throw std::domain_error("Invalid normalized curve slope");
    }

    /*
     * Keep the slope near one so shallow and steep handles have the same
     * relative precision. The exponent is exact even in a half-float texel.
     */
    const int  exponent = slope == 0.f ? 0 : std::ilogb(slope);
    const auto unit     = std::ldexp(slope, -exponent);
    dst[0]              = value;
    dst[1]              = TextureHalf(unit);
    dst[2] = TextureHalf((unit - glm::unpackHalf1x16(dst[1])) * CurveTable::kResidualScale);
    dst[3] = TextureHalf(float(exponent));
}

}  // namespace

/**
 * @brief Evaluate the segment at a coordinate using the nearest segment on either tail.
 * @param points Strictly ordered control points.
 * @param x Unbounded coordinate.
 * @return Piecewise linear value or the original input on an empty channel.
 */
float EvaluateCurve(std::span<const glm::vec2> points, float x) noexcept {
    if (points.empty()) {
        return x;
    }
    const auto next = std::upper_bound(
        points.begin(), points.end(), x, [](float v, const glm::vec2& p) { return v < p.x; });
    const auto i = std::clamp<std::size_t>(next - points.begin(), 1, points.size() - 1);
    const auto a = points[i - 1], b = points[i];
    return a.y + (x - a.x) * (b.y - a.y) / (b.x - a.x);
}

/**
 * @brief Freeze independent forward channels and compose the shared traced grid.
 * @param curves Active control points, ordered and validated by the node pool.
 * @param vector Start XYZ samples in the signed unit interval.
 * @param rgb Apply the combined mapping before the three color channels.
 * @throws std::domain_error If the mapping cannot be represented by finite samples.
 */
CurveTable::CurveTable(const ShaderNode::Curves& curves, bool vector, bool rgb) {
    horizontal_                         = curves.extension_ == CurveExtension::HORIZONTAL;
    const auto                 channels = vector || rgb ? 3u : 1u;
    const auto                 count    = rgb ? 4u : channels;
    Samples                    samples{};
    std::array<glm::vec2, 4>   vertical{};
    std::vector<std::uint16_t> texels(kWidth * 8);
    float                      lo = std::numeric_limits<float>::infinity(), hi = -lo;
    for (unsigned lane = 0; lane < count; ++lane) {
        const std::array           defaults{glm::vec2{vector ? -1.f : 0.f}, glm::vec2{1.f}};
        std::span<const glm::vec2> points = curves[lane];
        auto&                      range  = ranges_[lane];
        range                             = {defaults.front().x, 1.f, 1.f, 1.f};

        /*
         * Horizontal extension also bounds otherwise unedited channels.
         * Give them the identity line in the corresponding editor domain.
         */
        if (points.empty() && horizontal_) {
            points = defaults;
        }
        if (points.empty()) {
            lo = std::min(lo, range.x);
            hi = std::max(hi, range.y);
            continue;
        }

        /*
         * The trace domain is the union of actual knots. Each forward
         * sampler additionally covers its default editing interval.
         */
        lo                  = std::min(lo, points.front().x);
        hi                  = std::max(hi, points.back().x);
        range.x             = std::min(range.x, points.front().x);
        range.y             = std::max(range.y, points.back().x);
        const auto tangents = BuildTangents(points, curves.handles_[lane]);
        if (horizontal_) {
            range.z = range.w = 0.f;
        } else if (tangents.empty()) {
            range.z = Tangent(points[0], points[1]);
            range.w = Tangent(points.back(), points[points.size() - 2]);
        } else {
            /*
             * A vertical end handle has two different conventions in Blender.
             * Baking or composing the grid adds a signed fixed displacement.
             * Live shading beyond the grid uses a large normalized derivative.
             */
            const auto slope = [&](glm::vec2 delta, float& jump) {
                if (delta.x != 0.f) {
                    return delta.y / delta.x;
                }
                jump = std::copysign(10000.f, delta.y);
                return 1.e8f / (range.y - range.x);
            };
            range.z = slope(tangents.front().incoming_ - points.front(), vertical[lane].x);
            range.w = slope(tangents.back().outgoing_ - points.back(), vertical[lane].y);
        }
        if (!std::isfinite(range.y - range.x) || !std::isfinite(range.z) ||
            !std::isfinite(range.w)) {
            throw std::domain_error("Invalid curve extent or endpoint slope");
        }
        Rasterize(points, tangents, lane, range, vertical[lane], samples);
        for (unsigned i = 0; i <= kSteps; ++i) {
            const float v = samples[i][lane];
            if (!std::isfinite(v)) {
                throw std::domain_error("Nonfinite curve mapping");
            }
            texels[4 * i + lane] = TextureHalf(std::clamp(v, -65504.f, 65504.f));
        }

        /*
         * One fetch returns either the interpolant or a complete tail
         * record. Signed HDR values never pass through a saturation step.
         */
        auto*      tail  = texels.data() + 4 * kWidth + 8 * lane;
        const auto width = range.y - range.x;
        StoreEndpoint(tail, texels[lane], width * range.z);
        StoreEndpoint(tail + 4, texels[4 * kSteps + lane], width * range.w);
    }
    image_      = Texture::FromRgba16f({kWidth, 2}, std::move(texels), TextureSampling{});
    trace_grid_ = {lo, kSteps / (hi - lo)};
    if (!std::isfinite(trace_grid_.y) || trace_grid_.y <= 0.f) {
        throw std::domain_error("Invalid curve sampling interval");
    }
    if (!NeedsTraceGrid(curves, *this)) {
        return;
    }

    /*
     * Compose RGB at the grid points, before filtering the final result.
     * Sampling the individual functions at each hit rounds different knees.
     */
    Samples    composed{};
    const auto channel = [&](unsigned lane, float v) {
        return curves.Maps(lane) ? Interpolate(samples, ranges_[lane], vertical[lane], lane, v) : v;
    };
    for (unsigned i = 0; i < kWidth; ++i) {
        const auto x     = lo + (hi - lo) * (float(i) / kSteps);
        const auto input = rgb ? channel(3, x) : x;
        for (unsigned lane = 0; lane < channels; ++lane) {
            composed[i][lane] = channel(lane, input);
        }
    }
    PackTrace(*this, composed, channels);
}

/**
 * @brief Evaluate the same pair of trace texels used by a hit program.
 * @param lane Scalar, XYZ or RGB channel.
 * @param value Coordinate before composition.
 * @return Interpolated or extended mapping for a prepared trace table.
 */
float CurveTable::SampleTrace(unsigned lane, float value) const noexcept {
    if (!std::isfinite(value)) {
        return value;
    }
    const auto bytes = trace_image_->PixelBytes();
    const auto read  = [&](unsigned i) {
        std::uint16_t word;
        std::memcpy(&word, bytes.data() + (4 * i + lane) * sizeof(word), sizeof(word));
        return glm::unpackHalf1x16(word);
    };
    const auto  cell     = [&](unsigned i) { return read(i) + read(i + kWidth) / kResidualScale; };
    const float position = (value - trace_grid_.x) * trace_grid_.y;
    const float t        = horizontal_ ? std::clamp(position, 0.f, float(kSteps)) : position;
    const auto  i        = static_cast<unsigned>(std::clamp(t, 0.f, float(kSteps - 1)));
    const auto  a        = cell(i);
    return (a + (cell(i + 1) - a) * (t - float(i))) * trace_scale_[lane];
}

/**
 * @brief Apply the same centered texture filter as a live forward program.
 * @param lane Index of the mapped scalar, XYZ, RGB or combined channel.
 * @param value Coordinate in the authored domain.
 * @return Sampled value including both linear extensions.
 */
float CurveTable::Sample(unsigned lane, float value) const noexcept {
    const auto range = ranges_[lane];
    const auto u     = (value - range.x) / (range.y - range.x);
    return ReadCurve(*image_, lane, u);
}

/**
 * @brief Execute the one-read forward curve operation on a CPU shading point.
 * @param table Two-row RGBA16F texture with clamp and linear filtering.
 * @param lane Curve component selected by the instruction.
 * @param position Unbounded normalized input.
 * @return Interior interpolant or linear extrapolation from a stored endpoint.
 */
float ReadCurve(const Texture& table, unsigned lane, float position) noexcept {
    if (!std::isfinite(position) || lane >= 4) {
        return position;
    }
    const auto  distance = position - std::clamp(position, 0.f, 1.f);
    const bool  exterior = distance != 0.f;
    const float texel = exterior ? float(2 * lane + unsigned(position > 1.f)) : position * kSteps;
    const glm::vec2 uv{(texel + 0.5f) / kWidth, exterior ? 0.75f : 0.25f};
    const auto      rgba = SampleProjectedImage(table, uv, table.Sampling(), true, false);
    if (exterior) {
        const auto slope = std::ldexp(rgba.y + rgba.z / CurveTable::kResidualScale, int(rgba.w));
        return rgba.x + distance * slope;
    }
    return lane == 3 ? glm::unpackHalf1x16(glm::packHalf1x16(rgba.w)) : rgba[lane];
}

}  // namespace XOS::Nerion::Detail
