/**
 * @file projection.h
 * @brief Common pose and clip settings for a SceneView camera.
 */

#ifndef NXR_RENDER_SCENE_CAMERA_PROJECTION_H
#define NXR_RENDER_SCENE_CAMERA_PROJECTION_H

#include "pose.h"
#include "../../core/pixel-size.h"
#include "view-offset.h"
#include "../layers.h"

#include <glm/vec2.hpp>

#include <any>
#include <array>
#include <memory>
#include <optional>
#include <string>

namespace XOS::Nerion {

class Object3D;

/**
 * @brief Shares camera pose between perspective and orthographic projections.
 */
class Camera {
public:

    /**
     * @brief Releases a camera through its concrete projection type.
     */
    virtual ~Camera() = default;

    /**
     * @brief Resolve the physical lens for a captured frame.
     * @param aspect Current viewport width divided by its height.
     * @return Pupil radius and focus distance in metres. Zero radius selects a pinhole.
     */
    [[nodiscard]] virtual glm::vec2 Lens([[maybe_unused]] float aspect) const {
        return {0, 1};
    }

    /**
     * @brief Return the photographic exposure compensation for display.
     * @return Signed stops added to renderer exposure.
     */
    [[nodiscard]] virtual float ExposureStops() const noexcept {
        return 0;
    }

    /**
     * @brief Aims the view at a point distinct from its position in the camera's input space.
     * @param x Target X in world coordinates, or mount coordinates if attached.
     * @param y Target Y in the same coordinate space.
     * @param z Target Z in the same coordinate space.
     */
    void LookAt(float x, float y, float z) noexcept {
        direction_.Set(x - position_.x_, y - position_.y_, z - position_.z_);
        if (direction_.x_ == 0 && direction_.y_ == 0 && direction_.z_ == 0) {
            direction_.z_ = -1;
        }
    }

    /**
     * @brief Point the local negative Z axis at a GLM target.
     * @param target Position in the same space as the camera eye.
     */
    void LookAt(glm::vec3 target) noexcept {
        LookAt(target.x, target.y, target.z);
    }

    /**
     * @brief Return the aim point translated with the eye since the last LookAt call.
     */
    [[nodiscard]] Vec3 Target() const noexcept {
        return {
            position_.x_ + direction_.x_,
            position_.y_ + direction_.y_,
            position_.z_ + direction_.z_};
    }

    /**
     * @brief Place the visible base geometry of a subtree inside this camera.
     * @param root Attached model, object group, or entire Scene to frame.
     * @param viewAspect Width divided by height of the View. Use one for a square image.
     * @param padding Factor of at least one for the projected bounds. 1.1 leaves a border.
     * @return True when a new pose and depth range were applied. An empty subtree or a fit
     * outside the representable projection range leaves the camera unchanged.
     * @details Preserves the viewing direction, roll, lens shift, and active tile. A perspective
     * camera keeps its lens and zoom. An orthographic camera adjusts its zoom. Fit the base
     * geometry before the first render. Reserve extra padding for movement and pixel-sized marks.
     * @throws std::invalid_argument For an invalid aspect, padding, or camera mount.
     */
    bool Frame(const Object3D& root, float viewAspect = 1.0f, float padding = 1.1f);

    /**
     * @brief Frame a subtree using the physical size of its destination View.
     * @param root Attached model, object group, or entire Scene to frame.
     * @param pixels Physical View width and height. A zero or negative extent skips the fit.
     * @param padding Factor of at least one for the projected bounds.
     * @return True when the camera was framed.
     * @throws std::invalid_argument For invalid padding or a camera mount without a usable pose.
     */
    bool Frame(const Object3D& root, PixelSize pixels, float padding = 1.1f);

    /**
     * @brief Use the scene node's live world transform for the camera pose.
     * @param node Scene-owned mount, or an empty handle to use world-space inputs.
     * @details To use a node's optical axis, set position_ to zero and call LookAt(0, 0, -1).
     *          Keep the node alive to retain its transform. This binding does not own the node.
     */
    void SetMount(const std::shared_ptr<const Object3D>& node) noexcept;

    /**
     * @brief Resolve the world-space eye, forward and up, including authored camera roll.
     * @return Pose after applying the mount and its ancestors, if any remain alive.
     * @throws std::invalid_argument If the up vector is invalid or the mount has no finite
     * rotation.
     */
    [[nodiscard]] CameraPose Pose() const;

    /**
     * @brief Acquire shared ownership of the mount if it is still alive.
     * @return Shared mount handle or an empty handle for a world-space camera.
     */
    [[nodiscard]] std::shared_ptr<const Object3D> Mount() const noexcept {
        return mount_.lock();
    }

