/**
 * @file dokan-mount.h
 * @brief Private Dokany ABI and per-mount lifetime.
 */

#ifndef STRATA_PLATFORM_WINDOWS_DOKAN_MOUNT_H
#define STRATA_PLATFORM_WINDOWS_DOKAN_MOUNT_H

#ifdef STRATA_HAS_DOKAN

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "drive.h"

#include "../session.h"

/*
 * The lean Win32 headers omit the NT status typedef on some toolchains.
 */
using NTSTATUS = long;

#include "dokany/dokan.h"

namespace XOS::Strata::Platform {

/**
 * @brief State borrowed by Dokany until the foreground driver loop returns.
 */
struct DokanMount {
    /**
     * @brief One live volume and its handle adapter.
     */
    Drive drive_;

    /**
     * @brief Registration owned by the volume.
     */
    Session& session_;

    /**
     * @brief Canonical uppercase drive root or absolute directory.
     */
    std::wstring point_;

    /**
     * @brief True between the mounted and unmounted callbacks.
     */
    std::atomic<bool> live_{false};
};

/**
 * @brief Build the file operation table without a link dependency on dokan2.dll.
 * @return Initialized table with unsupported operations left null.
 */
DOKAN_OPERATIONS DokanOperations() noexcept;

/**
 * @brief Resolve the context installed by the foreground loop.
 * @param info Per-request driver record.
 * @return Mount state valid through this callback.
 */
inline DokanMount& Context(PDOKAN_FILE_INFO info) noexcept {
    return *reinterpret_cast<DokanMount*>(info->DokanOptions->GlobalContext);
}

}

#endif
#endif
