/**
 * @file remesh-preview.h
 * @brief Prepare immutable object-space geometry for a split reconstruction review.
 */
#ifndef APP_SR3D_MODEL_REMESH_PREVIEW_H
#define APP_SR3D_MODEL_REMESH_PREVIEW_H

#include "reconstruction.h"
#include "remesh-settings.h"

namespace XOS::Nerion {
class Geometry;
}

namespace XOS::Sr3d::Detail {

/**
 * @brief Share the original surface and real polygon boundaries across all comparison views.
 */
struct RemeshPreview {
    /**
     * @brief Source surface, before and after edge buffers built on the worker.
     */
    std::shared_ptr<const Nerion::Geometry> source_;
    std::shared_ptr<const Nerion::Geometry> candidate_;
    std::shared_ptr<const Nerion::Geometry> before_;
    std::shared_ptr<const Nerion::Geometry> after_;
    /**
     * @brief Polygon counts before render tessellation.
     */
    std::size_t original_ = 0;
    std::size_t result_   = 0;
};

/**
 * @brief Build a checked replacement and its comparison buffers off the UI thread.
 * @param part Immutable snapshot of the selected object and placement.
 * @param settings User-selected method, resolution and feature protection.
 * @param stop Discard intermediate work when a request is superseded.
 * @return A candidate only on complete success. The source remains owned by the document.
 */
[[nodiscard]] Reconstruction RemeshObject(
    const ProjectPart&    part,
    const RemeshSettings& settings,
    std::stop_token       stop = {});

}

#endif
