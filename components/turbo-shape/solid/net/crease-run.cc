/**
 * @file crease-run.cc
 * @brief Checks localized slips and gap reversals on close control lines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "crease-run.h"
#include "diagnostics.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using XYZ  = glm::dvec3;
using Gaps = std::span<const RunGap>;

/**
 * @brief Tracks trend reversals beyond the supplied noise floor.
 * @param values Gap samples in line order.
 * @param floor Variation below which gaps are equivalent.
 * @return First significant trend and total number of reversals.
 */
std::pair<GapTrend, std::size_t> Course(std::span<const double> values, double floor) noexcept {
    if (values.empty()) {
        return {GapTrend::STEADY, 0};
    }
    auto        lo = values.front(), hi = lo, far = lo;
    int         direction = 0;
    std::size_t turns     = 0;
    for (double value : values.subspan(1)) {
        if (!direction) {
            if (value - lo > floor) {
                direction = 1;
                far       = value;
            } else if (hi - value > floor) {
                direction = -1;
                far       = value;
            } else {
                lo = std::min(lo, value);
                hi = std::max(hi, value);
            }
        } else if (direction * (value - far) >= 0.) {
            far = value;
        } else if (direction * (far - value) > floor) {
            direction = -direction;
            far       = value;
            ++turns;
        }
    }
    const auto trend = direction > 0   ? GapTrend::RISING
                       : direction < 0 ? GapTrend::FALLING
                                       : GapTrend::STEADY;
    return {turns ? GapTrend::TURNING : trend, turns};
}

/**
 * @brief Scores a slip only when removing it leaves a locally monotonic window.
 * @param gaps Original spacings.
 * @param links Nearest retained sample on each side.
 * @param i Candidate index.
 * @param floor Minimum significant change.
 * @return Positive violation or zero if the sample is consistent.
 */
double Violation(Gaps gaps, std::span<const NetIndex> links, std::size_t i, double floor) noexcept {
    const auto n      = gaps.size();
    const auto [p, q] = links[i];
    const auto   pp = p == n ? n : links[p][0], qq = q == n ? n : links[q][1];
    const double value  = gaps[i].gap_;
    double       amount = 0.;
    if (p < n && q < n) {
        const auto a = gaps[p].gap_, b = gaps[q].gap_;
        amount = std::max(value - std::max(a, b), std::min(a, b) - value);
    } else {
        const auto first = p < n ? p : q, second = p < n ? pp : qq;
        if (second == n) {
            return 0.;
        }
        const double base = gaps[first].gap_, step = gaps[second].gap_ - base;
        if (step > floor) {
            amount = value - base;
        }
        if (step < -floor) {
            amount = base - value;
        }
    }
    if (!(amount > floor)) {
        return 0.;
    }
    std::array<double, 4> around{};
    std::size_t           used = 0;
    for (const auto k : {pp, p, q, qq}) {
        if (k < n) {
            around[used++] = gaps[k].gap_;
        }
    }
    return Course(std::span(around).first(used), floor).second ? 0. : amount;
}

/**
 * @brief Removes the worst slip first and rescans only the four affected neighbors.
 * @param gaps Original sequence.
 * @param floor Significance limit.
 * @return Mask of samples retained in the gap law.
 */
std::vector<unsigned char> Fit(Gaps gaps, double floor) {
    const auto                 n = gaps.size();
    std::vector<unsigned char> keep(n, 1);
    if (n <= 3) {
        return keep;
    }
    std::vector<NetIndex> links(n);
    for (std::size_t i = 0; i < n; ++i) {
        links[i] = {i ? i - 1 : n, i + 1};
    }
    std::vector<double>                      scores(n);
    std::set<std::pair<double, std::size_t>> ranked;
    const auto                               update = [&](std::size_t i) {
        if (i == n) {
            return;
        }
        if (scores[i] > 0.) {
            ranked.erase({scores[i], i});
        }
        scores[i] = Violation(gaps, links, i, floor);
        if (scores[i] > 0.) {
            ranked.emplace(scores[i], i);
        }
    };
    for (std::size_t i = 0; i < n; ++i) {
        update(i);
    }
    for (auto remaining = n; remaining > 3 && !ranked.empty(); --remaining) {
        const auto x = ranked.rbegin()->second;
        ranked.erase(std::prev(ranked.end()));
        keep[x]           = 0;
        const auto [p, q] = links[x];
        if (p < n) {
            links[p][1] = q;
        }
        if (q < n) {
            links[q][0] = p;
        }
        if (p < n) {
            update(p);
            update(links[p][0]);
        }
        if (q < n) {
            update(q);
            update(links[q][1]);
        }
    }
    return keep;
}

