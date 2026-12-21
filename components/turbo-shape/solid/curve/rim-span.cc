/**
 * @file rim-span.cc
 * @brief Prepares continuous boundary comparisons with local knot refinement.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "rim-span.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>

namespace XOS::TS::Solid::Detail {

namespace {
using I = RimInterval;

/**
 * @brief Maximum number of packed spans and maximum native input length.
 */
constexpr std::size_t kSpanLimit = 512;

/**
 * @brief Checks unit clamping and projective denominators after validating array sizes.
 * @param curve Dimensionally valid curve.
 * @return True for clamped finite points with positive weights.
 */
bool Clamped(RationalCurveView curve) noexcept {
    const auto k = curve.knots_;
    for (unsigned j = 0; j <= curve.degree_; ++j) {
        if (k[j] != 0. || k[k.size() - 1 - j] != 1.) {
            return false;
        }
    }
    return std::ranges::all_of(curve.controls_, [](auto p) {
        return p.w > 0. && std::isfinite(p.w) && std::isfinite(p.x) && std::isfinite(p.y) &&
               std::isfinite(p.z);
    });
}

/**
 * @brief Embeds a local knot in its logical interval with exact endpoint placement.
 * @param range Global parameter interval.
 * @param width Enclosed interval width.
 * @param t Local knot.
 * @return Rounded global parameter.
 */
I MapKnot(glm::dvec2 range, I width, double t) noexcept {
    if (t == 0. || t == 1.) {
        return I::At(t == 0. ? range.x : range.y);
    }
    return I::At(range.x) + width * I::At(t);
}

/**
 * @brief Forms one oriented span without reversing the input buffers.
 * @param a Original left endpoint.
 * @param b Original right endpoint.
 * @param width Enclosed width before mapping.
 * @param reverse Whether to compare in reverse order.
 * @return Oriented bounds with unbound control storage.
 */
RimSpan Oriented(I a, I b, I width, bool reverse) noexcept {
    if (reverse) {
        return {I::At(1.) - b, I::At(1.) - a, width, {}, {}, true};
    }
    return {a, b, width, {}, {}, false};
}

/**
 * @brief Inserts the last knot of a streamed prefix using the untouched right support.
 * @param row Control prefix ending at the current knot index.
 * @param prefix Refined left part of the knot vector.
 * @param tail Original knots immediately following this break.
 * @return True when the interpolation fractions can be enclosed.
 */
bool InsertBreak(
    std::vector<RimPole>&   row,
    std::span<const double> prefix,
    std::span<const double> tail) {
    const auto end = row.size() - 1;
    const auto u   = I::At(prefix.back());
    row.push_back(row.back());
    for (std::size_t j = 0; j < tail.size(); ++j) {
        const auto i     = end - j;
        const auto low   = I::At(prefix[i]);
        const auto high  = I::At(tail[tail.size() - 1 - j]);
        auto       alpha = (u - low) / (high - low);
        if (!alpha.Clip()) {
            return false;
        }
        auto beta = I::At(1.) - alpha;
        if (!beta.Clip()) {
            return false;
        }
        row[i] = BlendRimPoles(row[i - 1], row[i], beta, alpha);
    }
    return true;
}
}

/**
 * @brief Expands fitted restrictions in logical parameter order.
 * @param pieces Unordered unit-domain Bezier chains.
 * @param reverse Reverse the entire boundary after sorting.
 * @param work Shared validation and proof budget.
 * @return Spans borrowing the fitted curves or an empty result on failure.
 */
