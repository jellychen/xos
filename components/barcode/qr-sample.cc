/**
 * @file qr-sample.cc
 * @brief Fits affine and projective sampling grids to QR finder and alignment centers.
 */

#include "qr-support.h"

#if XOS_BARCODE_HAS_QR
#include "qr-sample.h"

#include "qr-decode.h"
#include "qr-layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace XOS::Barcode::Detail {
namespace {

/**
 * @brief Depicts a mapping from normalized symbol coordinates to image pixels.
 */
struct Transform {
    /**
     * @brief Numerator origin, horizontal and vertical basis vectors, and denominator slopes.
     */
    QrPoint origin_;
    QrPoint right_;
    QrPoint down_;
    float   g_ = 0;
    float   h_ = 0;
};

/**
 * @brief Samples an in-bounds position by nearest pixel using half-open pixel cells.
 * @param image Packed source matrix.
 * @param point Floating-point position in the source.
 * @return True if the position is in bounds and dark.
 */
bool IsDark(const BitMatrix& image, QrPoint point) noexcept {
    return point.x_ >= 0 && point.y_ >= 0 && point.x_ < image.Width() &&
           point.y_ < image.Height() &&
           image.Get(static_cast<int>(point.x_), static_cast<int>(point.y_));
}

/**
 * @brief Measures the distance from a finder center to the outer edge along a symbol axis.
 * @param image Packed source matrix.
 * @param center Finder center.
 * @param delta Step along the requested ray, one pixel on the dominant component.
 * @param limit Maximum number of steps to attempt.
 * @return Distance in ray steps or zero if the finder ring was incomplete.
 */
float TraceFinder(const BitMatrix& image, QrPoint center, QrPoint delta, int limit) noexcept {
    bool dark        = true;
    int  transitions = 0;
    for (int step = 1; step <= limit; ++step) {
        const auto point  = center + delta * static_cast<float>(step);
        const bool sample = IsDark(image, point);
        if (sample != dark) {
            dark = sample;
            if (++transitions == 3) {
                return static_cast<float>(step) - 0.5f;
            }
        }
    }
    return 0;
}

/**
 * @brief Estimates module pitch in the direction of another finder.
 * @param image Packed source matrix.
 * @param center Finder center.
 * @param axis Axis direction and length.
 * @param estimate Approximate pitch from the row scanner.
 * @return Measured pitch, with the original estimate as a fallback.
 */
float MeasurePitch(const BitMatrix& image, QrPoint center, QrPoint axis, float estimate) noexcept {
    const float dominant = std::max(std::abs(axis.x_), std::abs(axis.y_));
    const auto  step     = axis * (1 / dominant);
    const int   limit    = static_cast<int>(estimate * 8 + 4);
    const float forward  = TraceFinder(image, center, step, limit);
    const float reverse  = TraceFinder(image, center, step * -1.0f, limit);
    const float pitch    = (forward + reverse) * (std::sqrt(Dot(step, step)) / 7);
    return forward != 0 && reverse != 0 && pitch >= estimate * 0.43f && pitch <= estimate * 1.6f
               ? pitch
               : estimate;
}

/**
 * @brief Applies perspective slopes while holding the three finder centers fixed.
 * @param affine Finder-only mapping.
 * @param g Horizontal denominator slope.
 * @param h Vertical denominator slope.
 * @return Transform with the same three anchors and a non-singular perspective.
 */
Transform WithSlopes(Transform affine, float g, float h) noexcept {
    return {
        affine.origin_,
        affine.right_ + (affine.origin_ + affine.right_) * g,
        affine.down_ + (affine.origin_ + affine.down_) * h,
        g,
        h};
}

/**
 * @brief Evaluates the image position at a normalized module coordinate.
 * @param transform Grid mapping.
 * @param x Normalized horizontal coordinate.
 * @param y Normalized vertical coordinate.
 * @return Projected image point.
 */
QrPoint Project(Transform transform, float x, float y) noexcept {
    return (transform.origin_ + transform.right_ * x + transform.down_ * y) *
           (1 / (1 + transform.g_ * x + transform.h_ * y));
}

/**
 * @brief Fits a mapping that satisfies the three finder positions and one alignment center.
 * @param affine Mapping defined by the finder triangle.
 * @param alignment Measured alignment center in image pixels.
 * @param t Normalized coordinate of that alignment center along both axes.
 * @return A valid perspective mapping or std::nullopt for a singular fit.
 */
std::optional<Transform> FitPerspective(Transform affine, QrPoint alignment, float t) noexcept {
    const auto a = affine.origin_ + affine.right_ - alignment;
    const auto b = affine.origin_ + affine.down_ - alignment;
    const auto delta =
        (alignment - (affine.origin_ + (affine.right_ + affine.down_) * t)) * (1 / t);
    const float determinant = Cross(a, b);
    if (std::abs(determinant) < 1e-4f) {
        return std::nullopt;
    }
    const float g = Cross(delta, b) / determinant;
    const float h = Cross(a, delta) / determinant;
    if (g < -0.8f || h < -0.8f || g + h < -0.8f || g > 2 || h > 2) {
        return std::nullopt;
    }
    return WithSlopes(affine, g, h);
}

/**
 * @brief Samples module centers and sends the grid to the decoder.
 * @tparam Perspective Whether a projective denominator is needed.
 * @param image Binarized source.
 * @param transform Image-space grid mapping.
 * @param dimension Symbol module count along each axis.
 * @param modules Reusable storage for the sampled modules.
 * @return A corrected payload or std::nullopt.
 */
template <bool Perspective>
std::optional<std::string> TryTransform(
    const BitMatrix&        image,
    Transform               transform,
    int                     dimension,
    std::span<std::uint8_t> modules) {
    const float increment = 1.0f / (dimension - 7);
    const auto  dx        = transform.right_ * increment;
    const auto  dy        = transform.down_ * increment;
    const auto  rowZero   = transform.origin_ - (dx + dy) * 3.0f;
    for (int y = 0; y < dimension; ++y) {
        auto  point       = rowZero + dy * static_cast<float>(y);
        float denominator = 1 + ((y - 3) * transform.h_ - 3 * transform.g_) * increment;
        auto* row         = modules.data() + y * dimension;
        for (int x = 0; x < dimension; ++x) {
            auto sample = point;
            if constexpr (Perspective) {
                if (denominator <= 0.05f) {
                    return std::nullopt;
                }
                sample = point * (1 / denominator);
                denominator += transform.g_ * increment;
            }
            if (!(sample.x_ >= 0 && sample.x_ < image.Width() && sample.y_ >= 0 &&
                  sample.y_ < image.Height())) {
                return std::nullopt;
            }
            row[x] = image.Get(static_cast<int>(sample.x_), static_cast<int>(sample.y_));
            point  = point + dx;
        }
    }
    return DecodeQrGrid(modules.first(dimension * dimension), dimension);
}

/**
 * @brief Scores an alignment pattern in its expected image orientation.
 * @param image Binarized source.
 * @param center Candidate alignment center.
 * @param dx One horizontal module in the sampling frame.
 * @param dy One vertical module in the sampling frame.
 * @return Number of mismatches with the five-by-five alignment template.
 */
int ScoreAlignment(const BitMatrix& image, QrPoint center, QrPoint dx, QrPoint dy) noexcept {
    int errors = 0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            const int ring = std::max(std::abs(x), std::abs(y));
            errors += IsDark(image, center + dx * float(x) + dy * float(y)) != (ring != 1);
        }
    }
    return errors;
}

