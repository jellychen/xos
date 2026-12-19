/**
 * @file quad-factor.h
 * @brief Factors shifted real symmetric systems for the seamless lattice.
 */

#ifndef TS_TRIS_QUAD_FACTOR_H
#define TS_TRIS_QUAD_FACTOR_H

#include <Eigen/SparseCore>

namespace XOS::TS::Detail::Grid {

/**
 * @brief Owns the sparse unit triangular matrix and diagonal for repeated right hand sides.
 * @details Only separate subtrees of the elimination forest may run concurrently.
 */
class GridFactor {
public:

    using Sparse = Eigen::SparseMatrix<double>;

    /**
     * @brief Computes a permuted LDL transpose factorization from the lower triangle.
     * @param matrix Symmetric system in column order.
     * @param shift Positive diagonal regularizer.
     * @return False on singular pivots, nonfinite factors or unrepresentable fill.
     */
    [[nodiscard]] bool Compute(const Sparse& matrix, double shift);

    /**
     * @brief Applies the current factorization in original variable order.
     * @param rhs One right hand side, with one value per free scalar.
     * @return Reconstructed solution in original variable order.
     */
    [[nodiscard]] Eigen::VectorXd Solve(const Eigen::VectorXd& rhs) const;

private:

    /**
     * @brief Strict lower triangle with implicit unit diagonal and the diagonal pivots.
     */
    Sparse          lower_;
    Eigen::VectorXd diagonal_;

    /**
     * @brief Pivot order and the corresponding inverse for returning to grid coordinates.
     */
    Eigen::PermutationMatrix<Eigen::Dynamic> to_grid_, to_factor_;
};
}

#endif
