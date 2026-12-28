/**
 * @file ies-signals.cc
 * @brief Compile measured light distributions for arbitrary hit-dependent directions.
 */

#include "ies-signals.h"
#include "view-compiler.h"
#include "../scene/ies-profile.h"
#include "../scene/texture.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Scale the residual away from the binary16 subnormal range before upload.
 */
constexpr float kResidualScale = 4096.f;

/**
 * @brief Two cubic filters amplify peak values below 1024 by at most 1.25 squared.
 */
constexpr float kIntensityRange = 2048.f;

/**
 * @brief Encode a coefficient or angle as the sum of two scaled binary16 components.
 * @param value Angular bound in radians or normalized polynomial coefficient.
 * @param high Nearest binary16 approximation.
 * @param low Scaled signed error of the first approximation.
 */
void Split(float value, std::uint16_t& high, std::uint16_t& low) noexcept {
    high = glm::packHalf1x16(value);
    low  = glm::packHalf1x16((value - glm::unpackHalf1x16(high)) * kResidualScale);
}

/**
 * @brief Store a compact row or column of consecutive interval boundaries.
 * @param pixels Coefficient texture including its first row and column.
 * @param axis Original angles and additive intensity offsets.
 * @param stride Distance between interval records in texels.
 */
void StoreBounds(
    std::vector<std::uint16_t>&                       pixels,
    const std::vector<std::pair<float, std::size_t>>& axis,
    std::size_t                                       stride) {
    for (std::size_t i = 1; i < axis.size(); ++i) {
        auto* entry = pixels.data() + 4 * i * stride;
        Split(axis[i - 1].first, entry[0], entry[1]);
        Split(axis[i].first, entry[2], entry[3]);
    }
}

}  // namespace

/**
 * @brief Evaluate one signed cubic grid with level-zero, unfiltered table reads.
 * @param table Original coefficient image resolved through the material views.
 * @param azimuth Horizontal angle in radians.
 * @param polar Vertical angle in radians.
 * @return Normalized nonnegative intensity or zero for a missing coefficient pair.
 */
float ReadPhotometry(const Texture& table, float azimuth, float polar) noexcept {
    const auto& size = table.GetImage().size_;
    if (!table.IsRgba16f() || (size.width_ != 2 && size.width_ < 5) || size.height_ < 3 ||
        size.height_ % 2 == 0) {
        return 0.f;
    }
    const auto bytes = table.PixelBytes();
    const auto read  = [&](unsigned x, unsigned y) {
        std::array<std::uint16_t, 4> p;
        const auto                   offset = std::size_t(y) * size.width_ + x;
        std::memcpy(p.data(), bytes.data() + offset * sizeof(p), sizeof(p));
        return glm::vec4{
            glm::unpackHalf1x16(p[0]),
            glm::unpackHalf1x16(p[1]),
            glm::unpackHalf1x16(p[2]),
            glm::unpackHalf1x16(p[3])};
    };

    /*
     * Exact knots use the lower interval, including the seam of a closed grid.
     * Zero-width intervals can arise if consecutive knots round to one value.
     */
    const auto locate = [&](unsigned count, float angle, bool vertical) {
        unsigned   lo = 0, hi = count - 1;
        const auto bounds = [&](unsigned index) {
            const auto v = vertical ? read(0, index + 1) : read(index + 1, 0);
            return glm::vec2{v.x, v.z} + glm::vec2{v.y, v.w} / kResidualScale;
        };
        while (lo < hi) {
            const auto mid = lo + (hi - lo) / 2;
            if (angle > bounds(mid).y) {
                lo = mid + 1;
            } else {
                hi = mid;
            }
        }
        const auto span = bounds(lo);
        return std::pair{
            lo, span.y > span.x ? std::clamp((angle - span.x) / (span.y - span.x), 0.f, 1.f) : 0.f};
    };
    const auto [iy, ty] = locate(unsigned(size.height_) / 2, polar, true);
    const auto sample   = [&](unsigned col) {
        const auto row = 2 * iy + 1;
        const auto q   = read(col, row) + read(col, row + 1) / kResidualScale;
        return q.x + ty * (q.y + ty * (q.z + ty * q.w));
    };
    if (size.width_ == 2) {
        return std::max(0.f, sample(1)) / kIntensityRange;
    }
    const auto [ix, tx] = locate(unsigned(size.width_) - 4, azimuth, false);
    const auto a = sample(ix + 1), b = sample(ix + 2), c = sample(ix + 3), d = sample(ix + 4);
    const auto slope = 0.5f * (c - a), delta = c - b;
    const auto bend  = 0.5f * (d - b) + slope - 2.f * delta;
    const auto value = b + tx * (slope + tx * (delta - slope + (tx - 1.f) * bend));
    return std::max(0.f, value) / kIntensityRange;
}

/**
 * @brief Evaluate a live direction on the original photometric grid, without UV baking.
 * @param profile Immutable measured distribution shared between the two render modes.
 * @param direction Register or literal components in the photometric coordinate system.
 * @return Nonnegative radiometric intensity. Unmeasured and zero directions return zero.
 * @throws std::domain_error For an oversized table or an unrepresentable program.
 */
