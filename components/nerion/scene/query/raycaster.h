/**
 * @file raycaster.h
 * @brief Cast a world ray through a scene, optionally constructed from camera coordinates.
 */

#ifndef NXR_SCENE_QUERY_RAYCASTER_H
#define NXR_SCENE_QUERY_RAYCASTER_H

#include "../layers.h"
#include "../camera/viewport.h"
#include "../../core/spatial/ray.h"
#include "intersection.h"

#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace XOS::Nerion {

class Camera;
class RaycastIndex;

/**
 * @brief Select scene geometry using a ray without submitting work to a graphics device.
 * @details Use SetFromCamera(pointer, camera, aspect) followed by IntersectObject(scene).
 * All scene reads follow the same edit-between-recordings rule as native rendering.
 */
class Raycaster final {
public:

    /**
     * @brief Start with a ray at the origin pointing along local negative Z.
     */
    Raycaster() = default;

    /**
     * @brief Initialize a ray plus its world-space distance limits.
     * @param origin World-space origin.
     * @param direction Finite nonzero direction, normalized by the constructor.
     * @param nearDistance Minimum distance along the ray.
     * @param farDistance Maximum distance or positive infinity.
     */
    Raycaster(
        Vec3   origin,
        Vec3   direction,
        double nearDistance = 0,
        double farDistance  = std::numeric_limits<double>::infinity());

    /**
     * @brief Replace the current ray and normalize its direction.
     * @param origin Finite world-space origin.
     * @param direction Finite nonzero world direction.
     * @throws std::invalid_argument If either field is invalid.
     */
    void Set(Vec3 origin, Vec3 direction);

    /**
     * @brief Set a picking ray from the camera and normalized device coordinates.
     * @param coordinates NDC with (-1, -1) at the lower left and (1, 1) at the upper right.
     * @param camera Camera supplying its current pose, zoom, and view offset.
     * @param aspect Physical width divided by height of the selected View.
     * @throws std::invalid_argument If the camera or size cannot define a ray.
     */
    void SetFromCamera(Vec2 coordinates, const Camera& camera, float aspect = 1);

    /**
     * @brief Supply a camera for billboards and LOD while keeping the current ray.
     * @param camera Camera whose pose is copied for subsequent queries.
     */
    void SetCamera(const Camera& camera);

    /**
     * @brief Configure a ray that can also hit constant-size transformer handles.
     * @param coordinates Normalized device coordinates with positive Y pointing up.
     * @param camera Camera supplying the resolved pose and projection.
     * @param viewport Logical width and height of the receiving view.
     * @throws std::invalid_argument If the coordinates or dimensions are invalid.
     */
    void SetFromCamera(Vec2 coordinates, const Camera& camera, PixelSize viewport);

    /**
     * @brief Supply a pixel projection for an existing world-space ray.
     * @param camera Camera displaying the control.
     * @param viewport Logical width and height of the receiving view.
     * @throws std::invalid_argument If either dimension is nonpositive.
     */
    void SetCamera(const Camera& camera, PixelSize viewport);

    /**
     * @brief Test one scene or scene node, optionally visiting all descendants.
     * @param object Scene or the node that roots the visual query.
     * @param recursive Whether to include descendants.
     * @return Hits from nearest to farthest. A direct hit on the borrowed root is borrowed.
     */
    [[nodiscard]] std::vector<RayIntersection> IntersectObject(
        const Object3D& object,
        bool            recursive = true) const;

    /**
     * @brief Find only the nearest visible intersection, retaining authored tie order.
     * @param object Root borrowed for this query, including its descendants.
     * @param index Reusable local triangle bounds shared by the viewport's queries.
     * @return The same first hit as IntersectObject, or no value on a miss.
     */
    [[nodiscard]] std::optional<RayIntersection> IntersectFirst(
        const Object3D& object, RaycastIndex& index) const;

    /**
     * @brief Test one owned node while retaining hits on that node and its descendants.
     * @param object Scene or node retained for the duration of the query.
     * @param recursive Whether to visit descendants.
     * @return Hits from nearest to farthest with their node owners.
     */
    [[nodiscard]] std::vector<RayIntersection> IntersectObject(
        const std::shared_ptr<const Object3D>& object,
        bool                                   recursive = true) const;

    /**
     * @brief Test a list of nodes, such as Scene::Children(), with a single sorted result.
     * @param objects Owned scene nodes.
     * @param recursive Whether to visit descendants of each node.
     * @return Hits sorted by distance.
     */
    [[nodiscard]] std::vector<RayIntersection> IntersectObjects(
        std::span<const std::shared_ptr<Object3D>> objects,
        bool                                       recursive = true) const;

    /**
     * @brief World origin and normalized direction for the query.
     */
    [[nodiscard]] Vec3 Origin() const noexcept {
        return ray_.Origin();
    }

    /**
     * @brief Current normalized world direction.
     */
    [[nodiscard]] Vec3 Direction() const noexcept {
        return ray_.Direction();
    }

    /**
     * @brief Borrow the underlying half-line for standalone ray math.
     */
    [[nodiscard]] const Ray& GetRay() const noexcept {
        return ray_;
    }

    /**
     * @brief Accept hits at distances between these world-space limits, inclusive.
     */
    double near_{};
    double far_{std::numeric_limits<double>::infinity()};

    /**
     * @brief Camera-independent layer filter. A node must share at least one selected bit.
     */
    Layers layers_;

    /**
     * @brief World-space distances within which a line or point can be picked.
     */
    double line_threshold_{1};
    double point_threshold_{1};

    /**
     * @brief Restrict picking to visible nodes and material slots when true.
     */
    bool visible_only_{};

private:

    /**
     * @brief Last copied camera pose and projection state, used for billboards and LOD.
     */
    std::optional<Detail::CameraViewport> camera_;

    /**
     * @brief Ray in world coordinates, with a unit-length direction.
     */
    Ray ray_;
};

}  // namespace XOS::Nerion
#endif
