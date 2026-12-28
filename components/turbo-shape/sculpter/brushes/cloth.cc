/**
 * @file cloth.cc
 * @brief Applies local fabric forces followed by position-based stretch constraints.
 */

#include "operations.h"

#include "kernel.h"
#include "../stroke/batch.h"
#include "../stroke/scratch.h"

#include <cmath>
#include <limits>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Classifies fabric tools including boundary and pose handles.
 * @param tool Active brush preset.
 * @return True if the deformation must be followed by a cloth constraint solve.
 */
bool IsCloth(Tool tool) noexcept {
    switch (tool) {
    case Tool::BEND_BOUNDARY_CLOTH:
    case Tool::BEND_TWIST_CLOTH:
    case Tool::DRAG_CLOTH:
    case Tool::EXPAND_CONTRACT_CLOTH:
    case Tool::GRAB_CLOTH:
    case Tool::GRAB_PLANAR_CLOTH:
    case Tool::GRAB_RANDOM_CLOTH:
    case Tool::INFLATE_CLOTH:
    case Tool::PINCH_FOLDS_CLOTH:
    case Tool::PINCH_POINT_CLOTH:
    case Tool::PUSH_CLOTH:
    case Tool::STRETCH_MOVE_CLOTH:
    case Tool::TWIST_BOUNDARY_CLOTH:  return true;
    default:                          return false;
    }
}

/**
 * @brief Produces an external force or positional handle before cloth relaxation.
 * @param input Local frame and sample data.
 * @return Unconstrained movement of this point.
 */
glm::dvec3 ClothForce(const Input& input) noexcept {
    switch (input.tool_) {
    case Tool::DRAG_CLOTH:            return Grab(input) * 0.6;
    case Tool::EXPAND_CONTRACT_CLOTH: return glm::dvec3(0.);
    case Tool::GRAB_CLOTH:            return Grab(input);
    case Tool::GRAB_PLANAR_CLOTH:
        return (input.drag_ - input.normal_ * glm::dot(input.drag_, input.normal_)) *
               input.strength_;
    case Tool::GRAB_RANDOM_CLOTH: {
        /*
         * A continuous spatial phase avoids random changes between samples or workers.
         */
        const auto phase = glm::dot(input.offset_ / input.radius_, glm::dvec3(17, 23, 7));
        return Grab(input) * (0.8 + 0.2 * std::cos(phase));
    }
    case Tool::INFLATE_CLOTH:     return Inflate(input);
    case Tool::PINCH_FOLDS_CLOTH: {
        const auto across = glm::cross(input.normal_, input.drag_);
        if (!(glm::length(across) > 0.0)) {
            return glm::dvec3(0.0);
        }
        const auto axis = glm::normalize(across);
        return -axis * (glm::dot(input.offset_, axis) * 0.5 * input.strength_);
    }
    case Tool::PINCH_POINT_CLOTH: return -input.offset_ * (0.5 * input.strength_);
    case Tool::PUSH_CLOTH:        return -0.2 * Draw(input);
    case Tool::STRETCH_MOVE_CLOTH:
        return Grab(input) +
               input.offset_ * (glm::length(input.drag_) / input.radius_ * input.strength_);
    default: return glm::dvec3(0.0);
    }
}

/**
 * @brief Relax fabric edges against their rest lengths using simultaneous Jacobi iterations.
 * @param source Geometry before external forces.
 * @param footprint Active constraints and in-place velocity-free position corrections.
 * @param stop Abort between iterations or during the local index build.
 * @throws std::bad_alloc If the patch workspace cannot be allocated.
 */
void SolveCloth(const SculptMesh& source, Footprint& footprint, const std::stop_token& stop) {
    auto&                       hits   = footprint.hits_;
    constexpr auto              pinned = std::numeric_limits<Surface::IndexType>::max();
    Scratch<Surface::IndexType> indices(pinned);
    indices.Resize(source.VerticesSize());
    for (size_t i = 0; i < hits.size(); ++i) {
        if (stop.stop_requested()) {
            return;
        }
        indices.Touch(hits[i].vertex_.Index()) = static_cast<Surface::IndexType>(i);
    }

    /*
     * Only expand/contract changes rest lengths. Both endpoints must agree on
     * the target, and a protected endpoint contributes no strain.
     */
    const double            strain = footprint.brush_.tool_ == Tool::EXPAND_CONTRACT_CLOTH
                                         ? .05 * footprint.brush_.strength_ * footprint.sample_.pressure_
                                         : 0.;
    std::vector<glm::dvec3> buffer(hits.size());
    constexpr int           iterations = 6;
    static_assert(iterations % 2 == 0);
    for (int round = 0; round < iterations && !stop.stop_requested(); ++round) {
        /*
         * Alternate destinations so the final displacements land in the hits.
         * The worker barrier separates writes from reads in the following pass.
         */
        const bool readHits = round % 2 == 0;
        const auto shift    = [&](size_t i) { return readHits ? hits[i].delta_ : buffer[i]; };
        SculptFor(hits.size(), 512, [&](size_t i) {
            if (stop.stop_requested()) {
                return;
            }
            const auto& hit   = hits[i];
            const auto  delta = shift(i);
            glm::dvec3  correction(0.);
            unsigned    degree = 0;
            for (auto neighbor : source.Vertices(hit.vertex_)) {
                const auto   adjacent = indices.Get(neighbor.Index());
                const bool   fixed    = adjacent == pinned;
                const auto   original = Position(source, neighbor) - hit.point_;
                const auto   edge   = original + (fixed ? glm::dvec3(0.) : shift(adjacent)) - delta;
                const double length = glm::length(edge);
                if (length > 0.) {
                    double rest = glm::length(original);
                    if (strain != 0.) {
                        const double weight =
                            fixed ? 0. : hits[adjacent].peak_ * hits[adjacent].freedom_;
                        rest *= 1. + strain * (hit.peak_ * hit.freedom_ + weight);
                    }
                    correction += (fixed ? 1. : .5) * (1. - rest / length) * edge;
                    ++degree;
                }
            }
            auto& result = readHits ? buffer[i] : hits[i].delta_;
            result       = delta + correction * (hit.freedom_ / std::max(1u, degree));
        });
    }
}

}
