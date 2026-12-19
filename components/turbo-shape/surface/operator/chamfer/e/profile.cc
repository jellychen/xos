/**
 * @file profile.cc
 * @brief Equal-chord superellipse sampling for bevel strips.
 */

#include "profile.h"

#include <array>
#include <cmath>
#include <numbers>

namespace XOS::TS::Surface::Chamfer::E::Detail {

namespace {

/**
 * @brief Solves the upper half of a symmetric profile using equal chord lengths.
 * @param samples Normalized output from the first rail to the last rail.
 * @param exponent Positive superellipse exponent, excluding the straight and circular cases.
 * @details The half curve is a graph with bounded derivative. For an inward profile
 * reflect it first. Redistribute the chord-length parameters until the largest
 * relative step change is below the precision of the exported points.
 */
void EqualChords(std::span<glm::vec2> samples, double exponent) {
    const size_t n = samples.size() - 1, half = n / 2;
    const bool   inward = exponent < 1;
    const auto   height = [&](double x) {
        if (inward) {
            return 1 - std::pow(-std::expm1(exponent * std::log1p(-x)), 1 / exponent);
        }
        return std::pow(1 - std::pow(x, exponent), 1 / exponent);
    };

    /*
     * The odd central chord straddles the diagonal, so only half its
     * length contributes to this half of the arc.
     */
    const double           diagonal = std::exp2(-1 / exponent);
    const double           end      = inward ? 1 - diagonal : diagonal;
    std::array<double, 65> x{}, distance{};
    for (size_t i = 1; i <= half; ++i) {
        x[i] = end * (2. * i / n);
    }
    for (int pass = 0; pass < 24; ++pass) {
        double previous = 1;
        for (size_t i = 1; i <= half; ++i) {
            const double y = height(x[i]);
            distance[i]    = distance[i - 1] + std::hypot(x[i] - x[i - 1], y - previous);
            previous       = y;
        }
        const double middle = n % 2 ? (previous - x[half]) / std::numbers::sqrt2 : 0;
        const double step   = 2 * (distance[half] + middle) / n;
        double       change = 0;
        for (size_t i = 1; i <= half; ++i) {
            if (i == half && n % 2 == 0) {
                break;
            }
            const double delta =
                (step * i - distance[i]) * (x[i] - x[i - 1]) / (distance[i] - distance[i - 1]);
            x[i]   = std::clamp(x[i] + delta, 0., end);
            change = std::max(change, std::abs(delta));
        }
        if (change < 1e-11) {
            break;
        }
    }
    for (size_t i = 0; i <= half; ++i) {
        const double y = height(x[i]);
        const auto   p = inward ? glm::vec2(1 - y, 1 - x[i]) : glm::vec2(x[i], y);
        samples[i]     = p;
        samples[n - i] = {p.y, p.x};
    }
}

}

/**
 * @brief Shares one monotone profile across all directed profile chains of the edit.
 * @param options Optional superellipse slider or custom sampled section.
 * @param segments Number of straight intervals.
 * @param samples Normalized quadrant coordinates in segment order.
 * @return False when the requested section cannot be built as an embedded strip.
 */
bool SampleProfile(const BevelOptions& options, size_t segments, std::vector<glm::vec2>& samples) {
    samples.clear();
    if (!segments || segments > 128 || options.measure_ > BevelMeasure::ABSOLUTE ||
        options.measure_ < BevelMeasure::OFFSET) {
        return false;
    }
    if (!options.custom_profile_.empty()) {
        if (options.custom_profile_.size() != segments + 1 ||
            options.custom_profile_.front() != glm::vec2(0, 1) ||
            options.custom_profile_.back() != glm::vec2(1, 0)) {
            return false;
        }
        samples.assign(options.custom_profile_.begin(), options.custom_profile_.end());
    } else if (options.profile_) {
        const float p = *options.profile_;
        if (!(p >= 0 && p <= 1)) {
            return false;
        }
        samples.resize(segments + 1);
        if (p == .5f || p == .25f) {
            for (size_t i = 0; i <= segments; ++i) {
                const double t     = double(i) / segments;
                const double angle = t * std::numbers::pi / 2;
                samples[i] =
                    p == .5f ? glm::vec2(std::sin(angle), std::cos(angle)) : glm::vec2(t, 1 - t);
            }
        } else if (p == 0 || p >= .95f) {
            const double scale = 1. / (segments / 2 + (segments % 2) / std::numbers::sqrt2);
            for (size_t i = 0; i <= segments / 2; ++i) {
                const auto point = p == 0 ? glm::vec2(0, 1 - i * scale) : glm::vec2(i * scale, 1);
                samples[i]       = point;
                samples[segments - i] = {point.y, point.x};
            }
        } else {
            EqualChords(samples, -2 / std::log2(double(p)));
        }
        samples.front() = {0, 1};
        samples.back()  = {1, 0};
    }
    for (size_t i = 1; i < samples.size(); ++i) {
        const auto a = samples[i - 1], b = samples[i];
        if (!(b.x >= a.x && b.y <= a.y) || a == b) {
            return false;
        }
    }
    return true;
}

}
