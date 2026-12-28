/**
 * @file stored-body.h
 * @brief Carries a versioned cache entry with optional local numbering.
 * @details C++20 adaptation of SolidCraft loopback and SolidCore native records. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_STORED_BODY_H
#define TS_SOLID_HELD_STORED_BODY_H

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Stores the loopback version and an unwrapped SolidCore SCBREP05 shape payload.
 * @details The first two fields are the wire contract. Retain the local maps beside them to
 * preserve local selection indices across a cache hit.
 */
struct StoredBody {
    /**
     * @brief Exact SolidCraft loopback version required by this adapter.
     * @return Stable wire-format identifier.
     */
    [[nodiscard]] static constexpr std::string_view Version() noexcept {
        return "loopback (solidcraft-kernel 0.68.0)";
    }

    /**
     * @brief Version of the writer followed by its uncompressed native binary.
     */
    std::string version_;
    std::string bytes_;

    /**
     * @brief Optional native vertex and edge numbers indexed by canonical record number.
     */
    std::vector<std::uint32_t> vertex_ids_{};
    std::vector<std::uint32_t> edge_ids_{};

    /**
     * @brief Native uniform placement tolerance, zero when individual budgets are used.
     */
    double placement_zone_ = 0.;
};

}

#endif
