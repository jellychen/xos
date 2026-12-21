/**
 * @file line-candidates.cc
 * @brief Adapts the SMLib intersection branch of AddSortedSolution.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "line-candidates.h"

#include <cmath>

#include <glm/common.hpp>
#include <glm/vector_relational.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using Point            = glm::dvec3;
constexpr double kZero = 1.e-12;

/**
 * @brief Packs the variables in solver order.
 * @param h Line solution.
 * @return Parameter, U and V.
 */
Point Parameters(const LineHit& h) noexcept {
    return {h.parameter_, h.uv_};
}

/**
 * @brief Tests whether both ends represent the same point.
 * @param r Candidate pair.
 * @return True for a single value.
 */
bool Single(const LineRange& r) noexcept {
    return r.first.parameter_ == r.second.parameter_;
}

/**
 * @brief Compares two solutions before reduction in model tolerance.
 * @param incoming New solution.
 * @param previous Existing solution.
 * @return True when types, start deviations and all parameters match.
 */
bool Identical(const LineRange& incoming, const LineRange& previous) noexcept {
    if (Single(incoming) != Single(previous) ||
        std::abs(incoming.first.deviation_ - previous.first.deviation_) > 1.e-6) {
        return false;
    }
    const auto a         = Parameters(incoming.first);
    const auto tolerance = (1. + glm::abs(a)) * 100. * kZero;
    return glm::all(glm::lessThanEqual(glm::abs(a - Parameters(previous.first)), tolerance)) &&
           (Single(incoming) ||
            glm::all(glm::lessThanEqual(
                glm::abs(Parameters(incoming.second) - Parameters(previous.second)), tolerance)));
}

/**
 * @brief Resolves ties in line parameter using the remaining surface parameters.
 * @param previous Current entry.
 * @param incoming New entry.
 * @return True to insert before the current entry.
 */
bool Before(Point previous, Point incoming) noexcept {
    const auto delta  = glm::abs(previous - incoming);
    bool       before = false;
    for (int i = 0; i < 3; ++i) {
        if (previous[i] != incoming[i]) {
            before = previous[i] > incoming[i];
            break;
        }
    }
    for (int i = 0; i < 2; ++i) {
        if (delta[i] > (1. + previous[i]) * 1.e-6) {
            break;
        }
        if (delta[i + 1] > (1. + previous[i + 1]) * 1.e-6) {
            return previous[i + 1] > incoming[i + 1];
        }
    }
    return before;
}

/**
 * @brief Classifies one endpoint in all three variables as in ClassifySolutionEnd.
 * @param range Nonzero interval.
 * @param point Test endpoint.
 * @return Signed two outside, signed one at an end, zero inside or three on conflict.
 */
int Classify(const LineRange& range, const LineHit& point) noexcept {
    const auto a = Parameters(range.first), b = Parameters(range.second), p = Parameters(point);
    int        result = 3;
    for (int i = 0; i < 3; ++i) {
        const double tolerance = (1. + std::abs(p[i])) * kZero;
        const bool   first     = std::abs(a[i] - p[i]) < tolerance,
                   last        = std::abs(b[i] - p[i]) < tolerance;
        if (first && last) {
            continue;
        }
        if (first || last) {
            const int side = first ? -1 : 1;
            if (result == 0) {
                continue;
            }
            const auto& end = first ? range.first : range.second;
            if ((result != 3 && result != side) ||
                std::abs(end.deviation_ - point.deviation_) > 1.e-6) {
                return 3;
            }
            result = side;
        } else {
            if (a[i] == b[i]) {
                return 3;
            }
            const int type =
                (p[i] < a[i]) != (p[i] < b[i]) ? 0 : ((p[i] < a[i]) == (a[i] < b[i]) ? -2 : 2);
            if (result != 3 && result != type) {
                return 3;
            }
            result = type;
        }
    }
    return result;
}

/**
 * @brief Combines overlapping intervals or splits at a lower deviation interior point.
 * @param a Earlier solution.
 * @param b Later solution.
 * @return True when the second solution was absorbed by the first.
 */
bool Merge(LineRange& a, LineRange& b) noexcept {
    if (Single(a)) {
        if (!Single(b) && std::abs(Classify(b, a.first)) <= 1) {
            a = b;
            return true;
        }
        return false;
    }
    const int start = Classify(a, b.first);
    if (Single(b)) {
        if (start == 0 && (b.first.deviation_ < a.first.deviation_ * 100. ||
                           b.first.deviation_ < a.second.deviation_ * 100.)) {
            b.second = a.second;
            a.second = b.first;
            return false;
        }
        return std::abs(start) <= 1;
    }
    const int end = Classify(a, b.second);
    if (start > 1 || end == 3 || end < -1) {
        return false;
    }
    if (start < -1) {
        a.first = b.first;
    }
    if (end > 1) {
        a.second = b.second;
    }
    return true;
}
}

/**
 * @brief Inserts one local solution and reduces overlapping ranges in traversal order.
 * @param values Work buffer shared with the result.
 * @param candidate Incoming single point or verified range.
 */
void AddLineCandidate(std::vector<LineRange>& values, LineRange candidate) {
    auto at = values.begin();
    for (; at != values.end(); ++at) {
        if (Identical(candidate, *at)) {
            if (candidate.first.deviation_ < at->first.deviation_) {
                *at = candidate;
            }
            return;
        }
        if (Before(Parameters(at->first), Parameters(candidate.first))) {
            break;
        }
    }
    values.insert(at, candidate);
    if (values.size() >= 100) {
        return;
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t i = 0; !changed && i + 1 < values.size(); ++i) {
            for (std::size_t j = i + 1; j < values.size(); ++j) {
                if (Merge(values[i], values[j])) {
                    values.erase(values.begin() + j);
                    changed = true;
                    break;
                }
            }
        }
    }
}
}
