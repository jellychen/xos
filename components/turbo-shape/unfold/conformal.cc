/**
 * @file conformal.cc
 * @brief Angle-based least-squares conformal mapping with exact pin elimination.
 */

#include "chart.h"

#include <complex>

#include <Eigen/SparseLU>

namespace XOS::TS::Detail {
namespace {
using Complex = std::complex<double>;
using Matrix  = Eigen::SparseMatrix<double>;

/**
 * @brief Locates opposing boundary midpoints when a split chain spans half the perimeter.
 * @param chart Chart with the ordered outer loop and split flags.
 * @param a Receives the midpoint on the split side.
 * @param b Receives the midpoint on the remaining side.
 * @return True when the split qualifies for symmetry anchoring.
 */
bool SymmetryPins(const Chart& chart, int& a, int& b) {
    const auto&  loop  = chart.outer_;
    const size_t count = loop.size();
    if (count < 3) {
        return false;
    }
    auto split  = [&](size_t i) { return chart.split_[loop[i % count]]; };
    auto marked = [&](size_t i) { return split(i) || (split(i + count - 1) && split(i + 1)); };
    auto length = [&](size_t i) {
        return (chart.positions_[loop[i % count]] - chart.positions_[loop[(i + 1) % count]]).norm();
    };
    size_t start = 0;
    while (start < count && marked(start)) {
        ++start;
    }
    if (start == count) {
        return false;
    }
    double total = 0, longest = 0, run = 0;
    size_t first = 0, last = 0, begin = start;
    for (size_t i = start; i < start + count; ++i) {
        const double edge = length(i);
        total += edge;
        if (!marked(i)) {
            begin = i + 1;
            run   = 0;
            continue;
        }
        if (!marked(i + 1)) {
            continue;
        }
        run += edge;
        if (run > longest) {
            first   = begin;
            last    = i + 1;
            longest = run;
        }
    }
    if (longest <= 0 || longest < total * .5) {
        return false;
    }
    auto midpoint = [&](size_t left, size_t right, bool reverse) {
        double l = 0, r = 0;
        while (left < right) {
            if (l < r || (l == r && reverse)) {
                l += length(left++);
            } else {
                r += length(--right);
            }
        }

        return loop[left % count];
    };
    a = midpoint(first, last, false);
    b = midpoint(last, first + count, true);
    return chart.positions_[a] != chart.positions_[b];
}

/**
 * @brief Computes the anchor result for UV parameterization.
 * @param chart UV island in solver-local coordinates.
 * @param pinned Pinned.
 * @return True if the requested operation succeeds.
 */
bool Anchor(Chart& chart, std::vector<bool>& pinned) {
    int first = -1;
    for (size_t i = 0; i < pinned.size(); ++i) {
        if (!pinned[i]) {
            continue;
        }
        if (first >= 0) {
            return true;
        }
        first = static_cast<int>(i);
    }
    const auto&        p = chart.positions_;
    std::array<int, 3> low{}, high{};
    for (int i = 1; i < static_cast<int>(p.size()); ++i) {
        for (int k = 0; k < 3; ++k) {
            if (p[i][k] <= p[low[k]][k]) {
                low[k] = i;
            }
            if (p[i][k] >= p[high[k]][k]) {
                high[k] = i;
            }
        }
    }
    int axis = 0;
    for (int k = 1; k < 3; ++k) {
        if (float(p[high[k]][k] - p[low[k]][k]) > float(p[high[axis]][axis] - p[low[axis]][axis])) {
            axis = k;
        }
    }
    int a = low[axis], b = high[axis];
    SymmetryPins(chart, a, b);
    if (first >= 0) {
        pinned[first] = false;
    }
    if (a == b) {
        const auto& face = chart.triangles_.front();
        a                = face[0];
        b                = face[1];
        pinned[a] = pinned[b] = true;
        chart.coordinates_[a] = {0, .5};
        chart.coordinates_[b] = {1, .5};
        return true;
    }
    const Eigen::Vector3f span  = (p[a] - p[b]).cwiseAbs().cast<float>();
    const int             major = span.x() > span.y() && span.x() > span.z()
                                      ? 0
                                      : (span.y() > span.x() && span.y() > span.z() ? 1 : 2);
    int                   minor = major == 0 ? 1 : 0;
    const int             third = 3 - major - minor;
    if (span[third] >= span[minor]) {
        minor = third;
    }
    int   u = major == 2 ? minor : major, v = major == 2 ? major : minor;
    Texel start(p[a][u], p[a][v]), end(p[b][u], p[b][v]);

    pinned[a] = pinned[b] = true;
    chart.coordinates_[a] = start;
    chart.coordinates_[b] = end;
    return true;
}
}

/**
 * @brief Computes the parameterize result for UV parameterization.
 * @param chart UV island in solver-local coordinates.
 * @param abf Whether to optimize angles before conformal reconstruction.
 * @return True if the requested operation succeeds.
 */
bool Parameterize(Chart& chart, bool abf) {
    const auto angles = FitAngles(chart, abf);
    if (angles.empty()) {
        return false;
    }
    auto       pinned = chart.pinned_;
    const auto pin    = std::find(pinned.begin(), pinned.end(), true);
    const bool single =
        pin != pinned.end() && std::find(pin + 1, pinned.end(), true) == pinned.end();
    const auto index   = pin - pinned.begin();
    auto       measure = [&]() {
        double area = 0;
        for (auto [a, b, c] : chart.triangles_) {
            const Texel u = chart.coordinates_[a] - chart.coordinates_[c],
                        v = chart.coordinates_[b] - chart.coordinates_[c];
            area += std::abs(u.x() * v.y() - u.y() * v.x());
        }

        return area;
    };
    const double previousArea = single ? measure() : 0;
    const Texel  origin       = single ? chart.coordinates_[index] : Texel::Zero();
    if (!Anchor(chart, pinned)) {
        return false;
    }
    std::vector<int> variable(pinned.size(), -1);
    int              columns = 0;
    for (size_t v = pinned.size(); v-- > 0;) {
        if (!pinned[v]) {
            variable[v] = columns++;
        }
    }
    if (columns == 0) {
        return true;
    }
    double signedArea = 0;
    if (chart.fixed_) {
        for (auto [a, b, c] : chart.triangles_) {
            if (chart.pinned_[a] && chart.pinned_[b] && chart.pinned_[c]) {
                const Texel x = chart.coordinates_[b] - chart.coordinates_[a],
                            y = chart.coordinates_[c] - chart.coordinates_[a];
                signedArea += x.x() * y.y() - x.y() * y.x();
            }
        }
    }
    std::vector<Eigen::Triplet<double>> terms;
    terms.reserve(angles.size() * 10);
    Eigen::VectorXd rhs = Eigen::VectorXd::Zero(2 * angles.size());
    for (size_t f = 0; f < angles.size(); ++f) {
        auto t = chart.triangles_[f];
        auto a = angles[f];
        if (signedArea < 0) {
            std::swap(t[1], t[2]);
            std::swap(a[1], a[2]);
        }
        const Position sine    = a.array().sin();
        int            largest = 2;
        if (sine[0] > sine[largest]) {
            largest = 0;
        }
        if (sine[1] > sine[largest]) {
            largest = 1;
        }
        const int              first = (largest + 1) % 3, second = (largest + 2) % 3;
        const double           ratio = sine[largest] == 0 ? 1 : sine[second] / sine[largest];
        const Complex          z(ratio * std::cos(a[first]), ratio * sine[first]);
        std::array<Complex, 3> coeff;
        coeff[first]        = z - 1.0;
        coeff[second]       = -z;
        coeff[largest]      = 1.0;
        const double weight = std::max(
            (chart.weights_[t[0]] + chart.weights_[t[1]] + chart.weights_[t[2]]) / 3, 1e-12);

        /*
         * Expand each complex coefficient into its two real equations. Preserve
         * the column order when accumulating pinned coordinates on the right.
         */
        std::array<int, 3> order{0, 1, 2};
        std::sort(order.begin(), order.end(), [&](int i, int j) { return t[i] > t[j]; });
        const int row = static_cast<int>(f) * 2;
        for (int i : order) {
            const int    col = 2 * variable[t[i]];
            const double re = coeff[i].real() * weight, im = coeff[i].imag() * weight;
            if (col < 0) {
                const Texel& uv = chart.coordinates_[t[i]];
                rhs[row] -= re * uv.x();
                rhs[row + 1] -= im * uv.x();
                rhs[row] += im * uv.y();
                rhs[row + 1] -= re * uv.y();
            } else {
                terms.emplace_back(row, col, re);
                terms.emplace_back(row + 1, col + 1, re);
                if (i != largest) {
                    terms.emplace_back(row, col + 1, -im);
                    terms.emplace_back(row + 1, col, im);
                }
            }
        }
    }
    Matrix equations(rhs.size(), 2 * columns);
    equations.setFromTriplets(terms.begin(), terms.end());
    Matrix                  normal = equations.transpose() * equations;
    Eigen::SparseLU<Matrix> solver(normal);
    if (solver.info() != Eigen::Success) {
        return false;
    }
    const Eigen::VectorXd solution = solver.solve(equations.transpose() * rhs);
    if (solver.info() != Eigen::Success || !solution.allFinite()) {
        return false;
    }

    for (size_t v = 0; v < variable.size(); ++v) {
        if (variable[v] >= 0) {
            chart.coordinates_[v] = solution.segment<2>(2 * variable[v]).cast<float>();
        }
    }
    if (single) {
        const double currentArea = measure();
        const double scale =
            currentArea > 0 && previousArea > 0 ? std::sqrt(previousArea / currentArea) : 1;
        const Texel anchor = chart.coordinates_[index];
        for (auto& uv : chart.coordinates_) {
            uv = origin + scale * (uv - anchor);
        }
    }

    return true;
}
}
