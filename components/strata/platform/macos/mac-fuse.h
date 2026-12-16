/**
 * @file mac-fuse.h
 * @brief Dynamically resolved macFUSE 2.9 entry points used only by the FSKit driver.
 */

#ifndef STRATA_PLATFORM_MACOS_MAC_FUSE_H
#define STRATA_PLATFORM_MACOS_MAC_FUSE_H

#include <fuse.h>

namespace XOS::Strata::Platform {

/**
 * @brief Keep the resolved library alive for the lifetime of all mount callbacks.
 */
struct MacFuse {
    /**
     * @brief Get the process-wide dispatch table after thread-safe initialization.
     * @return Complete table or an empty table when the bridge is unavailable.
     */
    [[nodiscard]] static const MacFuse& Library() noexcept;

    /**
     * @brief Read the macFUSE execution context for each file operation.
     */
    decltype(&::fuse_get_context) context_ = nullptr;

    /**
     * @brief Establish a channel with the requested mount backend.
     */
    decltype(&::fuse_mount) mount_ = nullptr;

    /**
     * @brief Bind the Strata callbacks and their volume to a channel.
     */
    decltype(&::fuse_new) create_ = nullptr;

    /**
     * @brief Serve requests until unmount.
     */
    decltype(&::fuse_loop) loop_ = nullptr;

    /**
     * @brief Detach the mount and release its channel.
     */
    decltype(&::fuse_unmount) unmount_ = nullptr;

    /**
     * @brief Destroy the callback registration after the loop exits.
     */
    decltype(&::fuse_destroy) destroy_ = nullptr;

    /**
     * @brief Release arguments allocated by the dynamically loaded library.
     */
    decltype(&::fuse_opt_free_args) free_ = nullptr;
};

}

#endif