/**
 * @brief Interpolates between retained samples using cumulative chord length.
 * @param gaps All gap measurements.
 * @param i Omitted sample.
 * @param p Previous kept index or size.
 * @param q Following kept index or size.
 * @return Expected gap clamped to the nearest retained interval.
 */
double Expected(Gaps gaps, std::size_t i, std::size_t p, std::size_t q) noexcept {
    if (p == gaps.size()) {
        return gaps[q].gap_;
    }
    if (q == gaps.size()) {
        return gaps[p].gap_;
    }
    const auto a = gaps[p].position_, b = gaps[q].position_;
    const auto t = b > a ? std::clamp((gaps[i].position_ - a) / (b - a), 0., 1.) : .5;
    return gaps[p].gap_ + (gaps[q].gap_ - gaps[p].gap_) * t;
}

/**
 * @brief Separates a displacement into components along the reference line and across it.
 * @param delta Residual vector.
 * @param chord Chord of adjacent samples.
 * @return Absolute longitudinal and transverse lengths.
 */
std::pair<double, double> Components(XYZ delta, XYZ chord) noexcept {
    const auto scale = std::max({std::abs(chord.x), std::abs(chord.y), std::abs(chord.z)});
    if (!(scale > 0. && std::isfinite(scale))) {
        return {0., glm::length(delta)};
    }
    const auto unit  = glm::normalize(chord / scale);
    const auto along = glm::dot(delta, unit);
    return {std::abs(along), glm::length(delta - unit * along)};
}

/**
 * @brief Reads a control by line and along-line indices.
 * @param direction Fixed parameter index.
 * @param line Fixed row or column.
 * @param k Moving index.
 * @return U and V indices.
 */
NetIndex Address(unsigned direction, std::size_t line, std::size_t k) noexcept {
    return direction ? NetIndex{k, line} : NetIndex{line, k};
}

/**
 * @brief Measures each run against its less bent line, retaining only anomalous courses.
 * @param check Output and source net.
 * @param direction Direction of the gap.
 * @param line First of the adjacent lines.
 * @param first Initial along-line index.
 * @param last Exclusive end index.
 * @param floor Minimum significant gap.
 */
