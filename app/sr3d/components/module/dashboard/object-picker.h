/**
 * @file object-picker.h
 * @brief Retain world bounds separately from the reusable local triangle index.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_OBJECT_PICKER_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_OBJECT_PICKER_H

#include "components/nerion/scene/query/raycast-index.h"
#include "components/nerion/scene/query/raycaster.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace XOS::Sr3d::Detail {

/**
 * @brief A transformed document bound. The caller owns the node until invalidation.
 */
struct PickBox {
    const Nerion::Object3D* root_{};
    glm::vec3               center_{};
    glm::vec3               half_{};
    /**
     * @brief Deformed geometry needs a precise ray test even outside its rest bounds.
     */
    bool animated_{};
};

/**
 * @brief Query one dashboard between edits. Workers only read stable scene objects.
 */
class ObjectPicker final {
public:

    using Hit = std::optional<std::pair<int, Nerion::RayIntersection>>;

    /**
     * @brief Discard world coordinates before replacing or moving any root.
     */
    void Reset() noexcept {
        boxes_.clear();
        groups_.clear();
        dirty_.clear();
    }

    /**
     * @brief Refresh only the group containing a modified root on the next request.
     * @param index Document slot whose world placement or extent changed.
     */
    void Dirty(std::size_t index);

    /**
     * @brief Resolve stale world boxes in parallel and reuse them across camera motion.
     * @param count Current document size.
     * @param read Synchronous, thread-safe provider of the specified root's box.
     */
    void Prepare(std::size_t count, const std::function<PickBox(std::size_t)>& read);

    /**
     * @brief Perform an exact nearest pick, resolving ties in document order.
     * @param ray World-space pointer ray with the current camera and layer mask.
     * @return Document index and surface hit, empty for a background click.
     */
    [[nodiscard]] Hit Nearest(const Nerion::Raycaster& ray);

    /**
     * @brief Project centers through the live off-center lens, including the rectangle boundary.
     * @param view Snapshot of the actual perspective or orthographic viewport.
     * @param rect Sorted left, top, right and bottom coordinates in logical pixels.
     * @param eligible Read-only document predicate for live visibility and locking.
     * @return Eligible indices in ascending document order.
     */
    [[nodiscard]] std::vector<int> Box(
        const Nerion::Detail::CameraViewport& view,
        glm::vec4                             rect,
        const std::function<bool(int)>&       eligible) const;

private:

    /**
     * @brief Bound contiguous groups together so large misses avoid touching individual roots.
     */
    static constexpr std::size_t group_size_ = 64;
    std::vector<PickBox>         boxes_, groups_;
    std::vector<std::size_t>     dirty_;
    /**
     * @brief Local surfaces are independent of object transforms, zoom and camera orientation.
     */
    Nerion::RaycastIndex surfaces_;
};
}
#endif
