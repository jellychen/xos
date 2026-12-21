/**
 * @file emissive-volume.h
 * @brief Bounded radiance proxies for adjacent, closed rectangular light sources.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_EMISSIVE_VOLUME_H
#define NXR_RENDER_POSTPROCESS_PASS_EMISSIVE_VOLUME_H

#include "../../core/matrix.h"

#include <glm/common.hpp>
#include <glm/mat3x3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Collapse touching light panels only when exact submission exceeds the light budget.
 * @details Coordinates use one orthonormal frame for the group. The opaque geometry remains
 * unchanged for visibility, camera rays and shadow maps.
 */
struct EmissiveVolume {
    /**
     * @brief Opposite corners in the common frame.
     */
    glm::vec3 low_{}, high_{};

    /**
     * @brief Linear outgoing radiance, averaged by surface coverage when combining panels.
     */
    glm::vec3 radiance_{};

    /**
     * @brief Verify that the triangles tile all six faces without holes or duplicated halves.
     * @param points Twelve triangles expressed in the common frame.
     * @return False for an open shell, skewed mesh, invalid coordinate or partial draw.
     */
    bool Fit(std::span<const glm::vec3, 36> points) noexcept {
        low_ = high_ = points.front();
        for (const auto& point : points) {
            /*
             * Reject invalid coordinates before taking extrema. A NaN can otherwise
             * disappear during a component-wise minimum or maximum.
             */
            if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) {
                return false;
            }
            low_  = glm::min(low_, point);
            high_ = glm::max(high_, point);
        }
        const auto extent = high_ - low_;
        if (glm::any(glm::lessThanEqual(extent, glm::vec3{0.0f}))) {
            return false;
        }

        /*
         * A corner has three binary coordinates. Each face needs exactly two
         * triangles whose missing corners are opposite ends of a diagonal.
         */
        std::array<unsigned, 6> missing{};
        for (std::size_t first = 0; first < points.size(); first += 3) {
            unsigned corners = 0;
            for (std::size_t vertex = first; vertex < first + 3; ++vertex) {
                const auto unit = (points[vertex] - low_) / extent;
                const auto bits = glm::step(glm::vec3{0.5f}, unit);
                if (!glm::all(glm::lessThanEqual(glm::abs(unit - bits), glm::vec3{1e-4f}))) {
                    return false;
                }
                const unsigned id = unsigned(bits.x) + 2 * unsigned(bits.y) + 4 * unsigned(bits.z);
                corners |= 1u << id;
            }

            constexpr std::array<unsigned, 6> faces{0x55, 0xaa, 0x33, 0xcc, 0x0f, 0xf0};
            bool                              found = false;
            for (std::size_t face = 0; face < faces.size(); ++face) {
                const unsigned gap = corners ^ faces[face];
                if (gap == 0 || (gap & (gap - 1)) != 0) {
                    continue;
                }
                if (!missing[face]) {
                    missing[face] = gap;
                } else {
                    const unsigned                    diagonal = gap | missing[face];
                    constexpr std::array<unsigned, 6> firstDiagonal{
                        0x41, 0x82, 0x21, 0x84, 0x09, 0x90};
                    if (diagonal != firstDiagonal[face] &&
                        diagonal != (faces[face] ^ firstDiagonal[face])) {
                        return false;
                    }
                    missing[face] = 0xff;
                }
                found = true;
                break;
            }
            if (!found) {
                return false;
            }
        }
        return std::all_of(
            missing.begin(), missing.end(), [](unsigned mask) { return mask == 0xff; });
    }

    /**
     * @brief Find a shared face, disallowing gaps, overlap and partial edges.
     * @param other Candidate neighboring volume in the same frame.
     * @return Axis normal to the common face, or -1 if a union would fill empty space.
     */
    [[nodiscard]] int SharedFace(const EmissiveVolume& other) const noexcept {
        const auto tolerance = glm::min(high_ - low_, other.high_ - other.low_) * 1e-4f;
        int        shared    = -1;
        for (int axis = 0; axis < 3; ++axis) {
            if (std::abs(low_[axis] - other.low_[axis]) <= tolerance[axis] &&
                std::abs(high_[axis] - other.high_[axis]) <= tolerance[axis]) {
                continue;
            }
            if (shared >= 0 || (std::abs(high_[axis] - other.low_[axis]) > tolerance[axis] &&
                                std::abs(low_[axis] - other.high_[axis]) > tolerance[axis])) {
                return -1;
            }
            shared = axis;
        }
        return shared;
    }

    /**
     * @brief Emit the rectangular exterior in world coordinates. Internal faces cannot emit out.
     * @param basis Orthonormal axes that map the common frame into the scene.
     * @param origin World-space origin used to keep source coordinates near zero.
     * @param records Four vectors per two-sided triangle, in the world lighting buffer format.
     */
    void Append(const glm::mat3& basis, const glm::vec3& origin, std::vector<glm::vec4>& records)
        const {
        std::array<glm::vec3, 8> corners;
        for (unsigned i = 0; i < corners.size(); ++i) {
            const glm::vec3 point{
                i & 1 ? high_.x : low_.x, i & 2 ? high_.y : low_.y, i & 4 ? high_.z : low_.z};
            corners[i] = origin + basis * point;
        }
        constexpr std::array<unsigned, 36> indices{0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5,
                                                   0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3,
                                                   0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6};
        for (std::size_t i = 0; i < indices.size(); i += 3) {
            records.emplace_back(corners[indices[i]], 1.0f);
            records.emplace_back(corners[indices[i + 1]], 0.0f);
            records.emplace_back(corners[indices[i + 2]], 0.0f);
            records.emplace_back(radiance_, 0.0f);
        }
    }
};

}  // namespace XOS::Nerion::Detail

#endif
