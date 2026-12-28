/**
 * @file principal-scales.cc
 * @brief Implements fixed-size Householder reduction and implicit QR for boundary transforms.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "principal-scales.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Detail {

namespace {

using Matrix = glm::dmat3;
using Vector = glm::dvec3;

/**
 * @brief Returns the signed norm used by the reference QR rotations.
 * @param a First component.
 * @param b Second component.
 * @return Norm with the sign of the dominant component, preferring the second on ties.
 */
double SignedNorm(double a, double b) noexcept {
    if (std::abs(a) > std::abs(b)) {
        std::swap(a, b);
    }
    if (b == 0.) {
        return 0.;
    }
    const double ratio = a / b;
    return b * std::sqrt(1. + ratio * ratio);
}

/**
 * @brief Applies a plane rotation to two columns in reference row storage.
 * @param matrix Accumulated frame.
 * @param i First column.
 * @param j Second column.
 * @param c Cosine.
 * @param s Sine.
 */
void Rotate(Matrix& matrix, int i, int j, double c, double s) noexcept {
    for (int k = 0; k < 3; ++k) {
        auto&        row = matrix[k];
        const double x = row[i], y = row[j];
        row[i] = x * c + y * s;
        row[j] = y * c - x * s;
    }
}

/**
 * @brief Eliminates a column or a trailing row using a scaled Householder vector.
 * @param a Matrix in reference row storage.
 * @param index Diagonal index.
 * @return New diagonal or superdiagonal entry.
 */
template <bool Row>
double Reflect(Matrix& a, int index) noexcept {
    const int start = index + int(Row);
    auto      cell  = [&](int i, int j) -> double& { return Row ? a[j][i] : a[i][j]; };
    double    scale = 0.;
    for (int k = start; k < 3; ++k) {
        scale += std::abs(cell(k, index));
    }
    if (scale == 0.) {
        return 0.;
    }
    double squared = 0.;
    for (int k = start; k < 3; ++k) {
        auto& v = cell(k, index);
        v /= scale;
        squared += v * v;
    }
    auto&        pivot   = cell(start, index);
    const double length  = pivot >= 0. ? -std::sqrt(squared) : std::sqrt(squared);
    const double divisor = pivot * length - squared;
    pivot -= length;
    for (int j = index + 1; j < 3; ++j) {
        double dot = 0.;
        for (int k = start; k < 3; ++k) {
            dot += cell(k, index) * cell(k, j);
        }
        for (int k = start; k < 3; ++k) {
            const double v = cell(k, index);
            cell(k, j) += Row ? dot * (v / divisor) : (dot / divisor) * v;
        }
    }
    for (int k = start; k < 3; ++k) {
        cell(k, index) *= scale;
    }
    return scale * length;
}

/**
 * @brief Accumulates right and left reflectors before diagonalization.
 * @param a Packed vectors replaced by the first factor.
 * @param b Second factor.
 * @param d Diagonal.
 * @param e Superdiagonal with a leading zero.
 */
void Accumulate(Matrix& a, Matrix& b, Vector d, Vector e) noexcept {
    b = Matrix(1.);
    for (int i = 1; i >= 0; --i) {
        if (e[i + 1] == 0.) {
            continue;
        }
        for (int j = i + 1; j < 3; ++j) {
            b[j][i] = (a[i][j] / a[i][i + 1]) / e[i + 1];
        }
        for (int j = i + 1; j < 3; ++j) {
            double dot = 0.;
            for (int k = i + 1; k < 3; ++k) {
                dot += a[i][k] * b[k][j];
            }
            for (int k = i + 1; k < 3; ++k) {
                b[k][j] += dot * b[k][i];
            }
        }
        for (int k = i + 1; k < 3; ++k) {
            b[k][i] = 0.;
        }
    }
    for (int i = 2; i >= 0; --i) {
        const double inverse = d[i] == 0. ? 0. : 1. / d[i];
        for (int j = i + 1; j < 3; ++j) {
            a[i][j] = 0.;
            if (d[i] == 0.) {
                continue;
            }
            double dot = 0.;
            for (int k = i + 1; k < 3; ++k) {
                dot += a[k][i] * a[k][j];
            }
            const double factor = (dot / a[i][i]) * inverse;
            for (int k = i; k < 3; ++k) {
                a[k][j] += factor * a[k][i];
            }
        }
        for (int k = i; k < 3; ++k) {
            a[k][i] *= inverse;
        }
        a[i][i] += 1.;
    }
}

