/**
 * @file bridge-grid.cc
 * @brief Interpolates the station controls and certifies an unfolded tensor sheet.
 * @details Adapted from SolidCore interpolation::System. See solid/NOTICE.
 */

#include "bridge-grid.h"

#include "solid/nurbs/band-lu.h"
#include "solid/nurbs/homogeneous.h"

#include <array>
#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid::Detail {
namespace {

using Point = glm::dvec3;

/**
 * @brief Verifies injectivity and regularity on the entire parameter square.
 * @details Every partial derivative lies in the cone of the corresponding differences.
 * After projection, strict diagonal dominance of the determinant survives averaging
 * either partial along any path parallel to an axis. Two parameters with the same
 * image would give a null vector of that nonsingular averaged matrix.
 * @param grid Station-major solved control points.
 * @param rows Number of transverse poles at each station.
 * @param u Axis for testing longitudinal monotonicity.
 * @return True only if the entire derivative cones are strictly separated.
 */
bool Regular(std::span<const Point> grid, std::size_t rows, Point u) {
    const auto v = glm::normalize(grid[rows - 1] - grid.front());
    if (!Finite(u) || !Finite(v)) {
        return false;
    }
    glm::dvec2 diagonal{1.}, off{0.};
    for (std::size_t i = 0; i < grid.size(); ++i) {
        if (!Finite(grid[i])) {
            return false;
        }
        for (int axis = 0; axis < 2; ++axis) {
            if (axis == 0 ? i < rows : i % rows == 0) {
                continue;
            }
            const auto direction = glm::normalize(grid[i] - grid[i - (axis == 0 ? rows : 1)]);
            if (!Finite(direction)) {
                return false;
            }
            diagonal[axis] = std::min(diagonal[axis], glm::dot(direction, axis == 0 ? u : v));
            off[axis]      = std::max(off[axis], std::abs(glm::dot(direction, axis == 0 ? v : u)));
        }
    }
    return diagonal.x > 0. && diagonal.y > 0. && diagonal.x * diagonal.y > off.x * off.y + 1e-12;
}

/**
 * @brief Solves all Hermite rows with one pivoted cubic collocation factorization.
 * @details Three subdiagonals and three superdiagonals before elimination require
 * seven cyclic coefficient slots per row. A pivot may move its last slot up by three.
 * Retiring the eliminated column frees that slot before the next column is processed.
 * @param basis Clamped cubic from uniform parameter averages.
 * @param grid Station-major right hand sides overwritten with interpolants.
 * @param rows Number of right hand sides per station.
 * @return False for unsupported bandwidth, failed basis evaluation or singular pivot.
 */
bool Solve(const Basis& basis, std::span<Point> grid, std::size_t rows) {
    const auto                         n = basis.Count();
    std::vector<std::array<double, 7>> matrix(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto sample = basis.Evaluate(double(i) / double(n - 1), 0);
        if (!sample || sample->first_ > i || sample->first_ + 3 < i) {
            return false;
        }
        for (unsigned k = 0; k < 4; ++k) {
            matrix[i][(sample->first_ + k) % 7] = sample->rows_[0][k];
        }
    }
    for (std::size_t col = 0; col < n; ++col) {
        const auto end   = std::min(n, col + 4);
        auto       pivot = col;
        for (auto r = col + 1; r < end; ++r) {
            if (std::abs(matrix[r][col % 7]) >= std::abs(matrix[pivot][col % 7])) {
                pivot = r;
            }
        }
        const auto divisor = matrix[pivot][col % 7];
        if (!(std::abs(divisor) > 1e-14)) {
            return false;
        }
        if (pivot != col) {
            std::swap(matrix[col], matrix[pivot]);
            for (std::size_t j = 0; j < rows; ++j) {
                std::swap(grid[col * rows + j], grid[pivot * rows + j]);
            }
        }
        for (auto r = col + 1; r < end; ++r) {
            const auto factor  = matrix[r][col % 7] / divisor;
            matrix[r][col % 7] = 0.;
            if (factor == 0.) {
                continue;
            }
            for (auto c = col + 1; c < std::min(n, col + 7); ++c) {
                matrix[r][c % 7] -= factor * matrix[col][c % 7];
            }
            for (std::size_t j = 0; j < rows; ++j) {
                grid[r * rows + j] -= factor * grid[col * rows + j];
            }
        }
    }
    for (auto i = n; i-- > 0;) {
        for (std::size_t j = 0; j < rows; ++j) {
            auto& q = grid[i * rows + j];
            for (auto c = i + 1; c < std::min(n, i + 7); ++c) {
                q -= matrix[i][c % 7] * grid[c * rows + j];
            }
            q /= matrix[i][i % 7];
        }
    }
    return true;
}

/**
 * @brief Factors the two-point N_FitCrvHighDerivs matrix once for every section.
 * @details Plane supports supply zero second and third directional derivatives.
 * Rows use increasing orders on the left, decreasing orders on the right.
 * @param basis Clamped transverse Bezier basis of degree three, five or seven.
 * @param grid Station-major right-hand sides, overwritten by control points.
 * @return False if basis evaluation, pivoting or back substitution is unsafe.
 */
bool Sections(const Basis& basis, std::span<Point> grid) {
    const unsigned degree = basis.Degree(), order = (degree - 1) / 2;
    if (degree != 3 && degree != 5 && degree != 7) {
        return false;
    }
    const auto a = basis.Evaluate(0., order, true), b = basis.Evaluate(1., order, true);
    if (!a || !b) {
        return false;
    }
    const auto                 band = degree - 1, width = 2 * band + 1, size = degree + 1;
    std::array<double, 8 * 13> mat{};
    const auto                 pivot = [&](unsigned i) { return mat.data() + i * width + band; };
    for (unsigned i = 0; i <= order; ++i) {
        for (unsigned j = 0; j <= i; ++j) {
            (pivot(i) - i)[j]    = a->rows_[i][j];
            pivot(degree - i)[j] = b->rows_[i][degree - i + j];
        }
    }
    if (!FactorBand(std::span(mat).first(width * size), band)) {
        return false;
    }
    for (std::size_t row = 0; row < grid.size(); row += size) {
        auto values = grid.subspan(row, size);
        for (unsigned i = 0; i < size; ++i) {
            Point sum{};
            for (unsigned k = std::min(band, i); k > 0; --k) {
                sum += *(pivot(i) - k) * values[i - k];
            }
            values[i] -= sum;
        }
        for (unsigned i = size; i-- > 0;) {
            if (!SafeQuotient(1., *pivot(i))) {
                return false;
            }
            const double factor = 1. / (*pivot(i));
            Point        sum{};
            for (unsigned k = 1; k <= std::min(band, degree - i); ++k) {
                sum += pivot(i)[k] * values[i + k];
            }
            values[i] = factor * values[i] + (-factor) * sum;
        }
    }
    return true;
}

}

