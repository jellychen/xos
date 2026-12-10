/**
 * @file chart-data-result.h
 * @brief Reports validation failures without replacing displayed chart data.
 */

#ifndef NXR_UI_CHART_DATA_RESULT_H
#define NXR_UI_CHART_DATA_RESULT_H

#include <cstddef>
#include <optional>

namespace XOS::UI {

/**
 * @brief Outcome of assigning chart data, with source positions where applicable.
 */
struct ChartDataResult {
    /**
     * @brief Reasons a proposed dataset may be rejected.
     */
    enum class Error {
        /**
         * @brief The dataset was installed.
         */
        NONE,

        /**
         * @brief The series uses an unknown chart type.
         */
        INVALID_TYPE,

        /**
         * @brief A pie or donut must be the only series.
         */
        INCOMPATIBLE_SERIES,

        /**
         * @brief The x coordinate is invalid or ordered series have non-increasing x.
         */
        INVALID_X,

        /**
         * @brief The y coordinate is outside the supported range or a slice is negative.
         */
        INVALID_VALUE,

        /**
         * @brief The point does not address a supplied category label.
         */
        INVALID_CATEGORY_INDEX,

        /**
         * @brief Categories cannot be used with a pie or donut.
         */
        UNSUPPORTED_CATEGORY_AXIS,

        /**
         * @brief Axis count or gauge bounds do not define a valid chart.
         */
        INVALID_AXIS,

        /**
         * @brief A link has an invalid node index or weight.
         */
        INVALID_LINK,

        /**
         * @brief A tree or treemap node has multiple parents.
         */
        MULTIPLE_PARENTS,

        /**
         * @brief The hierarchy or Sankey data contains a cycle.
         */
        CYCLIC_LINKS,
    };

    /**
     * @brief First validation error, or NONE on success.
     */
    Error error_ = Error::NONE;

    /**
     * @brief Index of the offending series, when applicable.
     */
    std::optional<std::size_t> series_;

    /**
     * @brief Offending point index, or the original link index for a link validation error.
     */
    std::optional<std::size_t> point_;

    /**
     * @brief Allow assignment results to be checked directly in a condition.
     * @return True if the dataset was installed.
     */
    explicit operator bool() const noexcept {
        return error_ == Error::NONE;
    }
};

}

#endif
