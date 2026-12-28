/**
 * @file signal-outputs.h
 * @brief Address register values shared by material channels and branch weights.
 */

#ifndef NXR_RENDER_SVM_SIGNAL_OUTPUTS_H
#define NXR_RENDER_SVM_SIGNAL_OUTPUTS_H

#include "view-response.h"

#include <array>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Final registers retained for a single leaf of a closure set.
 * @details A negative weight index selects the original uniform. Only channels
 * with a program read a register triple. Ordinary angular terms remain inline.
 */
struct SignalOutputs {
    /**
     * @brief Select an RGB register triple in place of the per-channel program offset.
     */
    static constexpr float kShared = -0.375f;

    /**
     * @brief Index of the final branch multiplier, or -1 for a constant.
     */
    int weight_{-1};

    /**
     * @brief Register numbers of the three raw outputs before endpoint remapping.
     */
    std::array<glm::uvec3, ViewResponse::COUNT> channels_{};

    /**
     * @brief Retain all curve endpoints and redirect the live program headers.
     * @param response Channel programs and inline terms of this leaf.
     * @param rows Fixed three-row slot records in device storage.
     */
    void Pack(const ViewResponse& response, std::span<glm::vec4, ViewResponse::COUNT * 3> rows)
        const noexcept;
};

}  // namespace XOS::Nerion::Detail

#endif