/**
 * @brief Constructs the checked open tensor with U along both rails.
 * @param grid Station-major section controls, consumed by the common solve.
 * @param degree Transverse degree from the two contact orders.
 * @param boundary True to interpolate planar derivatives rather than section poles.
 * @return Full owned sheet or an empty handle on failure.
 */
Surface BridgeGrid(std::span<Point> grid, unsigned degree, bool boundary) {
    if (degree < 1 || degree > 7 || grid.size() % (degree + 1)) {
        return {};
    }
    const auto rows = degree + 1;
    const auto n    = grid.size() / rows;
    if (n < 5 || n > 401) {
        return {};
    }
    auto v = Basis::Uniform(degree);
    if (!v) {
        return {};
    }
    std::optional<Basis> u;
    if (boundary) {
        u = Basis::Uniform(1, n);
        if (!u || !Sections(*v, grid)) {
            return {};
        }
        // The skinning solve refines both boundary lines independently of the
        // interpolated sections. Reduce N_CrvRefineToKnotVector to degree one.
        const auto knots = u->Knots();
        for (std::size_t i = n - 2; i > 0; --i) {
            const auto next  = knots[i + 2];
            const auto alpha = (next - knots[i + 1]) / next;
            for (const auto j : {0u, degree}) {
                grid[i * rows + j] = alpha * grid[j] + (1. - alpha) * grid[(i + 1) * rows + j];
            }
        }
    } else {
        std::vector<double> knots(n + 4, 0.);
        for (std::size_t i = 1; i + 3 < n; ++i) {
            const auto t = [&](auto k) { return double(k) / double(n - 1); };
            knots[i + 3] = (t(i) + t(i + 1) + t(i + 2)) / 3.;
        }
        std::fill(knots.end() - 4, knots.end(), 1.);
        u = Basis::Adopt(3, std::move(knots));
        if (!u || !Solve(*u, grid, rows)) {
            return {};
        }
    }
    if (!Regular(grid, rows, glm::normalize(grid[grid.size() - rows] - grid.front()))) {
        const auto start  = glm::normalize(grid[rows] - grid.front());
        const auto finish = glm::normalize(grid.back() - grid[grid.size() - 1 - rows]);
        if (!Regular(grid, rows, glm::normalize(start + finish))) {
            return {};
        }
    }
    Tensor net{
        {std::move(*u), std::move(*v)},
        {}
    };
    net.controls_.reserve(grid.size());
    for (unsigned j = 0; j < rows; ++j) {
        for (std::size_t i = 0; i < n; ++i) {
            net.controls_.emplace_back(grid[i * rows + j], 1.);
        }
    }
    return Surface::Nurbs(std::move(net));
}
}