/**
 * @brief Centers an alignment candidate in its one-module dark island.
 * @param image Binarized source.
 * @param center Approximate alignment center.
 * @param axis Direction and scale of one local module.
 * @return Recentered coordinate or the original if no edge was found.
 */
QrPoint CenterAlignment(const BitMatrix& image, QrPoint center, QrPoint axis) noexcept {
    constexpr int kSubdivisions = 12;
    const auto    step          = axis * (1.0f / kSubdivisions);
    int           before        = 1;
    int           after         = 1;
    while (before <= kSubdivisions && IsDark(image, center - step * float(before))) {
        ++before;
    }
    while (after <= kSubdivisions && IsDark(image, center + step * float(after))) {
        ++after;
    }
    return before <= kSubdivisions && after <= kSubdivisions
               ? center + step * (0.5f * (after - before))
               : center;
}

/**
 * @brief Searches for a fourth anchor near its predicted position.
 * @param image Binarized source.
 * @param affine Finder-only mapping.
 * @param prior Initial mapping estimated from finder pitch.
 * @param dimension Symbol dimension in modules.
 * @param modules Scratch grid for retries.
 * @return A decoded perspective-corrected symbol, or std::nullopt.
 */
std::optional<std::string> TryAlignment(
    const BitMatrix&        image,
    Transform               affine,
    Transform               prior,
    int                     dimension,
    std::span<std::uint8_t> modules) {
    const float scale     = 1.0f / (dimension - 7);
    const float t         = 1 - 3 * scale;
    const auto  predicted = Project(prior, t, t);
    const auto  dx        = Project(prior, t + scale, t) - predicted;
    const auto  dy        = Project(prior, t, t + scale) - predicted;
    const float pitch     = std::sqrt(std::min(Dot(dx, dx), Dot(dy, dy)));
    const float step      = std::max(0.5f, pitch * 0.4f);
    // Multiple near-perfect matches can occur in damaged frames. Try the closest first.
    std::array<QrPoint, 6> centers{};
    std::array<float, 6>   ranks{};
    ranks.fill(1e9f);
    const int range = std::clamp(static_cast<int>(dimension * pitch * 0.16f / step), 8, 42);
    for (int y = -range; y <= range; ++y) {
        for (int x = -range; x <= range; ++x) {
            const QrPoint center{predicted.x_ + x * step, predicted.y_ + y * step};
            if (!IsDark(image, center)) {
                continue;
            }
            const int errors = ScoreAlignment(image, center, dx, dy);
            if (errors > 5) {
                continue;
            }
            const float rank = errors + 0.016f * (x * x + y * y);
            // Replace an existing nearby peak rather than filling the retry list with one pattern.
            auto index = static_cast<std::size_t>(
                std::max_element(ranks.begin(), ranks.end()) - ranks.begin());
            for (std::size_t i = 0; i < centers.size(); ++i) {
                const auto offset = centers[i] - center;
                if (ranks[i] < 1e9f && Dot(offset, offset) < pitch * pitch) {
                    index = i;
                    break;
                }
            }
            if (rank < ranks[index]) {
                centers[index] = center;
                ranks[index]   = rank;
            }
        }
    }
    for (std::size_t i = 0; i < centers.size(); ++i) {
        const auto best = std::min_element(ranks.begin(), ranks.end());
        if (*best >= 1e9f) {
            break;
        }
        const auto raw    = centers[best - ranks.begin()];
        *best             = 1e9f;
        const auto center = CenterAlignment(image, CenterAlignment(image, raw, dx), dy);
        for (auto candidate : {center, raw}) {
            if (const auto transform = FitPerspective(affine, candidate, t)) {
                if (auto result = TryTransform<true>(image, *transform, dimension, modules)) {
                    return result;
                }
            }
            // Skip the duplicate when both axis checks kept the initial center.
            if (center.x_ == raw.x_ && center.y_ == raw.y_) {
                break;
            }
        }
    }
    return std::nullopt;
}

}  // namespace

