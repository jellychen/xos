/**
 * @file cache-policy.h
 * @brief Resolve the same disk-scoped cache preferences in the settings UI and storage engine.
 */

#ifndef APP_POCKET_FOLDER_BIZ_STORAGE_CACHE_POLICY_H
#define APP_POCKET_FOLDER_BIZ_STORAGE_CACHE_POLICY_H

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace XOS::PocketFolder {

/**
 * @brief One shared cache limit. The first choice always follows installed memory.
 */
struct CachePolicy {
    /**
     * @brief Disk preference suffix and localized control identifier.
     */
    const char* key_;

    /**
     * @brief Stable setting strings. Numeric values are MiB and zero disables caching.
     */
    std::span<const std::string_view> choices_;

    /**
     * @brief On-demand ceiling in MiB for the automatic setting.
     */
    int automatic_;

    /**
     * @brief Match an explicit setting or fall back to automatic for absent or corrupt data.
     * @param setting Value stored under the disk identity.
     * @return Valid dropdown index.
     */
    [[nodiscard]] std::size_t Index(std::string_view setting) const noexcept {
        for (std::size_t i = 1; i < choices_.size(); ++i) {
            if (setting == choices_[i]) {
                return i;
            }
        }
        return 0;
    }

    /**
     * @brief Resolve a validated cache limit for the shared volume.
     * @param setting Saved setting in MiB, "auto" or empty for first use.
     * @return Nonnegative byte limit including zero when explicitly disabled.
     */
    [[nodiscard]] std::int64_t Bytes(std::string_view setting) const noexcept {
        const auto index = Index(setting);
        if (!index) {
            return static_cast<std::int64_t>(automatic_) << 20;
        }
        /*
         * Convert only a whitelisted decimal entry, never an arbitrary preference.
         */
        std::int64_t value = 0;
        for (const char digit : choices_[index]) {
            value = value * 10 + (digit - '0');
        }
        return value << 20;
    }
};

/**
 * @brief Choose stable limits at disk open, independent of transient memory pressure.
 * @param memory Physical bytes or zero to use the engine's 128 and 94 MiB defaults.
 * @return Content and metadata policies borrowing static choice arrays.
 */
[[nodiscard]] inline std::array<CachePolicy, 2> CachePolicies(std::uint64_t memory) noexcept {
    /*
     * Preserve legacy per-disk values. Both caches grow on demand and all workspaces
     * on this disk share the same pair of limits.
     */
    static constexpr std::string_view files[]{"auto", "0", "64", "128", "256", "512"};
    static constexpr std::string_view pages[]{"auto", "0", "32", "64", "94", "128"};
    constexpr std::uint64_t           gib      = 1ULL << 30;
    const int                         content  = !memory             ? 128
                                                 : memory < 8 * gib  ? 64
                                                 : memory < 16 * gib ? 128
                                                 : memory < 32 * gib ? 256
                                                                     : 512;
    const int                         metadata = !memory             ? 94
                                                 : memory < 8 * gib  ? 32
                                                 : memory < 16 * gib ? 64
                                                 : memory < 32 * gib ? 94
                                                                     : 128;
    return {
        CachePolicy{"cache", files,  content},
        CachePolicy{"pages", pages, metadata}
    };
}

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_STORAGE_CACHE_POLICY_H
