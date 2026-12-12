/**
 * @file qr-finder.cc
 * @brief Finds QR finder centers with bit runs and tests their geometry.
 */

#include "qr-support.h"

#if XOS_BARCODE_HAS_QR
#include "qr-finder.h"

#include "qr-point.h"
#include "qr-sample.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace XOS::Barcode::Detail {
namespace {

/**
 * @brief Center of a confirmed ring pattern, with size and the number of observations.
 */
struct Finder {
    /**
     * @brief Center in image coordinates and horizontal/vertical estimates of pitch in pixels.
     */
    QrPoint center_;
    float   pitch_;

    /**
     * @brief Number of cross-checked row observations that contributed to the estimate.
     */
    int hits_;
};

/**
 * @brief Maximum finder centers retained for one scan.
 */
constexpr std::size_t kMaxFinders = 96;

/**
 * @brief Collects and merges finder candidates without heap allocation.
 */
class FinderCandidates {
public:

    /**
     * @brief Tries to merge an observation into an existing finder.
     * @param center Observed center in pixels.
     * @param pitch Observed module pitch in pixels.
     * @return True when the new observation was merged.
     */
    [[nodiscard]] bool Merge(QrPoint center, float pitch) noexcept {
        for (auto& finder : std::span(points_).first(size_)) {
            const auto  offset  = finder.center_ - center;
            const float maximum = std::max(finder.pitch_, pitch);
            if (std::abs(offset.y_) <= maximum && std::abs(offset.x_) <= maximum &&
                std::abs(finder.pitch_ - pitch) <= maximum * 0.5f) {
                const float weight = 1.0f / ++finder.hits_;
                finder.center_     = finder.center_ + (center - finder.center_) * weight;
                finder.pitch_ += (pitch - finder.pitch_) * weight;
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Adds a new finder, reusing stale solitary hits if the list is full.
     * @param center Cross-checked finder center.
     * @param pitch Observed module pitch.
     */
    void Insert(QrPoint center, float pitch) noexcept {
        if (size_ < points_.size()) {
            points_[size_++] = {center, pitch, 1};
            return;
        }
        const auto replace =
            std::min_element(points_.begin(), points_.end(), [](const Finder& a, const Finder& b) {
                return a.hits_ == b.hits_ ? a.center_.y_ < b.center_.y_ : a.hits_ < b.hits_;
            });
        if (replace->hits_ == 1 && replace->center_.y_ < center.y_ - 4 * pitch) {
            *replace = {center, pitch, 1};
        }
    }

    /**
     * @brief Borrows the initialized part of the list.
     * @return Finder centers available for geometric ranking.
     */
    [[nodiscard]] std::span<const Finder> Points() const noexcept {
        return std::span(points_).first(size_);
    }

private:

    /**
     * @brief Storage and length. Entries after the length are uninitialized.
     */
    std::array<Finder, kMaxFinders> points_;
    std::size_t                     size_ = 0;
};

/**
 * @brief Checks a dark/light/dark/light/dark profile for a 1:1:3:1:1 ratio.
 * @param runs Five consecutive run lengths in pixels.
 * @return True when all five runs are near their expected fraction of the total.
 */
bool HasFinderRatio(const std::array<int, 5>& runs) noexcept {
    const int small = runs[0] + runs[1] + runs[3] + runs[4];
    const int sum   = small + runs[2];
    if (sum < 7 || runs[2] * 14 < 4 * sum || runs[2] * 14 > 8 * sum) {
        return false;
    }
    return std::abs(14 * runs[0] - 2 * sum) < sum && std::abs(14 * runs[1] - 2 * sum) < sum &&
           std::abs(14 * runs[3] - 2 * sum) < sum && std::abs(14 * runs[4] - 2 * sum) < sum;
}

/**
 * @brief Measures a perpendicular five-run profile around a dark pixel.
 * @tparam Vertical Selects an axis for the profile.
 * @param image Binarized source.
 * @param fixed Coordinate perpendicular to the profile.
 * @param center Known pixel inside the dark center band.
 * @param expected Approximate full width of the finder ring.
 * @param width Receives the observed full width when the check succeeds.
 * @return Subpixel center along the profile axis, or -1 for a mismatch.
 */
template <bool Vertical>
float CheckAxis(const BitMatrix& image, int fixed, int center, int expected, int& width) noexcept {
    const int  extent = Vertical ? image.Height() : image.Width();
    const auto dark   = [&](int index) {
        return Vertical ? image.Get(fixed, index) : image.Get(index, fixed);
    };
    if (!dark(center)) {
        return -1;
    }
    std::array<int, 5> runs{};
    int                begin     = center;
    int                end       = center + 1;
    const int          centerMax = std::max(3, expected * 4 / 5);
    const int          outerMax  = std::max(2, expected * 2 / 5);
    // Bound each traversal before the ratio check, even in a large uniform region.
    while (begin > 0 && dark(begin - 1) && center - begin < centerMax) {
        --begin;
    }
    while (end < extent && dark(end) && end - begin <= centerMax) {
        ++end;
    }
    runs[2] = end - begin;
    if (runs[2] > centerMax || (begin > 0 && dark(begin - 1))) {
        return -1;
    }
    const float midpoint = (begin + end) * 0.5f;
    for (int ring = 1; ring <= 2; ++ring) {
        const bool ink = ring == 2;
        while (begin > 0 && dark(begin - 1) == ink && runs[2 - ring] <= outerMax) {
            --begin;
            ++runs[2 - ring];
        }
        while (end < extent && dark(end) == ink && runs[2 + ring] <= outerMax) {
            ++end;
            ++runs[2 + ring];
        }
    }
    width = end - begin;
    return HasFinderRatio(runs) && width * 2 >= expected && width * 2 <= 5 * expected ? midpoint
                                                                                      : -1;
}

/**
 * @brief Filters directionally repetitive textures by checking a diagonal ring profile.
 * @param image Packed source.
 * @param center Refined finder center.
 * @param direction Horizontal step with a positive vertical step.
 * @param width Maximum run length allowed for the check.
 * @return True when both sides contain the inner light ring and dark border.
 */
bool CheckDiagonal(const BitMatrix& image, QrPoint center, int direction, int width) noexcept {
    std::array<int, 5> runs{};
    runs[2] = 1;
    for (int sign : {-1, 1}) {
        int x = static_cast<int>(center.x_) + sign * direction;
        int y = static_cast<int>(center.y_) + sign;
        for (int ring = 0; ring < 3; ++ring) {
            auto& run = runs[2 + sign * ring];
            while (x >= 0 && y >= 0 && x < image.Width() && y < image.Height() &&
                   image.Get(x, y) == (ring != 1)) {
                if (++run > width) {
                    return false;
                }
                x += sign * direction;
                y += sign;
            }
            if (run == 0) {
                return false;
            }
        }
    }
    const int sum = runs[0] + runs[1] + runs[2] + runs[3] + runs[4];
    // The diagonal observations tolerate wider bands under perspective and antialiasing.
    return sum >= 7 && std::abs(7 * runs[2] - 3 * sum) < 2 * sum &&
           std::abs(7 * runs[0] - sum) < sum && std::abs(7 * runs[1] - sum) < sum &&
           std::abs(7 * runs[3] - sum) < sum && std::abs(7 * runs[4] - sum) < sum;
}

/**
 * @brief Refines a row hit into a finder observation and merges overlapping observations.
 * @param image Packed source.
 * @param finders Reusable collected centers.
 * @param row Source row index that contains the profile.
 * @param end Column just beyond its final dark run.
 * @param runs Five run widths in dark/light order.
 */
void RecordFinder(
    const BitMatrix&          image,
    FinderCandidates&         finders,
    int                       row,
    int                       end,
    const std::array<int, 5>& runs) {
    const int   width    = runs[0] + runs[1] + runs[2] + runs[3] + runs[4];
    const float initialX = end - runs[4] - runs[3] - runs[2] * 0.5f;
    int         height   = 0;
    const float y        = CheckAxis<true>(image, static_cast<int>(initialX), row, width, height);
    if (y < 0) {
        return;
    }
    int         refinedWidth = 0;
    const float x            = CheckAxis<false>(
        image, static_cast<int>(y), static_cast<int>(initialX), width, refinedWidth);
    if (x < 0) {
        return;
    }

    const QrPoint center{x, y};
    const float   pitch = std::min(refinedWidth, height) / 7.0f;
    if (!finders.Merge(center, pitch) &&
        (CheckDiagonal(image, center, 1, width) || CheckDiagonal(image, center, -1, width))) {
        finders.Insert(center, pitch);
    }
}

/**
 * @brief Scans alternating dark and light runs using word-level transitions.
 * @param image Packed source.
 * @param y Source row to search.
 * @param finders Accumulated candidate centers.
 */
void ScanRow(const BitMatrix& image, int y, FinderCandidates& finders) {
    const int          width = image.Width();
    int                start = image.Get(0, y) ? 0 : image.NextChange(0, y, false);
    int                light = 0;
    std::array<int, 5> runs{};
    while (start < width) {
        const int end = image.NextChange(start, y, true);
        runs          = {runs[2], runs[3], runs[4], light, end - start};
        if (runs[0] != 0 && HasFinderRatio(runs)) {
            RecordFinder(image, finders, y, end, runs);
        }
        if (end == width) {
            break;
        }
        start = image.NextChange(end, y, false);
        light = start - end;
    }
}

/**
 * @brief Tests plausible triples in order of geometric agreement.
 * @param image Packed source.
 * @param finders Borrowed centers accumulated so far.
 * @param early Whether to stop after a single high-confidence triple.
 * @return Verified payload from any tested symbol.
 */
std::optional<std::string>
TryFinders(const BitMatrix& image, std::span<const Finder> finders, bool early) {
    constexpr std::size_t                  kTopFinders = 22;
    std::array<const Finder*, kTopFinders> strongest{};
    std::array<const Finder*, kMaxFinders> order{};
    for (std::size_t i = 0; i < finders.size(); ++i) {
        order[i] = &finders[i];
    }
    const auto count = std::min(finders.size(), strongest.size());
    std::partial_sort_copy(
        order.begin(),
        order.begin() + finders.size(),
        strongest.begin(),
        strongest.begin() + count,
        [](const Finder* a, const Finder* b) { return a->hits_ > b->hits_; });

    // Store only the best ranked triangles so repeated pattern textures have bounded decode work.
    constexpr std::size_t                               kAttempts = 8;
    std::array<std::array<const Finder*, 3>, kAttempts> triples{};
    std::array<float, kAttempts>                        ranks{};
    ranks.fill(2.0f);
    for (std::size_t a = 0; a < count; ++a) {
        for (std::size_t b = a + 1; b < count; ++b) {
            for (std::size_t c = b + 1; c < count; ++c) {
                const std::array f{strongest[a], strongest[b], strongest[c]};
                const float      minimum = std::min({f[0]->pitch_, f[1]->pitch_, f[2]->pitch_});
                const float      maximum = std::max({f[0]->pitch_, f[1]->pitch_, f[2]->pitch_});
                if (maximum > 2.0f * minimum) {
                    continue;
                }

                // The finder opposite the longest edge is the origin of both timing axes.
                const auto  ab      = f[1]->center_ - f[0]->center_;
                const auto  ac      = f[2]->center_ - f[0]->center_;
                const auto  bc      = f[2]->center_ - f[1]->center_;
                const float abSq    = Dot(ab, ab);
                const float acSq    = Dot(ac, ac);
                const float bcSq    = Dot(bc, bc);
                const int   corner  = bcSq >= abSq && bcSq >= acSq ? 0 : acSq >= abSq ? 1 : 2;
                const auto  p       = f[corner];
                auto        right   = f[(corner + 1) % 3];
                auto        bottom  = f[(corner + 2) % 3];
                const auto  x       = right->center_ - p->center_;
                const auto  y       = bottom->center_ - p->center_;
                const float xSq     = Dot(x, x);
                const float ySq     = Dot(y, y);
                const float near    = std::min(xSq, ySq);
                const float far     = std::max(xSq, ySq);
                const float product = Dot(x, y);
                if (near < 42 * minimum * minimum || far > 3.4f * near ||
                    product * product > 0.25f * xSq * ySq) {
                    continue;
                }
                if (Cross(x, y) < 0) {
                    std::swap(right, bottom);
                }
                const float rank =
                    0.9f * (far - near) / far + product * product / (xSq * ySq) +
                    0.35f * (maximum - minimum) / maximum -
                    0.025f * std::min(8, std::min({p->hits_, right->hits_, bottom->hits_}));
                const auto worst = std::max_element(ranks.begin(), ranks.end());
                if (rank < *worst) {
                    triples[worst - ranks.begin()] = {p, right, bottom};
                    *worst                         = rank;
                }
            }
        }
    }
    const std::size_t attempts = early ? 1 : ranks.size();
    for (std::size_t i = 0; i < attempts; ++i) {
        const auto best = std::min_element(ranks.begin(), ranks.end());
        if (*best >= 2.0f) {
            break;
        }
        const auto [corner, right, bottom] = triples[best - ranks.begin()];
        *best                              = 2.0f;
        const float pitch                  = (corner->pitch_ + right->pitch_ + bottom->pitch_) / 3;
        if (auto result =
                SampleQr(image, corner->center_, right->center_, bottom->center_, pitch)) {
            return result;
        }
    }
    return std::nullopt;
}

}  // namespace

/**
 * @brief Finds a QR symbol using cross-checked finder centers and geometric retries.
 * @param image Binarized source image.
 * @return Decoded payload or std::nullopt after exhausting plausible candidates.
 */
std::optional<std::string> FindQr(const BitMatrix& image) {
    FinderCandidates finders;
    bool             attempted = false;
    // A finder center is three modules tall. Sampling every third row catches level 1-pixel codes.
    for (int y = 1; y < image.Height(); y += 3) {
        ScanRow(image, y, finders);
        if (!attempted && finders.Points().size() >= 3) {
            if (auto result = TryFinders(image, finders.Points(), true)) {
                return result;
            }
            attempted = true;
        }
    }
    if (finders.Points().size() >= 3) {
        return TryFinders(image, finders.Points(), false);
    }
    return std::nullopt;
}

}  // namespace XOS::Barcode::Detail

#endif  // XOS_BARCODE_HAS_QR
