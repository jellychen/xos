/**
 * @file skin.cc
 * @brief Averages homogeneous chord lengths and solves a clamped spline interpolation system.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "skin.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Control              = glm::dvec4;
using Band                 = std::array<double, 7>;
constexpr unsigned kCenter = 3;

/**
 * @brief Averages normalized cumulative distances across all moving columns.
 * @param rows Rows of compatible section controls.
 * @param t Receives strictly increasing parameters in the unit interval.
 * @return False for identical or unresolved neighbouring sections.
 */
bool Parameterize(std::span<const Control> rows, std::span<double> t) {
    const auto          width = rows.size() / t.size();
    std::vector<double> length(t.size());
    unsigned            moving = 0;
    for (std::size_t j = 0; j < width; ++j) {
        for (std::size_t i = 1; i < t.size(); ++i) {
            const auto k = i * width + j;
            length[i]    = length[i - 1] + glm::distance(rows[k], rows[k - width]);
        }
        if (!std::isfinite(length.back())) {
            return false;
        }
        if (length.back() <= 1.e-7) {
            continue;
        }
        ++moving;
        for (std::size_t i = 1; i + 1 < t.size(); ++i) {
            t[i] += length[i] / length.back();
        }
    }
    if (!moving) {
        return false;
    }
    t.back() = 1.;
    for (std::size_t i = 1; i + 1 < t.size(); ++i) {
        t[i] /= moving;
    }
    for (std::size_t i = 1; i < t.size(); ++i) {
        if (!(t[i] - t[i - 1] > 1.e-13)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Eliminates a totally positive spline collocation matrix against all columns.
 * @details Clamped endpoints remain exact. The three live bands on either side of
 * the diagonal bound both memory and elimination work per row.
 * @param basis Averaged clamped knot vector.
 * @param t Increasing interpolation parameters.
 * @param rows Right hand sides, overwritten by the control net.
 * @return False for a singular or ill-conditioned pivot.
 */
bool Solve(const Basis& basis, std::span<const double> t, std::span<Control> rows) {
    const auto        n = t.size(), width = rows.size() / n;
    std::vector<Band> band(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto values = basis.Evaluate(t[i], 0);
        if (!values || values->first_ > i || i - values->first_ > basis.Degree()) {
            return false;
        }
        const auto offset = kCenter - (i - values->first_);
        std::copy_n(values->rows_[0].begin(), basis.Degree() + 1, band[i].begin() + offset);
    }
    for (std::size_t i = 0; i < n; ++i) {
        if (!(band[i][kCenter] > 1.e-12)) {
            return false;
        }
        const auto limit = std::min(n, i + basis.Degree() + 1);
        for (auto j = i + 1; j < limit; ++j) {
            const auto factor = band[j][kCenter + i - j] / band[i][kCenter];
            if (factor == 0.) {
                continue;
            }
            for (auto k = i + 1; k < limit; ++k) {
                band[j][kCenter + k - j] -= factor * band[i][kCenter + k - i];
            }
            for (std::size_t k = 0; k < width; ++k) {
                rows[j * width + k] -= factor * rows[i * width + k];
            }
        }
    }
    for (auto i = n - 1; i-- > 1;) {
        auto       row   = rows.subspan(i * width, width);
        const auto limit = std::min(n, i + basis.Degree() + 1);
        for (auto j = i + 1; j < limit; ++j) {
            const auto factor = band[i][kCenter + j - i];
            for (std::size_t k = 0; k < width; ++k) {
                row[k] -= factor * rows[j * width + k];
            }
        }
        for (auto& p : row) {
            p /= band[i][kCenter];
        }
    }
    return true;
}
}

/**
 * @brief Fits the section direction of a skin using averaged column chord parameters.
 * @param rows Section-major homogeneous coordinates, replaced by spline controls on success.
 * @param count Number of sections with the same nonzero row width.
 * @param degree Requested degree, one through three, lowered for short sequences.
 * @param parameters Strictly increasing parameters from zero to one, empty for chord lengths.
 * @return Interpolating basis or no value when the row system cannot be certified.
 */
std::optional<Basis> FitSkin(
    std::span<Control>      rows,
    unsigned                count,
    unsigned                degree,
    std::span<const double> parameters) {
    if (count < 2 || count > 4096 || degree < 1 || degree > 3 || rows.empty() ||
        rows.size() % count) {
        return {};
    }
    if (!parameters.empty()) {
        if (parameters.size() != count || parameters.front() != 0. || parameters.back() != 1.) {
            return {};
        }
        for (unsigned i = 1; i < count; ++i) {
            if (!(parameters[i] - parameters[i - 1] > 1.e-13)) {
                return {};
            }
        }
    }
    if (count == 2) {
        return Basis::Uniform(1);
    }
    degree = std::min(count - 1, degree);
    std::vector<double> chords;
    if (parameters.empty()) {
        chords.resize(count);
        if (!Parameterize(rows, chords)) {
            return {};
        }
        parameters = chords;
    }
    const auto          t = parameters;
    std::vector<double> knots(count + degree + 1);
    std::fill(knots.begin() + count, knots.end(), 1.);
    for (unsigned i = 1; i + degree < count; ++i) {
        knots[i + degree] = std::accumulate(t.begin() + i, t.begin() + i + degree, 0.) / degree;
    }
    auto space = Basis::Adopt(degree, std::move(knots));
    if (!space || degree == 1) {
        return space;
    }

    /*
     * Solve relative to the first section. Constant weights survive exactly,
     * including those of arcs carried by all sections of a round wall.
     */
    const auto                 width = rows.size() / count;
    const std::vector<Control> last(rows.end() - width, rows.end());
    for (std::size_t i = width; i < rows.size(); ++i) {
        rows[i] -= rows[i % width];
    }
    std::vector<Control> base(rows.begin(), rows.begin() + width);
    std::fill_n(rows.begin(), width, Control(0.));
    if (!Solve(*space, t, rows)) {
        return {};
    }
    for (std::size_t i = 0; i < rows.size(); ++i) {
        rows[i] += base[i % width];
        if (!(rows[i].w > 0.) || !std::isfinite(glm::length(rows[i]))) {
            return {};
        }
    }
    std::copy(last.begin(), last.end(), rows.end() - width);
    return space;
}

}
