/**
 * @file cloth.cc
 * @brief Applies local fabric forces followed by position-based stretch constraints.
 */

#include "operations.h"

#include "kernel.h"
#include "base/parallel/parallel.h"

#include <cmath>
#include <unordered_map>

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
    case Tool::EXPAND_CONTRACT_CLOTH: return input.offset_ * (0.15 * input.strength_);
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
 * @brief Relaxes each edge against its rest length in simultaneous Jacobi iterations.
 * @param source Geometry before external forces.
 * @param footprint Active constraints and in-place velocity-free position corrections.
 */
void SolveCloth(const Surface::Mesh& source, Footprint& footprint) {
    auto&                                          hits = footprint.hits_;
    std::unordered_map<Surface::IndexType, size_t> indices;
    indices.reserve(hits.size());
    for (size_t i = 0; i < hits.size(); ++i) {
        indices.emplace(hits[i].vertex_.Index(), i);
    }

    /*
     * Each iteration reads the previous displacement vector only. Neighbors outside
     * the footprint, including fully masked vertices, are immovable anchors.
     */
    const auto&             lookup = indices;
    std::vector<glm::dvec3> next(hits.size());
    constexpr int           kIterations = 6;
    for (int iteration = 0; iteration < kIterations; ++iteration) {
        Base::ParallelFor(hits.size(), 512, [&](size_t i) {
            const auto& hit = hits[i];
            glm::dvec3  correction(0.0);
            unsigned    degree = 0;
            for (auto neighbor : source.Vertices(hit.vertex_)) {
                const auto   original = Position(source, neighbor) - hit.point_;
                const auto   it       = lookup.find(neighbor.Index());
                const bool   pinned   = it == lookup.end();
                const auto   shift    = pinned ? glm::dvec3(0.0) : hits[it->second].delta_;
                const auto   edge     = original + shift - hit.delta_;
                const double length   = glm::length(edge);
                if (length > 0) {
                    double rest = glm::length(original);
                    if (footprint.brush_.tool_ == Tool::EXPAND_CONTRACT_CLOTH) {
                        const double weight = pinned ? 0.0 : hits[it->second].peak_;
                        rest *= 1.0 + 0.05 * (hit.peak_ + weight) * footprint.brush_.strength_ *
                                          footprint.sample_.pressure_;
                    }
                    correction += (pinned ? 1.0 : 0.5) * (1.0 - rest / length) * edge;
                    ++degree;
                }
            }
            next[i] = hit.delta_ + correction * (hit.freedom_ / std::max(1u, degree));
        });
        for (size_t i = 0; i < hits.size(); ++i) {
            hits[i].delta_ = next[i];
        }
    }
}

}
