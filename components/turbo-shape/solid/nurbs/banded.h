/**
 * @file banded.h
 * @brief Factors finite band systems once for repeated spline solves.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_BANDED_H
#define TS_SOLID_NURBS_BANDED_H

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief An owned LU factorization with positive pivots, safe for concurrent read-only solves.
 */
class BandedFactor {
public:

    /**
     * @brief Factors a row-major matrix using a fixed diagonal band.
     * @param size Positive number of equations.
     * @param band Number of diagonals on each side.
     * @param rows Borrowed rows with the diagonal at offset band in each row of width 2 * band + 1.
     * @param leastPivot Minimum positive pivot relative to the largest original diagonal.
     * @return Owned factors or no value for invalid data or insufficient pivots.
     */
    [[nodiscard]] static std::optional<BandedFactor>
    Create(std::size_t size, std::size_t band, std::span<const double> rows, double leastPivot);

    /**
     * @brief Solves one right hand side without modifying the factorization.
     * @param right One value per original row, borrowed during the call.
     * @return Owned solution or no value for invalid data or overflow.
     */
    [[nodiscard]] std::optional<std::vector<double>> Solve(std::span<const double> right) const;

private:

    /**
     * @brief Restricts construction to successfully validated matrices.
     */
    BandedFactor() = default;

    /**
     * @brief Number of diagonals on either side of the pivot.
     */
    std::size_t band_ = 0;

    /**
     * @brief Scaling applied to both matrix and right hand side.
     */
    double scale_ = 1.;

    /**
     * @brief Row-major lower multipliers and upper rows sharing the diagonal band.
     */
    std::vector<double> factors_;
};

/**
 * @brief Solves a banded system using positive pivot LU decomposition.
 * @param size Number of unknowns.
 * @param band Number of diagonals on either side.
 * @param rows Borrowed row-major band entries, diagonal at offset band.
 * @param right Borrowed right hand side.
 * @param leastPivot Minimum relative pivot.
 * @return Owned finite solution or no value for invalid or singular systems.
 */
[[nodiscard]] std::optional<std::vector<double>> SolveBanded(
    std::size_t             size,
    std::size_t             band,
    std::span<const double> rows,
    std::span<const double> right,
    double                  leastPivot);

}

#endif
