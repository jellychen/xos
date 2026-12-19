/**
 * @file quad-equations.h
 * @brief Assembles weighted differential constraints for the seamless surface grid.
 */

#ifndef TS_TRIS_QUAD_EQUATIONS_H
#define TS_TRIS_QUAD_EQUATIONS_H

#include "quad-field.h"

#include <initializer_list>
#include <limits>
#include <utility>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Collects weighted least squares rows before eliminating prescribed coordinates.
 */
class GridEquations {
public:

    using Term = std::pair<Index, double>;

    /**
     * @brief Preallocates a compressed system for a known grid stencil.
     * @param rows Estimate of nonempty equations, including guidance.
     * @param terms Estimate of stored coefficients after substitution.
     */
    GridEquations(size_t rows, size_t terms) {
        offsets_.reserve(rows + 1);
        rhs_.reserve(rows);
        terms_.reserve(terms);
    }

    /**
     * @brief Adds a short weighted equation.
     * @param terms Unknowns and coefficients.
     * @param rhs Target weighted sum before scaling.
     * @param weight Positive multiplier of the squared residual.
     */
    void Add(std::initializer_list<Term> terms, double rhs, double weight = 1.) {
        AddRow(terms, rhs, weight);
    }

    /**
     * @brief Stores one equation after removing zero coefficients.
     * @param terms Borrowed unknowns and coefficients after substitution.
     * @param rhs Target value.
     * @param weight Multiplier of the squared residual.
     */
    void AddRow(std::span<const Term> terms, double rhs, double weight);

    /**
     * @brief Solves with exact coordinate locks and optional unit-complex guidance updates.
     * @param pins Prescribed values with a NaN for each unknown.
     * @param result Full coordinates, including locks.
     * @param rounds Number of solves sharing one factorization.
     * @return True for a finite solution.
     */
    [[nodiscard]] bool
    Solve(std::span<const double> pins, std::vector<double>& result, unsigned rounds = 1) const;

    /**
     * @brief Marks the first of the trailing single-variable frame guidance rows.
     */
    void BeginGuidance() noexcept {
        guidance_ = rhs_.size();
    }

private:

    /**
     * @brief Compressed row offsets, weighted coefficients and weighted targets.
     */
    std::vector<size_t> offsets_{0};
    std::vector<Term>   terms_;
    std::vector<double> rhs_;

    /**
     * @brief Start of the rows updated after normalizing each solved complex pair.
     */
    size_t guidance_ = std::numeric_limits<size_t>::max();
};
}

#endif
