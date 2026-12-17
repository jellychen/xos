/**
 * @file chart.h
 * @brief Solver-local topology with one coordinate per welded corner group.
 */

#ifndef TS_UNFOLD_CHART_H
#define TS_UNFOLD_CHART_H

#include <array>
#include <vector>

#include <Eigen/Core>
#include <Eigen/Geometry>

namespace XOS::TS::Detail {
using Position = Eigen::Vector3d;
using Texel    = Eigen::Vector2f;
using Triangle = std::array<int, 3>;

/**
 * @brief Groups welded corners and their solver-local triangle indices.
 */
struct Chart {
    /**
     * @brief Positions in storage order.
     */
    std::vector<Position> positions_;

    /**
     * @brief Coordinates in storage order.
     */
    std::vector<Texel> coordinates_;

    /**
     * @brief Conformal in storage order.
     */
    std::vector<Texel> conformal_;

    /**
     * @brief Flag controlling optimized.
     */
    bool optimized_ = false;

    /**
     * @brief Triangle data in traversal order.
     */
    std::vector<Triangle> triangles_;

    /**
     * @brief Weights in storage order.
     */
    std::vector<double> weights_;

    /**
     * @brief Pinned in storage order.
     */
    std::vector<bool> pinned_;

    /**
     * @brief Current selection state.
     */
    std::vector<bool> selected_;

    /**
     * @brief Boundary in storage order.
     */
    std::vector<bool> boundary_;

    /**
     * @brief Split in storage order.
     */
    std::vector<bool> split_;

    /**
     * @brief Outer in storage order.
     */
    std::vector<int> outer_;

    /**
     * @brief Initial position or range boundary.
     */
    std::vector<int> start_;

    /**
     * @brief Around in storage order.
     */
    std::vector<int> around_;

    /**
     * @brief Flag controlling fixed.
     */
    bool fixed_ = false;
};

/**
 * @brief Finds the boundaries.
 * @param chart UV island in solver-local coordinates.
 * @param fillHoles Flag controlling fill holes.
 */
void FindBoundaries(Chart& chart, bool fillHoles);

/**
 * @brief Computes the parameterize result for UV parameterization.
 * @param chart UV island in solver-local coordinates.
 * @param abf Whether to optimize angles before conformal reconstruction.
 * @return True if the requested operation succeeds.
 */
bool Parameterize(Chart& chart, bool abf);

/**
 * @brief Returns the spatial limits of the indexed geometry.
 * @param chart UV island in solver-local coordinates.
 * @return Extents.
 */
std::pair<Texel, Texel> Extents(const Chart& chart);

/**
 * @brief Restores the height balance of the affected branch.
 * @param charts Charts.
 * @param average Flag controlling average.
 * @param scaleUv Whether to apply directional scale correction.
 */
void Balance(std::vector<Chart>& charts, bool average, bool scaleUv);

/**
 * @brief Performs the pack step for UV parameterization.
 * @param charts Charts.
 */
void Pack(std::vector<Chart>& charts);

/**
 * @brief Optimizes the UV coordinates of one connected chart.
 * @param chart UV island in solver-local coordinates.
 * @param iterations Number of update passes.
 * @param blend Blend.
 */
void RelaxChart(Chart& chart, unsigned iterations, double blend);

/**
 * @brief Minimizes angle distortion subject to triangle and vertex angle constraints.
 * @param chart UV island in solver-local coordinates.
 * @param optimize Flag controlling optimize.
 * @return Fit angles.
 */
std::vector<Position> FitAngles(const Chart& chart, bool optimize);

}

#endif