std::vector<RimSpan> FittedSpans(std::span<const RimPiece> pieces, bool reverse, RimWork& work) {
    const auto count = pieces.size();
    if (!count || count > kSpanLimit || !work.Spend(count * std::bit_width(count))) {
        return {};
    }
    std::array<unsigned, kSpanLimit> order;
    std::iota(order.begin(), order.begin() + count, 0u);
    for (const auto& piece : pieces) {
        if (!std::isfinite(piece.first.x)) {
            return {};
        }
    }
    const auto less = [&](unsigned a, unsigned b) {
        const auto x = pieces[a].first.x, y = pieces[b].first.x;
        if (x == 0. && y == 0. && std::signbit(x) != std::signbit(y)) {
            return std::signbit(x);
        }
        return x == y ? a < b : x < y;
    };
    if (!std::is_sorted(order.begin(), order.begin() + count, less)) {
        std::sort(order.begin(), order.begin() + count, less);
    }

    std::vector<RimSpan> result;
    double               previous = 0.;
    for (const auto index : std::span(order).first(count)) {
        const auto& [range, curve] = pieces[index];
        const auto k               = curve.knots_;
        const auto d               = curve.degree_;
        const auto n               = curve.controls_.size();
        if (range.x != previous || !(range.x < range.y && range.y <= 1.) || !d || d > 16 ||
            n <= d || n > kSpanLimit * d + 1 || (n - 1) % d || k.size() != n + d + 1 ||
            !work.Spend(n + k.size()) || !Clamped(curve)) {
            return {};
        }
        previous         = range.y;
        const auto spans = (n - 1) / d;
        if (result.size() + spans > kSpanLimit) {
            return work.Overflow();
        }
        if (result.empty()) {
            result.reserve(std::max(count, spans));
        }
        const auto scale = I::At(range.y) - I::At(range.x);
        double     lo    = 0.;
        for (std::size_t j = 0; j < spans; ++j) {
            const auto group = k.subspan((j + 1) * d + 1, d);
            const auto hi    = group.front();
            if (!(lo < hi && hi <= 1.) ||
                !std::ranges::all_of(group, [hi](double v) { return v == hi; })) {
                return {};
            }
            const auto width = scale * (I::At(hi) - I::At(lo));
            if (!width.Valid() || width.lo_ <= 0.) {
                return {};
            }
            auto span =
                Oriented(MapKnot(range, scale, lo), MapKnot(range, scale, hi), width, reverse);
            span.exact_ = curve.controls_.subspan(j * d, d + 1);
            result.push_back(span);
            lo = hi;
        }
    }
    if (previous != 1.) {
        return {};
    }
    return result;
}

/**
 * @brief Converts the native spline to enclosed Bezier spans by knot insertion.
 * @param source Unit-domain native rational spline.
 * @param reverse Reverse the native orientation.
 * @param storage Caller-owned refined controls that must outlive the spans.
 * @param work Shared validation and proof budget.
 * @return Spans borrowing storage or an empty result on failure.
 */
std::vector<RimSpan>
NativeSpans(RationalCurveView source, bool reverse, std::vector<RimPole>& storage, RimWork& work) {
    const auto d = source.degree_;
    const auto k = source.knots_;
    const auto n = source.controls_.size();
    if (!d || d > 16 || n <= d || n > kSpanLimit || k.size() != n + d + 1 ||
        !work.Spend(n + k.size()) || !Clamped(source)) {
        return {};
    }
    std::size_t spans = 1;
    for (std::size_t j = d + 1; j < n; ++j) {
        if (!(k[j] >= k[j - 1] && k[j] > 0. && k[j] < 1.)) {
            return {};
        }
        spans += k[j] != k[j - 1];
    }

    /*
     * Insertions touch only the last d controls in the prefix. Model the cost
     * of a full insertion for budget parity, without copying the suffix.
     */
    storage.clear();
    storage.reserve(spans * d + 1);
    std::vector<double> prefix;
    prefix.reserve(spans * d + 1);
    std::size_t copied = 0, added = 0;
    for (std::size_t j = d + 1; j < n;) {
        const auto start = j;
        while (j < n && k[j] == k[start]) {
            ++j;
        }
        if (j - start > d) {
            return {};
        }
        while (copied < j) {
            prefix.push_back(k[copied]);
            storage.push_back(EncloseRimPole(source.controls_[copied++]));
        }
        for (auto m = j - start; m < d; ++m) {
            if (!work.Spend(16 * (n + added + 1) + k.size() + added) ||
                !InsertBreak(storage, prefix, k.subspan(j, d))) {
                return {};
            }
            prefix.push_back(k[start]);
            ++added;
        }
    }
    while (copied < n) {
        storage.push_back(EncloseRimPole(source.controls_[copied++]));
    }

    std::vector<RimSpan> result;
    result.reserve(spans);
    auto a = I::At(0.);
    for (std::size_t j = 0; j < spans; ++j) {
        const auto b     = I::At(j + 1 == spans ? 1. : prefix[(j + 1) * d + 1]);
        const auto width = b - a;
        if (!width.Valid() || width.lo_ <= 0. || !work.Spend(d + 1)) {
            return {};
        }
        auto span     = Oriented(a, b, width, reverse);
        span.refined_ = std::span(storage).subspan(j * d, d + 1);
        result.push_back(span);
        a = b;
    }
    return result;
}

}