/**
 * @brief Holds the bidiagonal iteration entirely on the stack.
 */
struct Bidiagonal {
    /**
     * @brief First frame in row storage.
     */
    Matrix& a_;
    /**
     * @brief Second frame before transposition.
     */
    Matrix& b_;
    /**
     * @brief Singular values under refinement.
     */
    Vector& d_;
    /**
     * @brief Superdiagonal entries.
     */
    Vector e_{};
    /**
     * @brief Largest original absolute column sum.
     */
    double norm_ = 0.;

    /**
     * @brief Splits at a negligible superdiagonal or cancels through a zero pivot.
     * @param end Last active index.
     * @return First index in the active block.
     */
    int Split(int end) noexcept {
        int start = end;
        while (start > 0 && std::abs(e_[start]) + norm_ != norm_) {
            if (std::abs(d_[start - 1]) + norm_ == norm_) {
                double s = 1.;
                for (int j = start; j <= end; ++j) {
                    const double f = s * e_[j];
                    if (std::abs(f) + norm_ != norm_) {
                        const double old     = d_[j];
                        d_[j]                = SignedNorm(f, old);
                        const double inverse = 1. / d_[j];
                        s                    = -f * inverse;
                        Rotate(a_, start - 1, j, old * inverse, s);
                    }
                }
                break;
            }
            --start;
        }
        return start;
    }

    /**
     * @brief Chases one shifted bulge through both frames.
     * @param start First active index.
     * @param end Last active index.
     */
    void Step(int start, int end) noexcept {
        double       x = d_[start];
        const double y = d_[end - 1], z = d_[end], g = e_[end - 1], h = e_[end];
        const double shift = ((y - z) * (y + z) + (g - h) * (g + h)) / (2. * h * y);
        const double root  = std::sqrt(shift * shift + 1.);
        double f = ((x - z) * (x + z) + h * (y / (shift + (shift >= 0. ? root : -root)) - h)) / x;
        double c = 1., s = 1.;
        for (int j = start; j < end; ++j) {
            const int    next       = j + 1;
            const double horizontal = c * e_[next], vertical = s * e_[next];
            e_[j]          = SignedNorm(f, vertical);
            c              = f / e_[j];
            s              = vertical / e_[j];
            f              = x * c + horizontal * s;
            const double r = horizontal * c - x * s, t = d_[next] * s, u = d_[next] * c;
            Rotate(b_, j, next, c, s);
            d_[j] = SignedNorm(f, t);
            if (d_[j] != 0.) {
                const double inverse = 1. / d_[j];
                c                    = f * inverse;
                s                    = t * inverse;
            }
            f = c * r + s * u;
            x = c * u - s * r;
            Rotate(a_, j, next, c, s);
        }
        e_[start] = 0.;
        e_[end]   = f;
        d_[end]   = x;
    }
};
}

/**
 * @brief Factors the transposed map in reference row order without sorting the singular axes.
 * @param first Linear map overwritten by the first frame.
 * @param scale Resulting singular values.
 * @param last Second frame.
 * @return False on rank loss, overflow or unresolved QR iterations.
 */
bool PrincipalScales(Matrix& first, Vector& scale, Matrix& last) noexcept {
    Bidiagonal work{first, last, scale};
    for (int i = 0; i < 3; ++i) {
        scale[i] = Reflect<false>(first, i);
        if (i < 2) {
            work.e_[i + 1] = Reflect<true>(first, i);
        }
        work.norm_ = std::max(work.norm_, std::abs(scale[i]) + std::abs(work.e_[i]));
    }
    if (!std::isfinite(work.norm_)) {
        return false;
    }
    Accumulate(first, last, scale, work.e_);
    for (int end = 2; end >= 0; --end) {
        for (int attempt = 0;; ++attempt) {
            if (attempt == 30) {
                return false;
            }
            const int start = work.Split(end);
            if (start == end) {
                break;
            }
            work.Step(start, end);
        }
        if (scale[end] < 0.) {
            scale[end] = -scale[end];
            for (int j = 0; j < 3; ++j) {
                last[j][end] = -last[j][end];
            }
        }
        if (!(scale[end] > 0. && std::isfinite(scale[end]))) {
            return false;
        }
    }
    last = glm::transpose(last);
    return true;
}

}
