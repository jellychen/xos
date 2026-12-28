/**
 * @file sculpt.h
 * @brief Window-independent sculpt inputs expressed in object space.
 */
#ifndef APP_SR3D_MODEL_SCULPT_H
#define APP_SR3D_MODEL_SCULPT_H

#include "mesh-version.h"
#include "components/turbo-shape/sculpter/stroke/ray.h"
#include <chrono>
#include <functional>
#include <optional>
#include <stop_token>

namespace XOS::Sr3d::Detail {

using SculptRay = TS::Sculpter::StrokeRay;

/** @brief Immutable policy for one stroke or whole-object reconstruction. */
struct SculptSettings {
    int      brush_             = 6;
    int      symmetry_          = 0;
    int      mask_              = 0;
    int      strength_          = 50;
    double   spacing_           = 20;
    int      falloff_           = 55;
    bool     adaptive_          = false;
    bool     invert_            = false;
    float    voxel_             = 0;
    bool     surface_only_      = true;
    bool     lock_boundary_     = false;
    float    detail_            = 0;
    uint32_t color_             = 0x4f96eb;
    int      group_             = 1;
    int      density_           = 25;
    bool     pressure_strength_ = true;
    bool     pressure_radius_   = false;
};

/** @brief Prefer a worker-built index over per-event triangle queries on larger objects. */
inline constexpr int kSculptProbeThreshold = 100000;

/** @brief Available physical grid spacings in millimeters. */
inline constexpr float kVoxelSizes[] = {.25f, .5f, 1.f, 2.f, 4.f, 8.f, 16.f};
using SculptResult                   = std::shared_ptr<const MeshVersion>;

/** @brief Read-only query on the last complete mesh, valid during a concurrent stroke. */
using SculptProbe = std::function<std::optional<glm::dvec3>(const SculptRay&)>;
struct SculptCache;
/** @brief Back pressure for preview creation only. Every scheduled dab is still applied. */
enum class SculptInputState { PAUSED, PENDING, BACKLOG, RELEASED };

/** @brief Wait until the next input or the preview deadline, then report queue pressure. */
using SculptIdle = std::function<SculptInputState(std::chrono::steady_clock::time_point)>;
[[nodiscard]] SculptProbe FreezeProbe(const SculptCache& cache);
/** @brief Prepare the sculpt index and optional triangle/quad tiles without changing history. */
bool PrimeSculpt(
    const std::shared_ptr<const Cage>& cage,
    const SculptResult&                original,
    SculptCache&                       cache,
    std::stop_token                    stop = {});

/**
 * @brief Build a checked candidate. Only the caller publishes the final version.
 * @details A live tiled stroke with an idle callback may deliver previews on a separate
 * worker while reading input. Deliveries are serialized and finish before this call returns.
 */
[[nodiscard]] SculptResult Sculpt(
    const std::shared_ptr<const Cage>&               cage,
    const SculptResult&                              original,
    const SculptSettings&                            settings,
    const std::function<std::optional<SculptRay>()>& next,
    const std::function<void(SculptResult)>&         preview,
    std::stop_token                                  stop,
    SculptCache*                                     cache        = nullptr,
    const SculptIdle&                                idle         = {},
    bool*                                            missedAnchor = nullptr);

/** @brief Share the topology bridge without leaking halfedge implementation into UI code. */
[[nodiscard]] std::shared_ptr<TS::Surface::Mesh> SculptSurface(const Cage& data);
/**
 * @brief Capture stable rings after the sculpt importer has normalized topology.
 * @param mesh Read-only sculpt surface, never mutated during capture.
 * @return A compact cage, or null for an invalid surface.
 */
[[nodiscard]] std::shared_ptr<const Cage> SculptCage(const TS::Surface::Mesh& mesh);

/** @brief Package the current isolated surface for the renderer and document history. */
[[nodiscard]] SculptResult SculptDisplay(const std::shared_ptr<TS::Surface::Mesh>& mesh);

}
#endif
