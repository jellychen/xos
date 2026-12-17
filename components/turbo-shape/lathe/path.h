/**
 * @file path.h
 * @brief Editable cubic profile in the radius-height plane of a surface of revolution.
 */

#ifndef TS_LATHE_PATH_H
#define TS_LATHE_PATH_H

#include "base/math/curve-bezier.h"

#include <cstddef>
#include <vector>

namespace XOS::TS::Lathe {

/**
 * @brief Stores one start point and three more points per cubic segment.
 * @details Start the path once with MoveTo and append cubics with BezierTo.
 */
class Path final {
public:

    /**
     * @brief Creates a profile without a start point.
     */
    Path() = default;

    /**
     * @brief Transfers the control polygon to a new profile.
     * @param other Source profile.
     */
    Path(Path&& other) noexcept = default;

    /**
     * @brief Replaces the control polygon by moving another profile.
     * @param other Source profile.
     * @return This profile.
     */
    Path& operator=(Path&& other) noexcept = default;

    /**
     * @brief Exposes a borrowed handle for callers that edit through pointers.
     * @return This profile, valid until destruction.
     */
    [[nodiscard]] Path* GetPtr() noexcept {
        return this;
    }

    /**
     * @brief Checks whether a curve can be sampled.
     * @return True until at least one complete segment exists.
     */
    [[nodiscard]] bool Empty() const noexcept {
        return CurvesCount() == 0;
    }

    /**
     * @brief Removes the start point and all segments while retaining capacity.
     */
    void Clear() noexcept {
        controls_.clear();
    }

    /**
     * @brief Tests the endpoints using the kernel coordinate tolerance.
     * @return True for coincident endpoints, including a single start point.
     */
    [[nodiscard]] bool IsClosed() const noexcept {
        return !controls_.empty() && Math::Equals(controls_.front(), controls_.back());
    }

    /**
     * @brief Counts the cubic spans sharing consecutive endpoints.
     * @return Number of complete cubic spans.
     */
    [[nodiscard]] size_t CurvesCount() const noexcept {
        return controls_.size() / 3;
    }

    /**
     * @brief Copies a single span for evaluation independent of future path edits.
     * @param index Zero-based curve number.
     * @return A cubic containing both endpoints and handles.
     * @throws std::out_of_range When the curve does not exist.
     */
    [[nodiscard]] Math::CurveBezier CurveAt(size_t index) const;

    /**
     * @brief Sets the first point in radius-height coordinates.
     * @param point First point of the control polygon.
     * @throws std::runtime_error If a start point already exists.
     */
    void MoveTo(const glm::vec2& point);

    /**
     * @brief Starts the profile at the supplied coordinates.
     * @param x Radius in model units.
     * @param y Height on the rotation axis.
     * @throws std::runtime_error If a start point already exists.
     */
    void MoveTo(float x, float y) {
        MoveTo({x, y});
    }

    /**
     * @brief Keeps the unambiguous scalar entry point used by existing bindings.
     * @param x Radius in model units.
     * @param y Height on the rotation axis.
     * @throws std::runtime_error If a start point already exists.
     */
    void MoveTo_(float x, float y) {
        MoveTo(x, y);
    }

    /**
     * @brief Appends a cubic unless all four controls coincide.
     * @param first Outgoing handle at the current endpoint.
     * @param second Incoming handle at the new endpoint.
     * @param end New endpoint in radius-height coordinates.
     * @throws std::runtime_error If MoveTo has not been called.
     */
    void BezierTo(const glm::vec2& first, const glm::vec2& second, const glm::vec2& end);

    /**
     * @brief Appends a cubic using scalar coordinates.
     * @param ax Radius of the outgoing handle.
     * @param ay Height of the outgoing handle.
     * @param bx Radius of the incoming handle.
     * @param by Height of the incoming handle.
     * @param x Final radius.
     * @param y Final height.
     * @throws std::runtime_error If MoveTo has not been called.
     */
    void BezierTo(float ax, float ay, float bx, float by, float x, float y) {
        BezierTo({ax, ay}, {bx, by}, {x, y});
    }

    /**
     * @brief Keeps the unambiguous scalar cubic entry point for existing bindings.
     * @param ax Radius of the outgoing handle.
     * @param ay Height of the outgoing handle.
     * @param bx Radius of the incoming handle.
     * @param by Height of the incoming handle.
     * @param x Final radius.
     * @param y Final height.
     * @throws std::runtime_error If MoveTo has not been called.
     */
    void BezierTo_(float ax, float ay, float bx, float by, float x, float y) {
        BezierTo(ax, ay, bx, by, x, y);
    }

private:

    /**
     * @brief Interleaved knots and handles with no duplicated junctions.
     */
    std::vector<glm::vec2> controls_;
};

}

#endif
