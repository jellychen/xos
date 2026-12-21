/**
 * @file removal-stencil.h
 * @brief Factors a tensor knot removal once for every affected row or column.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_REMOVAL_STENCIL_H
#define TS_SOLID_NURBS_REMOVAL_STENCIL_H

#include "removal-error.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Keeps the inverse insertion coefficients for one surface pass through degree sixteen.
 */
struct RemovalStencil {
    /**
     * @brief Opposite ends of the control range and number of inward steps.
     */
    std::size_t first_, last_;
    unsigned    steps_ = 0;

    /**
     * @brief Left and right factors in evaluation order and last interpolation coefficient.
     */
    std::array<double, 16> left_, right_;
    double                 fraction_;
    bool                   paired_;

    /**
     * @brief Precomputes factors while the working knots still have their original length.
     * @param u Current knots including any uncompressed tail.
     * @param p Active degree.
     * @param r Last copy in the original sequence.
     * @param s Initial multiplicity.
     * @param pass Completed passes at this knot.
     */
    RemovalStencil(
        std::span<const double> u,
        unsigned                p,
        std::size_t             r,
        unsigned                s,
        unsigned                pass) noexcept
        : first_(r - p - pass), last_(r - s + pass) {
        const double t = u[r - pass];
        auto         i = first_, j = last_;
        while (j > i + pass) {
            const auto k   = j - pass;
            left_[steps_]  = (u[i + p + 1] - u[i]) / (t - u[i]);
            right_[steps_] = (u[k + p + 1] - u[k]) / (u[k + p + 1] - t);
            ++steps_;
            ++i;
            --j;
        }
        fraction_ = (t - u[i]) / (u[i + p + 1] - u[i]);
        paired_   = j < i + pass;
    }

    /**
     * @brief Determines the conditional residual scale and the paired center blend.
     * @param u Current working knots.
     * @param p Active degree.
     * @param search Peak search tolerance.
     * @param weight Receives the center weight when needed.
     * @param failed Receives the last peak search failure flag.
     * @return Native multiplier for the homogeneous residual.
     */
    double Scale(std::span<const double> u, unsigned p, double search, double& weight, bool& failed)
        const noexcept {
        const auto i = unsigned(first_ + steps_);
        if (!paired_) {
            return BasisMaximum(u, i, p, search, &failed);
        }
        const double a = left_[steps_ - 1], b = right_[steps_ - 1];
        weight            = a / (a + b);
        const double low  = BasisMaximum(u, i - 1, p, search, &failed);
        const double high = BasisMaximum(u, i, p, search, &failed);
        return std::max(weight * a * low, (1. - weight) * (1. - fraction_) * high);
    }

    /**
     * @brief Reconstructs both ends into interleaved scratch storage.
     * @param line First control of this line.
     * @param stride Number of controls between adjacent entries.
     * @param polynomial Whether to omit homogeneous weight arithmetic.
     * @param out Optional storage for two controls per step. Null for residual queries.
     * @return Homogeneous residual at the center.
     */
    double Evaluate(const glm::dvec4* line, std::size_t stride, bool polynomial, glm::dvec4* out)
        const noexcept {
        auto a = line[(first_ - 1) * stride], b = line[(last_ + 1) * stride];
        for (unsigned i = 0; i < steps_; ++i) {
            a = MixRemoval(left_[i], line[(first_ + i) * stride], a, polynomial);
            b = MixRemoval(right_[i], line[(last_ - i) * stride], b, polynomial);
            if (out) {
                out[2 * i]     = a;
                out[2 * i + 1] = b;
            }
        }
        return RemovalResidual(
            paired_ ? a - b
                    : line[(first_ + steps_) * stride] - MixRemoval(fraction_, b, a, polynomial),
            polynomial);
    }

    /**
     * @brief Checks weights before or after blending as required by the caller.
     * @param out Interleaved reconstructed controls.
     * @return True if all affected weights satisfy the native range.
     */
    bool Valid(const glm::dvec4* out) const noexcept {
        for (unsigned i = 0; i < 2 * steps_; ++i) {
            if (!(out[i].w >= .001 && out[i].w <= 100.)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Reconciles the center if two reconstructed runs meet.
     * @param out Interleaved scratch controls.
     * @param weight Coefficient of the right center.
     * @param polynomial Whether all weights are implicit.
     */
    void Merge(glm::dvec4* out, double weight, bool polynomial) const noexcept {
        if (paired_) {
            const auto k = 2 * steps_ - 1;
            out[k]       = MixRemoval(weight, out[k], out[k - 1], polynomial);
        }
    }

    /**
     * @brief Writes one line without compacting the omitted control yet.
     * @param line First control of this line.
     * @param stride Number of controls between adjacent entries.
     * @param out Reconstructed controls.
     */
    void Store(glm::dvec4* line, std::size_t stride, const glm::dvec4* out) const noexcept {
        for (unsigned i = 0; i < steps_; ++i) {
            line[(first_ + i) * stride] = out[2 * i];
            line[(last_ - i) * stride]  = out[2 * i + 1];
        }
    }
};

}

#endif