    /**
     * @brief Returns the near clip distance in world units.
     */
    [[nodiscard]] float NearPlane() const noexcept {
        return near_plane_;
    }

    /**
     * @brief Returns the far clip distance in world units, or infinity for an open frustum.
     */
    [[nodiscard]] float FarPlane() const noexcept {
        return far_plane_;
    }

    /**
     * @brief Returns the finite far distance used by effects that normalize sampled depth.
     * @return The authored far plane, or a finite reference distance for an open frustum.
     */
    [[nodiscard]] float DepthEffectFarPlane() const noexcept;

    /**
     * @brief Returns whether projection rays are parallel and device depth is linear.
     */
    [[nodiscard]] bool IsOrthographic() const noexcept {
        return orthographic_;
    }

    /**
     * @brief Magnify the projected image around its center.
     * @param zoom Finite positive multiplier. One gives the original projection.
     * @throws std::invalid_argument If zoom is nonpositive or nonfinite.
     */
    void SetZoom(float zoom);

    /**
     * @brief Read the multiplier shared by projection and LOD selection.
     * @return Current positive magnification.
     */
    [[nodiscard]] float Zoom() const noexcept {
        return zoom_;
    }

    /**
     * @brief Project a rectangle from a larger image into this camera's entire SceneView.
     * @details Use the same full size and different rectangles on copies of a camera to
     *          draw adjacent tiles. Fractional and signed offsets are valid.
     * @param fullWidth Width of the full image in pixels.
     * @param fullHeight Height of the full image in pixels.
     * @param x Tile origin from the full image's left edge in pixels.
     * @param y Tile origin from the full image's top edge in pixels.
     * @param width Width of the tile in pixels.
     * @param height Height of the tile in pixels.
     * @throws std::invalid_argument If an argument is nonfinite or an extent is nonpositive.
     */
    virtual void SetViewOffset(
        double fullWidth,
        double fullHeight,
        double x,
        double y,
        double width,
        double height);

    /**
     * @brief Restore the camera's full projection with its current lens and aspect settings.
     */
    void ClearViewOffset() noexcept;

    /**
     * @brief Returns left, right, bottom and top on the near plane in that order.
     * @param aspect Width divided by height of the receiving View.
     */
    [[nodiscard]] virtual std::array<float, 4> Bounds(float aspect) const noexcept = 0;

    /**
     * @brief Optional name assigned by the application or read from an asset.
     */
    std::string name_;

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign a copyable value and read it with std::any_cast<T>(&user_data_).
     */
    std::any user_data_{};

    /**
     * @brief Eye position in world space, or offset in the attached mount's local space.
     */
    Vec3 position_{};

    /**
     * @brief Masks the meshes and lights visible to this camera.
     */
    Layers layers_;

    /**
     * @brief Preferred up direction in the same input space as the eye and target.
     * @details Set a finite nonzero vector to control roll when using LookAt(). A parallel
     * view selects an alternate up axis so the camera still has a usable basis.
     */
    Vec3 up_{0, 1, 0};

protected:

    /**
     * @brief Validates the clip range for a concrete projection.
     */
    Camera(float nearPlane, float farPlane, bool orthographic);

    /**
     * @brief Map an optional pixel tile to the corresponding part of the clip-plane bounds.
     * @param bounds Full-image bounds ordered left, right, bottom, top.
     * @return The corresponding bounds in the renderer's projection precision.
     */
    [[nodiscard]] std::array<float, 4> CropViewBounds(
        const std::array<double, 4>& bounds) const noexcept;

private:

    /**
     * @brief Resolve a camera input direction using the current up vector and optional mount.
     * @param direction Forward vector in world space or the mount's local input space.
     * @return Current eye and supplied orientation in world space.
     */
    [[nodiscard]] CameraPose ResolvePose(Vec3 direction) const;

    /**
     * @brief Forward offset independent of translation. A new lens faces local negative Z.
     */
    Vec3 direction_{0, 0, -1};

    /**
     * @brief Optional live scene transform. Weak ownership allows the camera to outlive a scene.
     */
    std::weak_ptr<const Object3D> mount_;

    /**
     * @brief Depth range in world units measured along the view axis.
     */
    float near_plane_, far_plane_;

    /**
     * @brief Selects orthographic projection and linear device depth.
     */
    bool orthographic_;

    /**
     * @brief Magnification relative to the original view bounds.
     */
    float zoom_{1};

    /**
     * @brief Optional projection rectangle applied after the lens and zoom.
     */
    std::optional<Detail::CameraViewOffset> view_offset_;
};

}  // namespace XOS::Nerion

#endif
