/**
 * @file features.h
 * @brief Public host capabilities and optional native key storage.
 */

#ifndef STRATA_PLATFORM_FEATURES_H
#define STRATA_PLATFORM_FEATURES_H

#include "../fs/key-store.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace XOS::Strata::Platform {

/**
 * @brief Build-time capabilities. The actual mount may also require OS permissions.
 */
struct Features {
    /**
     * @brief Whether this build can serve a directory mount.
     */
    bool directory_ = false;

    /**
     * @brief Whether this driver accepts drive letters.
     */
    bool drive_ = false;
};

/**
 * @brief Open a scoped native secret provider when available.
 * @param scope Stable unique name dedicated to this volume.
 * @return Owned provider to delete after closing the volume, or null with errno set.
 */
[[nodiscard]] KeyStore* OpenKeyStore(const std::string& scope);

/**
 * @brief Report compiled mount support independently of runtime driver availability.
 * @return Driver features compiled into this build.
 */
[[nodiscard]] Features Capabilities() noexcept;

#ifdef STRATA_HAS_DOKAN
/**
 * @brief Check the Windows system Dokany library and running driver without mounting.
 * @return True if the minimum API is present and the kernel responds.
 */
[[nodiscard]] bool DokanAvailable() noexcept;
#endif

}

#endif
