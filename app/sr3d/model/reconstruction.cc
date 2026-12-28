/**
 * @file reconstruction.cc
 * @brief Adapt a document part to a standalone Turbo Shape reconstruction.
 */
#include "reconstruction.h"
#include "inspection.h"
#include "world-geometry.h"
#include "sculpt.h"
#include "sculpt-tiles.h"
#include "soup/soup.h"
#include "sculpter/sculpter.h"
#include "surface/mesh.h"
#include <cmath>
#include <glm/matrix.hpp>

namespace XOS::Sr3d::Detail {
using Error = Reconstruction::Error;

Reconstruction Reconstruct(
    const ProjectPart& part,
    float              spacing,
    bool               closeOpen,
    std::stop_token    stop,
    bool               fillCavities) {
    if (part.version_ && part.version_->levels_) {
        return {.error_ = Reconstruction::Error::CHANNELS};
    }
    if (part.version_ && part.version_->tiles_) {
        auto current  = part;
        current.cage_ = ResolveCage(*part.version_);
        current.version_.reset();
        return Reconstruct(current, spacing, closeOpen, stop, fillCavities);
    }
    Reconstruction result;
    result.solid_ = fillCavities;
    if (!std::isfinite(spacing) || spacing <= 0 || stop.stop_requested()) {
        return result;
    }
    // Remove translation before rasterizing to preserve precision far from the origin.
    auto centered      = part;
    centered.world_[3] = glm::vec4(0, 0, 0, 1);
    // Reflect the grid frame for mirrored instances so local winding stays outward.
    if (glm::determinant(centered.world_) < 0) {
        for (int i = 0; i < 3; ++i) {
            centered.world_[i].x *= -1;
        }
    }
    Cage data;
    if (!AppendWorld(data, centered) || data.corners_.empty() || stop.stop_requested()) {
        return result;
    }
    auto       soup  = SoupFrom(data);
    const auto small = data.corners_.size() < 300000;
    data             = {};
    auto built       = TS::Sculpter::Rebuild(
        soup, spacing, closeOpen, fillCavities, stop, glm::inverse(glm::mat3(centered.world_)));
    result.spacing_  = built.spacing_;
    result.error_    = built.error_;
    result.filtered_ = built.filtered_;
    if (auto mesh = std::move(built.mesh_)) {
        if (part.cage_->channels_) {
            const auto source = SculptSurface(*part.cage_);
            if (!source || !TS::Sculpter::Session::TransferChannels(*source, *mesh)) {
                result.error_ = Error::CHANNELS;
                return result;
            }
        }
        result.error_ = Error::EXTRACTION;
        if (stop.stop_requested()) {
            return result;
        }
        result.candidate_ = SculptDisplay(mesh);
        if (result.candidate_) {
            result.error_ = Error::NONE;
            return result;
        }
    }
    // If direct sampling cannot infer a solid, try closing small broken components on a copy.
    if (result.error_ == Error::EXTRACTION && closeOpen && !fillCavities &&
        !stop.stop_requested() && !part.cage_->channels_ && small) {
        const auto checked = InspectPart(part, true, true, stop);
        if (checked.candidate_) {
            auto fixed     = part;
            fixed.cage_    = checked.candidate_->cage_;
            fixed.version_ = checked.candidate_;
            result         = Reconstruct(fixed, spacing, false, stop);
            result.sealed_ = true;
        }
    }
    return result;
}
}
