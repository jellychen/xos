/**
 * @file quad-cover.cc
 * @brief Extracts a periodic integer grid on an unstructured closed genus-one surface.
 */

#include "quad-resample.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

#include <Eigen/SparseCholesky>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

namespace XOS::TS::Detail::Grid {
namespace {

using Uv = glm::dvec2;

/**
 * @brief Constructs two independent closed integer differentials on the halfedges.
 * @param field Connected oriented triangular surface.
 * @param jump Directed UV jumps, initially zero.
 * @return False for a boundary, multiple components or any other genus.
 */
bool Periods(const Field& field, std::vector<Uv>& jump) {
    const auto&        ids   = field.corners_;
    const auto&        twin  = field.twin_;
    const auto         count = field.points_.size();
    std::vector<Index> head(count, UINT32_MAX);
    for (Index e = 0; e < ids.size(); ++e) {
        if (twin[e] == e) {
            return false;
        }
        head[ids[e]] = e;
    }

    /*
     * Reserve a primal spanning tree. The remaining edges still
     * connect the dual faces and contain two independent cycles.
     */
    std::vector<unsigned char> used(ids.size()), seen(count);
    std::vector<Index>         queue{0};
    seen[0] = 1;
    for (size_t i = 0; i < queue.size(); ++i) {
        const auto start = head[queue[i]];
        if (start == UINT32_MAX) {
            return false;
        }
        auto e = start;
        do {
            const auto v = ids[twin[e]];
            if (!seen[v]) {
                seen[v] = 1;
                used[e] = used[twin[e]] = 1;
                queue.push_back(v);
            }
            e = Next(twin[e]);
        } while (e != start);
    }
    if (queue.size() != count) {
        return false;
    }

    /*
     * Store each parent edge on its child face. Two unused sides
     * define the periods once both spanning trees are complete.
     */
    std::vector<Index> parent(ids.size() / 3, UINT32_MAX);
    queue.resize(1);
    parent[0] = 0;
    for (size_t i = 0; i < queue.size(); ++i) {
        for (Index j = 0; j < 3; ++j) {
            const auto e = 3 * queue[i] + j, t = twin[e];
            if (!used[e] && parent[t / 3] == UINT32_MAX) {
                used[e] = used[t] = 1;
                parent[t / 3]     = t;
                queue.push_back(t / 3);
            }
        }
    }
    if (queue.size() != parent.size()) {
        return false;
    }
    int axis = 0;
    for (Index e = 0; e < ids.size(); ++e) {
        if (!used[e] && e < twin[e]) {
            if (axis == 2) {
                return false;
            }
            jump[e][axis]         = 1;
            jump[twin[e]][axis++] = -1;
        }
    }
    if (axis != 2) {
        return false;
    }
    for (size_t i = queue.size() - 1; i > 0; --i) {
        const auto e  = parent[queue[i]];
        jump[e]       = -jump[Next(e)] - jump[Next(Next(e))];
        jump[twin[e]] = -jump[e];
    }
    return jump[0] + jump[1] + jump[2] == Uv(0);
}

/**
 * @brief Integrates the two period fields with a single positive weighted Laplacian.
 * @param field Closed oriented surface with a verified pair of generators.
 * @param jump Signed integer offsets on oriented edges.
 * @param uv Continuous representative at each source vertex, up to integer translation.
 * @return Whether both harmonic solves produced finite coordinates.
 */
bool Integrate(const Field& field, const std::vector<Uv>& jump, std::vector<Uv>& uv) {
    const auto& ids    = field.corners_;
    const auto& points = field.points_;
    const int   n      = int(points.size());
    using Matrix       = Eigen::SparseMatrix<double>;
    std::vector<Eigen::Triplet<double>> terms;
    terms.reserve(ids.size() + points.size());
    Eigen::MatrixX2d    rhs = Eigen::MatrixX2d::Zero(n, 2);
    std::vector<double> diagonal(n);
    const auto          cotangent = [&](Index e) {
        const Vec c = points[ids[Next(Next(e))]];
        const Vec a = points[ids[e]] - c, b = points[ids[Next(e)]] - c;
        return glm::dot(a, b) / glm::length(glm::cross(a, b));
    };
    for (Index e = 0; e < ids.size(); ++e) {
        const auto t = field.twin_[e];
        if (e > t) {
            continue;
        }

        /*
         * Keep weights positive at obtuse cells. Pin vertex zero in
         * both coordinates and store only the lower triangular part.
         */
        const auto   a = ids[e], b = ids[t];
        const double w = std::max(.01, cotangent(e) + cotangent(t));
        diagonal[a] += w;
        diagonal[b] += w;
        if (a && b) {
            terms.emplace_back(int(std::max(a, b)), int(std::min(a, b)), -w);
        }
        for (int j = 0; j < 2; ++j) {
            rhs(a, j) += w * jump[e][j];
            rhs(b, j) -= w * jump[e][j];
        }
    }
    rhs.row(0).setZero();
    for (int i = 0; i < n; ++i) {
        terms.emplace_back(i, i, diagonal[i]);
    }
    Matrix laplacian(n, n);
    laplacian.setFromTriplets(terms.begin(), terms.end());
    Eigen::SimplicialLDLT<Matrix> solver(laplacian);
    if (solver.info() != Eigen::Success) {
        return false;
    }
    const Eigen::MatrixX2d result = solver.solve(rhs);
    if (solver.info() != Eigen::Success || !result.allFinite()) {
        return false;
    }
    for (int i = 0; i < n; ++i) {
        uv[i] = {result(i, 0), result(i, 1)};
    }
    return true;
}

/**
 * @brief Computes the oriented planar parallelogram area.
 * @param a First parameter vector.
 * @param b Second parameter vector.
 * @return Signed determinant.
 */
double Wedge(Uv a, Uv b) {
    return a.x * b.y - a.y * b.x;
}

/**
 * @brief Chooses grid axes and integer periods from the intrinsic energy of the chart.
 * @param field Full resolution source.
 * @param jump Period offsets on each oriented halfedge.
 * @param uv Integrated source vertex representatives.
 * @param limit Maximum number of output quads.
 * @param variation Edge length variation allowed by the earlier layout.
 * @param chart Unwrapped, scaled UV at every triangle corner.
 * @param period Row count, column count and integer twist across the long seam.
 * @return False for folds or insufficient sampling across a period.
 */
bool Quantize(
    const Field&           field,
    const std::vector<Uv>& jump,
    const std::vector<Uv>& uv,
    size_t                 limit,
    double                 variation,
    std::vector<Uv>&       chart,
    std::array<int, 3>&    period) {
    const auto& ids = field.corners_;
    double      xx = 0, xy = 0, yy = 0, area = 0;
    for (Index i = 0; i < ids.size(); i += 3) {
        const auto a = ids[i], b = ids[i + 1], c = ids[i + 2];
        chart[i]       = uv[a];
        chart[i + 1]   = uv[b] + jump[i];
        chart[i + 2]   = uv[c] - jump[i + 2];
        const Uv     u = chart[i + 1] - chart[i], v = chart[i + 2] - chart[i];
        const double sign = Wedge(u, v);
        if (!(std::abs(sign) > 0) || (i && area * sign <= 0)) {
            return false;
        }
        area += sign;

        /*
         * A quarter turn in the triangle plane cancels in all dot
         * products of the two coordinate gradients.
         */
        const Vec p = field.points_[b] - field.points_[a], q = field.points_[c] - field.points_[a];
        const Vec x = u.x * q - v.x * p, y = u.y * q - v.y * p;
        const double weight = .5 / glm::length(glm::cross(p, q));
        xx += weight * glm::dot(x, x);
        xy += weight * glm::dot(x, y);
        yy += weight * glm::dot(y, y);
    }
    if (!(std::abs(std::abs(area) - 2.) < 1.e-6)) {
        return false;
    }

    /*
     * Lagrange reduction changes only the integral basis. Its shorter
     * covector varies along the physically longer cycle of the shell.
     */
    const auto metric = [&](Uv a, Uv b) {
        return a.x * (b.x * xx + b.y * xy) + a.y * (b.x * xy + b.y * yy);
    };
    Uv u(1, 0), v(0, 1);
    for (int iteration = 0;; ++iteration) {
        if (iteration >= 64) {
            return false;
        }
        if (metric(u, u) > metric(v, v)) {
            std::swap(u, v);
        }
        if (!(metric(u, u) > 0)) {
            return false;
        }
        const double ratio = metric(u, v) / metric(u, u);
        if (std::abs(ratio) <= .5 + 1.e-12) {
            break;
        }
        v -= std::round(ratio) * u;
    }
    if (area * Wedge(u, v) < 0) {
        v = -v;
    }
    const double shear = metric(u, v) / metric(u, u);
    const double ratio = std::sqrt(metric(v - shear * u, v - shear * u) / metric(u, u));
    if (!(ratio > .8 && ratio < double(limit) / 9.)) {
        return false;
    }
    /*
     * Long narrow shells lose more shape around the short cycle.
     * Limit the extra angular sampling to preserve cell proportions.
     */
    const double extra        = std::clamp(.5 * variation, 0., .45);
    const double density      = std::clamp(std::sqrt(std::sqrt(ratio / 3.)), 1., 1. + extra);
    auto& [rows, cols, twist] = period;
    cols                      = int(std::round(density * std::sqrt(limit / ratio)));
    rows                      = int(limit) / cols;
    twist                     = int(std::round(-cols * shear));
    if (rows < 4 || cols < 4) {
        return false;
    }
    const Uv first = double(rows) * u, second = double(cols) * v + double(twist) * u;
    for (auto& p : chart) {
        p = Uv(glm::dot(p, first), glm::dot(p, second)) + Uv(.5, .5);
    }
    return true;
}

/**
 * @brief Extracts integer crossings by barycentric interpolation in source triangles.
 * @param field Original 3D geometry.
 * @param chart Per-corner UV with integer transition translations.
 * @param period Two lattice dimensions and the closing twist.
 * @param domain Output positions shared across both seams.
 * @return Complete grid connectivity, or none for missing or conflicting preimages.
 */
std::vector<Quad> Crossings(
    const Field&              field,
    const std::vector<Uv>&    chart,
    const std::array<int, 3>& period,
    Field&                    domain) {
    const auto [rows, cols, twist]   = period;
    const size_t               count = size_t(rows) * cols;
    std::vector<Vec>           positions(count);
    std::vector<unsigned char> seen(count);
    const auto                 index = [&](int64_t x, int64_t y) {
        const auto row    = (x % rows + rows) % rows;
        const auto column = (y - (x - row) / rows * twist) % cols;
        return Index(row * cols + (column + cols) % cols);
    };

    /*
     * Reject distorted parameterizations before an elongated triangle
     * can force an unbounded raster scan. The normal work is linear in
     * the total numbers of input triangles and output crossings.
     */
    size_t           remaining  = 16 * (count + chart.size());
    const auto&      ids        = field.corners_;
    constexpr double kTolerance = 1.e-9;
    for (size_t i = 0; i < ids.size(); i += 3) {
        const Uv   a = chart[i], b = chart[i + 1], c = chart[i + 2];
        const Uv   low    = glm::ceil(glm::min(a, glm::min(b, c)) - kTolerance);
        const Uv   high   = glm::floor(glm::max(a, glm::max(b, c)) + kTolerance);
        const auto extent = glm::max(glm::abs(low), glm::abs(high));
        if (!(extent.x <= INT32_MAX && extent.y <= INT32_MAX)) {
            return {};
        }
        if (low.x > high.x || low.y > high.y) {
            continue;
        }
        const double work        = (high.x - low.x + 1) * (high.y - low.y + 1);
        const auto   denominator = Wedge(b - a, c - a);
        if (!(work <= remaining && denominator > 0)) {
            return {};
        }
        remaining -= size_t(work);
        const Vec p = field.points_[ids[i]], u = field.points_[ids[i + 1]] - p,
                  v = field.points_[ids[i + 2]] - p;
        for (int64_t x = int64_t(low.x); x <= int64_t(high.x); ++x) {
            for (int64_t y = int64_t(low.y); y <= int64_t(high.y); ++y) {
                const Uv     d = Uv(x, y) - a;
                const double s = Wedge(d, c - a) / denominator, t = Wedge(b - a, d) / denominator;
                if (s < -kTolerance || t < -kTolerance || s + t > 1. + kTolerance) {
                    continue;
                }
                const auto k   = index(x, y);
                const Vec  hit = p + s * u + t * v;
                if (seen[k] &&
                    glm::length(hit - positions[k]) > 1.e-6 * (glm::length(u) + glm::length(v))) {
                    return {};
                }
                positions[k] = hit;
                seen[k]      = 1;
            }
        }
    }
    if (std::ranges::find(seen, 0) != seen.end()) {
        return {};
    }
    std::vector<Quad> cells;
    cells.reserve(count);
    for (int i = 0; i < rows; ++i) {
        for (int j = 0; j < cols; ++j) {
            cells.push_back({index(i, j), index(i + 1, j), index(i + 1, j + 1), index(i, j + 1)});
        }
    }
    /*
     * There is one cell per integer interval. Inherit the requested
     * input scale for domains without a triangle spacing lookup.
     */
    domain.points_ = std::move(positions);
    domain.spacing_.assign(1, field.spacing_.front());
    return cells;
}
}

/**
 * @brief Builds a translation-periodic grid without requiring planar source contours.
 * @param field Closed oriented triangle graph with no feature locks.
 * @param limit Maximum number of output cells.
 * @param variation Edge length variation of a previous layout, or one without a seed.
 * @param domain Shared positions of the extracted integer grid.
 * @return A complete regular lattice, or none if no suitable parameterization exists.
 */
std::vector<Quad> CoverGrid(const Field& field, size_t limit, double variation, Field& domain) {
    if (limit < 16 || limit >= UINT32_MAX / 4 || field.points_.empty() ||
        !field.constraints_.empty() || field.corners_.size() != 6 * field.points_.size() ||
        field.spacing_.empty() || field.twin_.size() != field.corners_.size() ||
        field.corners_.size() >= INT32_MAX) {
        return {};
    }
    /*
     * A sharp fold needs a chart boundary or a singularity. Avoid a
     * global factorization on such scans even if Euler counts match.
     */
    if (field.normals_.size() != field.corners_.size() / 3) {
        return {};
    }
    for (Index e = 0; e < field.twin_.size(); ++e) {
        const auto t = field.twin_[e];
        if (t >= field.twin_.size() || field.twin_[t] != e || e == t ||
            (e < t && glm::dot(field.normals_[e / 3], field.normals_[t / 3]) <= 0)) {
            return {};
        }
    }
    std::vector<Uv> jump(field.corners_.size(), Uv(0)), uv(field.points_.size());
    if (!Periods(field, jump) || !Integrate(field, jump, uv)) {
        return {};
    }
    std::array<int, 3> period{};
    std::vector<Uv>    chart(field.corners_.size());
    if (!Quantize(field, jump, uv, limit, variation, chart, period)) {
        return {};
    }
    return Crossings(field, chart, period, domain);
}
}
