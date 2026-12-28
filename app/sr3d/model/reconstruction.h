/**
 * @file reconstruction.h
 * @brief Report actual grid resolution and keep rebuilt geometry isolated until acceptance.
 */
#ifndef APP_SR3D_MODEL_RECONSTRUCTION_H
#define APP_SR3D_MODEL_RECONSTRUCTION_H
#include "components/turbo-shape/sculpter/adapter/rebuild.h"
#include "components/turbo-shape/tris/quad-report.h"
#include <memory>
#include <cstddef>
#include <stop_token>

namespace XOS::Sr3d::Detail {
struct ProjectPart;
struct MeshVersion;

/** @brief A failed or cancelled operation never contains a candidate. */
struct Reconstruction {
    using Error = TS::Sculpter::RebuildResult::Error;
    std::shared_ptr<const MeshVersion> candidate_;
    float                              spacing_                                = 0;
    Error                              error_                                  = Error::INVALID;
    bool                               solid_                                  = false;
    bool                               sealed_                                 = false;
    bool                               filtered_                               = false;
    /**
     * @brief Optional object-mode comparison and the solid solver's acceptance measurements.
     */
    std::shared_ptr<const struct RemeshPreview> comparison_;
    TS::QuadStatus                             status_    = TS::QuadStatus::EMPTY;
    double                                     deviation_ = 0;
    bool                                       water_     = false;

    bool                               operator==(const Reconstruction&) const = default;
};

/** @brief Resolve a sparse signed field in millimeters independently of object transforms. */
[[nodiscard]] Reconstruction Reconstruct(
    const ProjectPart& part,
    float              spacing,
    bool               closeOpen,
    std::stop_token    stop         = {},
    bool               fillCavities = false);
}
#endif