/**
 * @brief Estimates the QR version and samples candidate mappings from the finder geometry.
 * @param image Packed source.
 * @param corner Common finder.
 * @param right First neighboring finder.
 * @param bottom Second neighboring finder.
 * @param approximatePitch Initial pitch in pixels.
 * @return The first verified payload, if any.
 */
std::optional<std::string> SampleQr(
    const BitMatrix& image,
    QrPoint          corner,
    QrPoint          right,
    QrPoint          bottom,
    float            approximatePitch) {
    const auto  horizontal = right - corner;
    const auto  vertical   = bottom - corner;
    const float width      = std::sqrt(Dot(horizontal, horizontal));
    const float height     = std::sqrt(Dot(vertical, vertical));
    const float beginX     = MeasurePitch(image, corner, horizontal, approximatePitch);
    const float endX       = MeasurePitch(image, right, horizontal, approximatePitch);
    const float beginY     = MeasurePitch(image, corner, vertical, approximatePitch);
    const float endY       = MeasurePitch(image, bottom, vertical, approximatePitch);
    // A projective axis's average pitch is the geometric mean of the endpoint derivatives.
    const float xPitch       = std::sqrt(beginX * endX);
    const float yPitch       = std::sqrt(beginY * endY);
    const float versionFloat = ((width / xPitch + height / yPitch) * 0.5f - 10) * 0.25f;
    const int   version      = static_cast<int>(std::lround(versionFloat));
    if (version < 0 || version > 41) {
        return std::nullopt;
    }

    const Transform affine{corner, horizontal, vertical};
    // Allocate only a sampled symbol, independent of the source image's size.
    std::array<std::uint8_t, kMaxQrSide * kMaxQrSide> modules;
    // The pitch estimate can drift by one version on oblique symbols. Try the closest sizes.
    for (int delta : {0, -1, 1}) {
        const int candidate = version + delta;
        if (candidate < 1 || candidate > 40) {
            continue;
        }
        const int side = 17 + 4 * candidate;
        if (auto result = TryTransform<false>(image, affine, side, modules)) {
            return result;
        }
    }
    // Pitch ratios estimate the perspective slopes even for version 1, which has no alignment mark.
    const float     g     = std::clamp(std::sqrt(beginX / endX) - 1, -0.35f, 0.5f);
    const float     h     = std::clamp(std::sqrt(beginY / endY) - 1, -0.35f, 0.5f);
    const Transform prior = WithSlopes(affine, g, h);
    for (int delta : {0, -1, 1}) {
        const int candidate = version + delta;
        if (candidate < 1 || candidate > 40) {
            continue;
        }
        const int side = 17 + 4 * candidate;
        if (std::abs(g) + std::abs(h) > 0.025f) {
            if (auto result = TryTransform<true>(image, prior, side, modules)) {
                return result;
            }
        }
        if (candidate > 1) {
            if (auto result = TryAlignment(image, affine, prior, side, modules)) {
                return result;
            }
        }
    }
    return std::nullopt;
}

}  // namespace XOS::Barcode::Detail

#endif  // XOS_BARCODE_HAS_QR
