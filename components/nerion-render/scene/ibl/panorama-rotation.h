/**
 * @file panorama-rotation.h
 * @brief Editable orientation of a lighting map, visible panorama or material cube.
 */

#ifndef NXR_RENDER_SCENE_IBL_PANORAMA_ROTATION_H
#define NXR_RENDER_SCENE_IBL_PANORAMA_ROTATION_H

#include "../../core/vec3.h"

#include <array>
#include <cstdint>
#include <type_traits>

namespace XOS::Nerion {

/**
 * @brief Intrinsic rotation order. Angles always stay in their named X, Y and Z fields.
 */
enum class EulerOrder : std::uint8_t {
    /**
     * @brief Rotate about local X, then Y, then Z.
     */
    XYZ,
    /**
     * @brief Rotate about local X, then Z, then Y.
     */
    XZY,
    /**
     * @brief Rotate about local Y, then X, then Z.
     */
    YXZ,
    /**
     * @brief Rotate about local Y, then Z, then X.
     */
    YZX,
    /**
     * @brief Rotate about local Z, then X, then Y.
     */
    ZXY,
    /**
     * @brief Rotate about local Z, then Y, then X.
     */
    ZYX
};

/**
 * @brief Store a panorama's local-to-world Euler angles in radians, independently of its texels.
 * @details Copying the value copies the order. Editing an axis never changes another map.
 * @code
 * scene.environment_rotation_.Set(0.2f, 0.8f, -0.1f, EulerOrder::YXZ);
 * scene.background_rotation_ = scene.environment_rotation_;
 * scene.background_rotation_.z_ += 0.5f;
 * @endcode
 */
struct PanoramaRotation : Vec3 {
    /**
     * @brief Axis order applied to the inherited X, Y and Z angles.
     */
    EulerOrder order_{EulerOrder::XYZ};

    /**
     * @brief Start with an unrotated panorama.
     */
    constexpr PanoramaRotation() noexcept = default;

    /**
     * @brief Construct an orientation from individual angles.
     * @param x Pitch in radians.
     * @param y Yaw in radians.
     * @param z Roll in radians.
     * @param order Intrinsic axis order.
     */
    constexpr PanoramaRotation(
        float      x,
        float      y,
        float      z,
        EulerOrder order = EulerOrder::XYZ) noexcept
        : Vec3{x, y, z}, order_{order} {
    }

    /**
     * @brief Accept existing vector-based scene and material settings.
     * @param angles X, Y and Z angles in radians.
     * @param order Intrinsic axis order.
     */
    constexpr PanoramaRotation(const Vec3& angles, EulerOrder order = EulerOrder::XYZ) noexcept
        : Vec3{angles}, order_{order} {
    }

    /**
     * @brief Replace the angles without changing the current order.
     * @param x Pitch in radians.
     * @param y Yaw in radians.
     * @param z Roll in radians.
     * @return This orientation for chained edits.
     */
    PanoramaRotation& Set(float x, float y, float z) noexcept {
        Vec3::Set(x, y, z);
        return *this;
    }

    /**
     * @brief Replace the angles and their order together.
     * @param x Pitch in radians.
     * @param y Yaw in radians.
     * @param z Roll in radians.
     * @param order Intrinsic axis order.
     * @return This orientation for chained edits.
     */
    PanoramaRotation& Set(float x, float y, float z, EulerOrder order) noexcept {
        order_ = order;
        return Set(x, y, z);
    }

    /**
     * @brief Set an absolute rotation around any nonzero axis, preserving the Euler order.
     * @param axis World-space axis, normalized internally.
     * @param radians Right-handed angle about the axis.
     * @return This orientation for chained edits.
     * @throws std::invalid_argument For a zero axis or nonfinite input. Keeps the old value.
     */
    PanoramaRotation& SetFromAxisAngle(const Vec3& axis, float radians);

    /**
     * @brief Import a local-to-world orientation in the current Euler order.
     * @param xyzw Quaternion in X, Y, Z, W order, normalized internally.
     * @return This orientation for chained edits.
     * @throws std::invalid_argument For a zero or nonfinite quaternion. Keeps the old value.
     */
    PanoramaRotation& SetFromQuaternion(const std::array<float, 4>& xyzw);

    /**
     * @brief Change the angle representation while keeping the same physical orientation.
     * @param order Target intrinsic order. Full revolutions may be discarded.
     * @return This orientation for chained edits.
     */
    PanoramaRotation& Reorder(EulerOrder order) noexcept;

    /**
     * @brief Preserve scalar reads of the original scene yaw.
     * @return Y angle in radians.
     */
    [[nodiscard]] constexpr operator float() const noexcept {
        return y_;
    }

    /**
     * @brief Preserve scalar yaw assignment while leaving brace assignment free to reset all axes.
     * @param yaw New Y angle in radians. Pitch, roll and order remain unchanged.
     * @return This orientation for chained edits.
     */
    template <typename Number>
        requires std::is_arithmetic_v<Number>
    constexpr PanoramaRotation& operator=(Number yaw) noexcept {
        y_ = static_cast<float>(yaw);
        return *this;
    }

    /**
     * @brief Advance an existing yaw animation.
     * @param delta Angle to add in radians.
     * @return This orientation for chained edits.
     */
    constexpr PanoramaRotation& operator+=(float delta) noexcept {
        y_ += delta;
        return *this;
    }

    /**
     * @brief Reverse an existing yaw animation.
     * @param delta Angle to subtract in radians.
     * @return This orientation for chained edits.
     */
    constexpr PanoramaRotation& operator-=(float delta) noexcept {
        return *this += -delta;
    }

    /**
     * @brief Compare all authored components, including the order, before reusing cached samples.
     * @param other Orientation to compare with this one.
     * @return True when every angle and the order match.
     */
    [[nodiscard]] constexpr bool operator==(const PanoramaRotation& other) const noexcept {
        return x_ == other.x_ && y_ == other.y_ && z_ == other.z_ && order_ == other.order_;
    }
};

}  // namespace XOS::Nerion
#endif
