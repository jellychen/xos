/**
 * @file memory.h
 * @brief Foreground shared frames and the independent shared memory namespace.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_MEMORY_H
#define MINIOS_PROCESS_FOREGROUND_MEMORY_H

#include "fs/vfs.h"
#include "process/foreground-shared-page.h"

namespace XOS::MiniOS::Detail {

struct ForegroundImage;
struct ForegroundMemoryView;

/**
 * @brief Allocates a zeroed frame and an identity that survives virtual address reuse.
 * @return One owned reference or null without a partial allocation.
 */
[[nodiscard]] ForegroundSharedPage* CreateSharedPage() noexcept;

/**
 * @brief Drops one reference, returning the last frame and its metadata together.
 * @param page Shared frame held by an image or a named object.
 */
void ReleaseSharedPage(ForegroundSharedPage& page) noexcept;

/**
 * @brief Opens or unlinks a validated single-component shared memory name.
 * @param name Checked absolute name, including the leading slash.
 * @param flags Access mode and creation flags for open.
 * @param mode Permission bits to record on creation.
 * @param node Reserved descriptor backend, or null to remove just the name.
 * @return Zero or a negative error without publishing a failed open.
 */
[[nodiscard]] int
AccessForegroundMemory(const char* name, unsigned flags, unsigned mode, VfsNode* node) noexcept;

/**
 * @brief Identifies open objects backed by individual shared frames.
 * @param node Live file description.
 * @return True for the shared memory backend.
 */
[[nodiscard]] bool IsForegroundMemory(const VfsNode& node) noexcept;

/**
 * @brief Stops worker slices before changing live translations during a resize.
 * @return Active image whose translations are installed on the primary processor.
 */
[[nodiscard]] ForegroundImage& QuiesceForegroundMemory() noexcept;

/**
 * @brief Reserves a named page or an inaccessible slot beyond the current end.
 * @param image Destination window, inaccessible to other processors during setup.
 * @param index Free slot in the window.
 * @param node Open shared object.
 * @param offset Aligned byte offset within or beyond the backing store.
 * @param shared True for a shared alias, false for a private snapshot.
 * @return False on allocation failure without retaining any resources.
 */
[[nodiscard]] bool MapForegroundMemory(
    ForegroundImage& image,
    unsigned         index,
    const VfsNode&   node,
    size_t           offset,
    bool             shared) noexcept;

/**
 * @brief Inherits a named page and its reservation without copying shared data.
 * @param image Child window under construction.
 * @param source Live parent view, possibly without a resident frame.
 * @return False if the child reservation could not be created.
 */
[[nodiscard]] bool CloneForegroundMemory(
    ForegroundImage&            image,
    const ForegroundMemoryView& source) noexcept;

/**
 * @brief Drops a reservation before its image releases the last local frame reference.
 * @param view Reservation being unmapped.
 */
void UnlinkForegroundView(ForegroundMemoryView& view) noexcept;

/**
 * @brief Copies a byte range already bounded by the object length.
 * @param node Live shared memory description.
 * @param offset First object byte to read.
 * @param destination Checked supervisor alias of the caller's buffer.
 * @param count Number of bytes to copy.
 */
void ReadForegroundMemory(
    const VfsNode& node,
    size_t         offset,
    void*          destination,
    size_t         count) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
