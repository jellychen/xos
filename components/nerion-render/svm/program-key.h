/**
 * @file program-key.h
 * @brief Cache specialized shader stages by fixed state and the emitted instruction layout.
 */

#ifndef NXR_RENDER_SVM_PROGRAM_KEY_H
#define NXR_RENDER_SVM_PROGRAM_KEY_H

#include "view-response.h"

#include <cstdint>
#include <memory>

namespace XOS::Nerion::Detail {

/**
 * @brief Retain the immutable shape of a program without pinning the graph or its textures.
 * @details The shared interpreter and fixed shader both omit the layout. Every operand read from a
 * uniform stays outside the key, even when the author publishes a new snapshot.
 */
struct ProgramKey {
    /**
     * @brief Device-specific raster or fragment specialization.
     */
    std::uint64_t state_{};

    /**
     * @brief Nonempty only for generated shader stages.
     */
    std::shared_ptr<const ViewResponse> response_;

    /**
     * @brief Use a single interpreter for many distinct layouts in the same draw range.
     */
    bool interpreted_{};

    /**
     * @brief Resolve hash collisions by comparing the exact register streams in channel order.
     * @param other Candidate pipeline or shader key.
     * @return True when both requests compile to the same code.
     */
    [[nodiscard]] bool operator==(const ProgramKey& other) const noexcept {
        if (state_ != other.state_ || interpreted_ != other.interpreted_) {
            return false;
        }
        if (response_ == other.response_) {
            return true;
        }
        if (!response_ || !other.response_) {
            return false;
        }

        /*
         * The slot selects the destination in the generated fragment function.
         * Never interchange equal code attached to different surface inputs.
         */
        const auto sameLayout = [](const auto& a, const auto& b) noexcept {
            return a == b ||
                   (a && b && a->LayoutHash() == b->LayoutHash() && a->Layout() == b->Layout());
        };
        for (unsigned i = 0; i < ViewResponse::COUNT; ++i) {
            if (!sameLayout(response_->programs_[i], other.response_->programs_[i])) {
                return false;
            }
        }
        return sameLayout(response_->normal_program_, other.response_->normal_program_);
    }
};

}  // namespace XOS::Nerion::Detail

#endif
