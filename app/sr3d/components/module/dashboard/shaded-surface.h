/**
 * @file shaded-surface.h
 * @brief Reversible display bindings for an immutable set of model buffers.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_SHADED_SURFACE_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_SHADED_SURFACE_H

#include "app/sr3d/model/normal-fans.h"

namespace XOS::Nerion {
class Mesh;
class Object3D;
}

namespace XOS::Sr3d::Detail {

/** @brief Keep UI nodes on the window thread, separate from cached normal computation. */
class ShadedSurface final {
public:

    /** @brief Capture the unshaded sub-tree before a comparison or overlay is attached. */
    ShadedSurface(
        const std::shared_ptr<Nerion::Object3D>& root,
        std::shared_ptr<const TileLayout>        layout);
    /** @brief Cancel pending evaluations and restore the original buffers on mode changes. */
    ~ShadedSurface();

    ShadedSurface(const ShadedSurface&)            = delete;
    ShadedSurface& operator=(const ShadedSurface&) = delete;

    /** @brief Return the original data for topology and file operations, ignoring preview meshes.
     */
    [[nodiscard]] const Nerion::Geometry* Source(const Nerion::Mesh& mesh) const noexcept;

    /** @brief Number of triangles used to decide whether a worker is required. */
    [[nodiscard]] std::size_t Triangles() const noexcept {
        return triangles_;
    }

    /** @brief The latest target may differ from the displayed value while work is pending. */
    [[nodiscard]] int Requested() const noexcept {
        return requested_;
    }

    /** @brief Only samples from the same live drag can be displayed between committed frames. */
    [[nodiscard]] std::uint64_t Gesture() const noexcept {
        return dragging_ ? gesture_ : 0;
    }

    /** @brief Reuse the adjacency while dragging and avoid rescheduling an identical request. */
    [[nodiscard]] std::shared_ptr<NormalFans> Request(int angle, bool dragging = false);
    /** @brief Apply a matching revision on the UI thread and ignore obsolete jobs. */
    bool Present(int angle, const NormalFans::Pieces& result, std::uint64_t gesture = 0);
    /** @brief Release the adjacency of a deselected object after its last frame arrives. */
    void RetainCache(bool retain);

    /** @brief Stop worker traversal when invalidating this geometry revision. */
    [[nodiscard]] std::stop_token Token() const noexcept {
        return stop_.get_token();
    }

private:

    /** @brief Retain weak links so a worker cannot prolong the life of renderer nodes. */
    void                                     Collect(const std::shared_ptr<Nerion::Object3D>& node);
    NormalFans::Pieces                       sources_;
    std::vector<std::weak_ptr<Nerion::Mesh>> targets_;
    std::shared_ptr<const TileLayout>        layout_;
    std::shared_ptr<NormalFans>              plan_;
    std::stop_source                         stop_;
    std::size_t                              triangles_ = 0;
    int                                      requested_ = -2;
    int                                      displayed_ = -2;
    std::uint64_t                            gesture_   = 0;
    bool                                     dragging_  = false;
    bool                                     retain_    = false;
};

}

#endif
