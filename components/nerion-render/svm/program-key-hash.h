/**
 * @file program-key-hash.h
 * @brief Hash immutable material program layouts for the pipeline cache.
 */

#ifndef NXR_RENDER_SVM_PROGRAM_KEY_HASH_H
#define NXR_RENDER_SVM_PROGRAM_KEY_HASH_H

#include "program-key.h"

#include <functional>

namespace XOS::Nerion::Detail {

/**
 * @brief Hash a program using the same specialization fields as ProgramKey equality.
 */
class ProgramKeyHash final {
public:

    /**
     * @brief Combine channel shapes in material order.
     * @param key Immutable recipe for a device cache entry.
     * @return Bucket hash with a constant-time path for fixed shaders.
     */
    [[nodiscard]] std::size_t operator()(const ProgramKey& key) const noexcept {
        auto hash = std::hash<std::uint64_t>{}(key.state_);
        if (key.interpreted_) {
            hash ^= 0x85ebca6bu;
        }
        if (key.response_) {
            for (const auto& program : key.response_->programs_) {
                const auto value = program ? program->LayoutHash() : 0u;
                hash ^= value + 0x9e3779b9u + (hash << 6) + (hash >> 2);
            }
            if (const auto& normal = key.response_->normal_program_) {
                hash ^= normal->LayoutHash() + 0x9e3779b9u + (hash << 6) + (hash >> 2);
            }
        }
        return hash;
    }
};

}  // namespace XOS::Nerion::Detail

#endif