void Analyze(
    NetCheck&   check,
    unsigned    direction,
    std::size_t line,
    std::size_t first,
    std::size_t last,
    double      floor) {
    const auto& net = check.net_;
    const auto  n = last - first, along = net.count_[1 - direction];
    const auto  point = [&](std::size_t row, std::size_t k) {
        const auto [u, v] = Address(direction, row, k);
        return net.points_[u * net.count_[1] + v];
    };
    const auto bend = [&](std::size_t row, std::size_t k) {
        const auto p = point(row, k);
        if (k == 0) {
            return glm::length(p - (point(row, 1) * 2. - point(row, 2)));
        }
        if (k + 1 == along) {
            return glm::length(p - (point(row, k - 1) * 2. - point(row, k - 2)));
        }
        return glm::length(p - (point(row, k - 1) + point(row, k + 1)) * .5);
    };
    double a = 0., b = 0.;
    for (auto k = first; k < last; ++k) {
        a += bend(line, k);
        b += bend(line + 1, k);
    }
    const auto stable = b < a ? line + 1 : line;
    const auto course = [&](std::size_t i) { return point(stable, first + i); };
    const auto delta  = [&](std::size_t i) {
        return point(line + 1, first + i) - point(line, first + i);
    };
    CreaseRun run;
    run.gaps_.reserve(n);
    double position = 0.;
    for (std::size_t i = 0; i < n; ++i) {
        if (i) {
            position += glm::distance(course(i - 1), course(i));
        }
        run.gaps_.push_back({first + i, position, glm::length(delta(i))});
    }
    const auto          keep = Fit(run.gaps_, floor);
    std::vector<double> values;
    values.reserve(n);
    std::size_t before = n, after = 0, lead = 0, trail = 0, leadEnd = 0, trailStart = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const auto k   = first + i;
        const auto gap = run.gaps_[i].gap_;
        if (keep[i]) {
            before = i;
            if (gap <= floor) {
                if (lead == values.size()) {
                    ++lead;
                    leadEnd = k;
                }
                if (!trail) {
                    trailStart = k;
                }
                ++trail;
            } else {
                trail = 0;
            }
            values.push_back(gap);
            continue;
        }
        after = std::max(after, i + 1);
        while (after < n && !keep[after]) {
            ++after;
        }
        const double expected = Expected(run.gaps_, i, before, after);
        XYZ          mean(0.);
        unsigned     count = 0;
        if (i && keep[i - 1]) {
            mean += delta(i - 1);
            ++count;
        }
        if (i + 1 < n && keep[i + 1]) {
            mean += delta(i + 1);
            ++count;
        }
        const auto residual = count ? delta(i) - mean / static_cast<double>(count) : XYZ(0.);
        const auto [parallel, across] =
            Components(residual, course(std::min(i + 1, n - 1)) - course(i ? i - 1 : 0));
        const auto row = bend(line + 1, k) > bend(line, k) ? line + 1 : line;
        run.outliers_.push_back(
            {k,
             Address(direction, row, k),
             gap,
             expected,
             std::abs(gap - expected),
             parallel,
             across,
             parallel > across});
    }
    const auto [trend, turns] = Course(values, floor);
    if (!turns && run.outliers_.empty()) {
        return;
    }
    run.trend_ = trend;
    run.turns_ = turns;
    run.start_ = values.front();
    run.end_   = values.back();
    if (lead || trail) {
        run.hard_ =
            lead >= trail
                ? NetIndex{run.gaps_[std::ranges::find(keep, 1) - keep.begin()].index_, leadEnd}
                : NetIndex{trailStart, first + before};
    }
    run.direction_      = direction;
    run.lines_          = {line, line + 1};
    run.run_            = {first, last - 1};
    run.multiplicity_   = net.degree_[direction];
    const auto greville = [&](std::size_t i) {
        const auto knots = std::span(net.knots_[direction]).subspan(i + 1, run.multiplicity_);
        return std::accumulate(knots.begin(), knots.end(), 0.) / run.multiplicity_;
    };
    run.parameter_    = .5 * (greville(line) + greville(line + 1));
    const auto middle = first + n / 2;
    run.midpoint_     = .5 * (point(line, middle) + point(line + 1, middle));
    check.creases_.push_back(std::move(run));
}
}

/**
 * @brief Scans adjacent lines and masks all close runs, including regular ones.
 * @param check Output and original net.
 * @param coincident Model coincidence limit.
 * @param runs Per-point direction flags.
 */
void InspectCreases(NetCheck& check, double coincident, std::span<unsigned char> runs) {
    const auto&  net   = check.net_;
    const double floor = std::max(.1 * check.crease_limit_, coincident);
    for (unsigned d = 0; d < 2; ++d) {
        const auto along = net.count_[1 - d], step = d ? 1 : net.count_[1];
        for (std::size_t line = 0; line + 1 < net.count_[d]; ++line) {
            const auto offset = [&](std::size_t k) {
                return d ? k * net.count_[1] + line : line * net.count_[1] + k;
            };
            std::size_t start = 0;
            for (std::size_t k = 0; k <= along; ++k) {
                if (k < along) {
                    const auto i = offset(k);
                    if (glm::distance(net.points_[i], net.points_[i + step]) <=
                        check.crease_limit_) {
                        continue;
                    }
                }
                if (k - start >= 3) {
                    for (auto j = start; j < k; ++j) {
                        runs[offset(j)] |= static_cast<unsigned char>(1u << d);
                    }
                    Analyze(check, d, line, start, k, floor);
                }
                start = k + 1;
            }
        }
    }
}
}

}
