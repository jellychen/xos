/**
 * @file control-net.h
 * @brief Describes one tensor face in U-major record order.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_CONTROL_NET_H
#define TS_SOLID_NET_CONTROL_NET_H

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief A control point address or a pair of U and V counts.
 */
using NetIndex = std::array<std::size_t, 2>;

/**
 * @brief Reports a read failure or the first restriction on editing.
 */
enum class NetStatus {
    /**
     * @brief The requested operation is available.
     */
    SUCCESS,
    /**
     * @brief No exact body is available.
     */
    NO_RECORD,
    /**
     * @brief The face index is outside the snapshot.
     */
    NO_FACE,
    /**
     * @brief The support has no independent tensor net.
     */
    NOT_SPLINE,
    /**
     * @brief The net exceeds the caller's point limit.
     */
    TOO_LARGE,
    /**
     * @brief The support or tolerance could not be evaluated.
     */
    UNREADABLE,
    /**
     * @brief The face does not occupy the full parameter rectangle.
     */
    TRIMMED,
    /**
     * @brief An extended periodic knot vector requires a seam edit.
     */
    PERIODIC,
    /**
     * @brief The end knots do not interpolate their control lines.
     */
    UNCLAMPED
};

/**
 * @brief Owned copy of a surface net, independent of later body edits.
 */
struct ControlNet {
    /**
     * @brief Read result.
     */
    NetStatus status_ = NetStatus::NO_RECORD;

    /**
     * @brief Edit eligibility, distinct from readability.
     */
    NetStatus editable_ = NetStatus::NO_RECORD;

    /**
     * @brief Weight presence and restricted support.
     */
    bool rational_ = false, trimmed_ = false;

    /**
     * @brief Orientation relative to the natural normal, absent for an unattached surface.
     */
    std::optional<bool> same_sense_;

    /**
     * @brief Polynomial degrees in U and V.
     */
    std::array<unsigned, 2> degree_{};

    /**
     * @brief Point counts in U and V, retained on a budget refusal.
     */
    NetIndex count_{};

    /**
     * @brief Full knot sequences including repeats.
     */
    std::array<std::vector<double>, 2> knots_;

    /**
     * @brief Active intervals in each direction.
     */
    std::array<glm::dvec2, 2> domain_{};

    /**
     * @brief End multiplicity and knot translation tests, independent of geometric closure.
     */
    std::array<bool, 2> clamped_{}, periodic_{};

    /**
     * @brief Euclidean control points, with V varying fastest.
     */
    std::vector<glm::dvec3> points_;

    /**
     * @brief Weights in the same order, empty on polynomial surfaces.
     */
    std::vector<double> weights_;

    /**
     * @brief Sorted equivalence classes at complete seams and collapsed sides.
     */
    std::vector<std::vector<NetIndex>> ties_;

    /**
     * @brief Reports whether this copy is readable.
     * @return True on success.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return status_ == NetStatus::SUCCESS;
    }

    /**
     * @brief Reads a control point without exposing a reference to temporary data.
     * @param u Row index.
     * @param v Column index.
     * @return World position or no value outside the net.
     */
    [[nodiscard]] std::optional<glm::dvec3> Point(std::size_t u, std::size_t v) const noexcept {
        if (u >= count_[0] || v >= count_[1] || u >= points_.size() / count_[1]) {
            return {};
        }
        return points_[u * count_[1] + v];
    }
};

}

#endif
