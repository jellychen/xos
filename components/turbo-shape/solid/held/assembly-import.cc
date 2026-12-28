/**
 * @file assembly-import.cc
 * @brief Publishes checked planar records without replacing their original numbering.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#include "held-kernel.h"

#include "solid/runtime/work-scope.h"
#include "solid/topo/body-data.h"

namespace XOS::TS::Solid {

/**
 * @brief Preserves native selection identifiers after checking all carried geometric data.
 * @param record Fully populated single-shell planar candidate.
 * @return Independent immutable snapshot on successful import.
 */
std::optional<HeldBody> HeldKernel::ImportPlanar(BodyRecord&& record) {
    auto rebuilt = Import(record);
    if (!rebuilt || WorkScope::Cancelled()) {
        return {};
    }

    /*
     * Import proves the boundary and computes measurements and triangulation.
     * Its normalized planes and edge order may differ from those on the wire.
     * Preserve the checked input charts and native indices in a private copy.
     */
    auto&       body   = rebuilt->body_.body_;
    const auto& source = *body.data_;
    if (source.patch_mass_ || source.shell_.geometry_ || source.shell_.seams_) {
        return {};
    }
    auto result          = std::make_shared<Detail::BodyData>();
    result->section_     = source.section_;
    result->height_      = source.height_;
    result->sketch_face_ = source.sketch_face_;
    result->centroid_    = source.centroid_;
    result->area_        = source.area_;
    result->volume_      = source.volume_;
    result->shell_       = std::move(record.shell_);
    result->triangles_   = source.triangles_;
    result->labels_      = source.labels_;
    result->corners_     = source.corners_;
    body.data_           = std::move(result);
    return std::move(rebuilt->body_);
}

}
