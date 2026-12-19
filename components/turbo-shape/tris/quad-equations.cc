/**
 * @file quad-equations.cc
 * @brief Solves constrained surface-grid energies using one sparse factorization per system.
 */

#include "quad-equations.h"

#include "quad-factor.h"

#include <cmath>
#include <limits>

#include <Eigen/SparseCore>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Folds the square root of the weight into the compressed equation.
 * @param terms Borrowed coefficients.
 * @param rhs Unweighted target.
 * @param weight Positive weight of the squared residual.
 */
void GridEquations::AddRow(std::span<const Term> terms, double rhs, double weight) {
    if (!(weight > 0)) {
        return;
    }
    const double scale = std::sqrt(weight);
    for (auto [column, value] : terms) {
        if (value != 0) {
            terms_.emplace_back(column, value * scale);
        }
    }
    if (offsets_.back() != terms_.size()) {
        offsets_.push_back(terms_.size());
        rhs_.push_back(rhs * scale);
    }
}

/**
 * @brief Removes fixed columns before forming the weighted normal equations.
 * @param pins Prescribed values or NaN for a free scalar.
 * @param result Reconstructed solution at original indices.
 * @param rounds Number of normalization and guidance updates, including the initial solve.
 * @return True if the decomposition and all solves succeeded.
 */
bool GridEquations::Solve(
    std::span<const double> pins,
    std::vector<double>&    result,
    unsigned                rounds) const {
    constexpr size_t kLimit = std::numeric_limits<int>::max();
    if (!rounds || terms_.size() >= kLimit || pins.size() >= kLimit ||
        (rounds > 1 && pins.size() % 2)) {
        return false;
    }
    std::vector<int> free(pins.size(), -1);
    int              count = 0;
    for (size_t i = 0; i < pins.size(); ++i) {
        if (std::isnan(pins[i])) {
            free[i] = count++;
        }
    }
    result.assign(pins.begin(), pins.end());
    if (!count) {
        return true;
    }

    /*
     * Keep the fixed contribution on the right. The diagonal shift
     * scales with the problem so changing model units preserves the fit.
     */
    Eigen::VectorXd             b = Eigen::Map<const Eigen::VectorXd>(rhs_.data(), rhs_.size());
    Eigen::SparseMatrix<double> a(b.size(), count);
    {
        /*
         * Release the triplet staging buffer before forming the much larger
         * normal matrix and its fill. The compressed rows keep the same order.
         */
        std::vector<Eigen::Triplet<double>> entries;
        entries.reserve(terms_.size());
        for (size_t row = 0; row < rhs_.size(); ++row) {
            for (size_t i = offsets_[row]; i < offsets_[row + 1]; ++i) {
                const auto [col, value] = terms_[i];
                if (col >= pins.size()) {
                    return false;
                }
                if (free[col] < 0) {
                    b[row] -= value * pins[col];
                } else {
                    entries.emplace_back(int(row), free[col], value);
                }
            }
        }
        a.setFromTriplets(entries.begin(), entries.end());
    }
    Eigen::SparseMatrix<double> gram = a.transpose() * a;
    const double                mean = gram.diagonal().sum() / count;
    GridFactor                  factor;
    if (!factor.Compute(gram, 1.e-10 * (mean > 0 ? mean : 1.))) {
        return false;
    }
    for (unsigned pass = 0; pass < rounds; ++pass) {
        const Eigen::VectorXd x = factor.Solve(a.transpose() * b);
        if (!x.allFinite()) {
            return false;
        }
        for (size_t i = 0; i < pins.size(); ++i) {
            if (free[i] >= 0) {
                result[i] = x[free[i]];
            }
        }
        if (rounds == 1) {
            break;
        }

        /*
         * Each complex coefficient represents four times the tangent angle.
         * Rebuild only the guidance targets between normalized solves.
         */
        for (size_t i = 0; i < result.size(); i += 2) {
            const auto radius = std::hypot(result[i], result[i + 1]);
            if (radius > 1.e-30) {
                result[i] /= radius;
                result[i + 1] /= radius;
            }
        }
        for (size_t i = guidance_; i < rhs_.size(); ++i) {
            const auto [column, value] = terms_[offsets_[i]];
            if (free[column] >= 0) {
                b[i] = value * result[column];
            }
        }
    }
    return true;
}
}