SvmValue ViewCompiler::Photometry(const IesProfile& profile, const SvmChannels& direction) {
    const auto& azimuth = profile.azimuth_;
    const auto& polar   = profile.polar_;
    const auto  axial   = azimuth.size() == 2 && azimuth.front().second == azimuth.back().second;
    auto&       table   = *profile.table_;

    /*
     * The first row and column hold interval endpoints. Each vertical cubic
     * occupies a pair of rows. An axial distribution needs just one column
     * of coefficients. Preserve the original open azimuth boundary even then.
     */
    std::call_once(table.ready_, [&] {
        const std::size_t width  = axial ? 2 : azimuth.size() + 3;
        const std::size_t height = 2 * (polar.size() - 1) + 1;
        constexpr auto    kLimit = std::size_t(std::numeric_limits<int>::max());
        if (width > kLimit || height > kLimit || width > kLimit / height) {
            throw std::domain_error("IES angular table exceeds supported texture dimensions");
        }
        std::vector<std::uint16_t> pixels(width * height * 4);
        StoreBounds(pixels, azimuth, 1);
        StoreBounds(pixels, polar, width);
        const auto x = profile.PaddedOffsets(false);
        const auto y = profile.PaddedOffsets(true);

        /*
         * Limit coefficients to the binary16 normal range even for HDR
         * measurements. Power-of-two scaling preserves the original mantissa.
         */
        float peak = 0.f;
        for (const auto value : profile.intensity_) {
            peak = std::max(peak, std::abs(value));
        }
        if (peak > 0.f) {
            table.scale_ = std::scalbn(1.f, std::max(-126, std::ilogb(peak) - 9));
        }
        for (std::size_t col = 1; col < width; ++col) {
            const auto value = [&](std::size_t j) {
                return profile.intensity_[x[col - 1] + y[j]] / table.scale_;
            };
            for (std::size_t row = 0; row + 1 < polar.size(); ++row) {
                const auto a = value(row), b = value(row + 1), c = value(row + 2),
                           d           = value(row + 3);
                const auto       slope = 0.5f * (c - a);
                const auto       bend  = 0.5f * (d - b) + slope - 2.f * (c - b);
                const std::array coefficients{b, slope, (c - b) - slope - bend, bend};
                auto*            high = pixels.data() + 4 * ((2 * row + 1) * width + col);
                for (std::size_t i = 0; i < 4; ++i) {
                    Split(coefficients[i], high[i], high[4 * width + i]);
                }
            }
        }
        TextureSampling sampler;
        sampler.magnification_ = sampler.minification_ = TextureSampling::Filter::NEAREST;
        table.image_ = Texture::FromRgba16f({int(width), int(height)}, std::move(pixels), sampler);
    });

    /*
     * Scale before normalization to handle non-unit vectors without squaring
     * an arbitrarily large coordinate. Evaluate the half-open coverage mask
     * independently of the clamped interpolation domain.
     */
    const auto slot = ImageIndex(table.image_);
    auto       peak = compiler_.Emit(SvmOp::ABSOLUTE, direction[0]);
    for (unsigned i = 1; i < 3; ++i) {
        peak = compiler_.Emit(SvmOp::MAXIMUM, peak, compiler_.Emit(SvmOp::ABSOLUTE, direction[i]));
    }
    SvmChannels scaled;
    for (unsigned i = 0; i < 3; ++i) {
        scaled[i] = compiler_.Emit(SvmOp::DIVIDE, direction[i], peak);
    }

    /*
     * Azimuth is invariant under the common positive normalization factor.
     * Only the polar cosine requires a unit vector. Unused lanes are pruned.
     */
    const auto ray = compiler_.Vector("NORMALIZE", scaled, {}, {}, 0.f);
    const auto u   = compiler_.Emit(
        SvmOp::ADD,
        compiler_.Emit(SvmOp::ARCTAN2, scaled[0], scaled[1]),
        std::numbers::pi_v<float>);
    const auto v = compiler_.Emit(SvmOp::ARCCOSINE, compiler_.Emit(SvmOp::SUBTRACT, 0.f, ray[2]));
    auto       valid = compiler_.Emit(SvmOp::GREATER_THAN, peak, 0.f);
    const auto clip  = [&](SvmValue angle, const auto& axis, float end) {
        const auto low = axis.front().first, high = axis.back().first;
        const auto inside = compiler_.Emit(SvmOp::LESS_THAN, angle, high);
        valid             = compiler_.Emit(SvmOp::MULTIPLY, valid, inside);
        if (low > 0.f) {
            const auto below = compiler_.Emit(SvmOp::LESS_THAN, angle, low);
            valid =
                compiler_.Emit(SvmOp::MULTIPLY, valid, compiler_.Emit(SvmOp::SUBTRACT, 1.f, below));
            angle = compiler_.Emit(SvmOp::MAXIMUM, low, angle);
        }

        /*
         * Both inverse trigonometric functions already bound the full
         * domain. Only partial measurements require extra clamp rows.
         */
        return high < end ? compiler_.Emit(SvmOp::MINIMUM, high, angle) : angle;
    };
    const auto horizontal = clip(u, azimuth, 2.f * std::numbers::pi_v<float>);
    const auto vertical   = clip(v, polar, std::numbers::pi_v<float>);
    const auto value      = compiler_.Emit(SvmOp::PHOTOMETRY, slot, horizontal, vertical);

    /*
     * Keep the multiplier representable even when the source peak
     * approaches the maximum finite radiance.
     */
    if (table.scale_ > std::numeric_limits<float>::max() / kIntensityRange) {
        const auto scaledValue = compiler_.Emit(SvmOp::MULTIPLY, value, kIntensityRange);
        return compiler_.Emit(
            SvmOp::MULTIPLY, scaledValue, compiler_.Emit(SvmOp::MULTIPLY, valid, table.scale_));
    }
    const auto gain = compiler_.Emit(SvmOp::MULTIPLY, valid, table.scale_ * kIntensityRange);
    return compiler_.Emit(SvmOp::MULTIPLY, value, gain);
}

}  // namespace XOS::Nerion::Detail
