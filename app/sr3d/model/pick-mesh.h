/**
 * @file pick-mesh.h
 * @brief Reusable picking data for one immutable polygon revision.
 */
#ifndef APP_SR3D_MODEL_PICK_MESH_H
#define APP_SR3D_MODEL_PICK_MESH_H

#include "topology.h"
#include "components/turbo-shape/occlusion/occlusion.h"

namespace XOS::Sr3d::Detail {

/** @brief Build each optional index once on the owning viewport thread before parallel reads. */
class PickMesh final {
public:

    /** @brief Retain the exact local geometry used to identify stale acceleration structures. */
    explicit PickMesh(std::shared_ptr<const Cage> cage) : cage_(std::move(cage)) {
    }

    /** @brief Return the complete polygon cage, including edges absent from display triangles. */
    [[nodiscard]] const Cage& Source() const {
        return *cage_;
    }

    /** @brief Return unique sorted edges, independent of winding or manifoldness. */
    [[nodiscard]] const PartIds& Edges();

    /** @brief Prepare two-sided triangles and a mapping back to editable polygon ids. */
    [[nodiscard]] std::shared_ptr<const TS::Occlusion> Surface();

    /** @brief Resolve the original face of a successful surface hit. */
    [[nodiscard]] std::uint32_t Face(std::uint32_t triangle) const {
        return faces_.empty() ? triangle : faces_[triangle];
    }

private:

    std::shared_ptr<const Cage>          cage_;
    PartIds                              edges_;
    std::shared_ptr<const TS::Occlusion> surface_;
    std::vector<std::uint32_t>           faces_;
};
}
#endif
