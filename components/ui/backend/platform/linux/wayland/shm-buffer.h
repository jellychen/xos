/**
 * @file shm-buffer.h
 * @brief Owns one reusable Wayland shared-memory raster buffer.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_SHM_BUFFER_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_SHM_BUFFER_H

#include <wayland-client.h>

#include <cstddef>
#include <cstdint>
#include <functional>

class SkPixmap;

namespace XOS::UI::Detail {

/**
 * @brief Holds a private mapped buffer until the compositor releases its current frame.
 */
class ShmBuffer final {
public:

    /**
     * @brief Allocate one shared 32-bit raster buffer.
     * @param shm Wayland shared-memory global borrowed for this buffer's lifetime.
     * @param width Physical pixel width.
     * @param height Physical pixel height.
     * @param release Receiver called when the compositor releases a submitted frame.
     * @param format XRGB8888 for opaque content or ARGB8888 for premultiplied alpha.
     */
    ShmBuffer(
        wl_shm*               shm,
        int                   width,
        int                   height,
        std::function<void()> release,
        std::uint32_t         format = WL_SHM_FORMAT_XRGB8888);

    /**
     * @brief Release the native buffer and unmap the client memory.
     */
    ~ShmBuffer();

    /**
     * @brief Check whether this raster can be attached for the requested size.
     * @param width Physical pixel width.
     * @param height Physical pixel height.
     * @return True for a matching buffer which the compositor has released.
     */
    [[nodiscard]] bool CanReuse(int width, int height) const noexcept;

    /**
     * @brief Rebind a compositor-released slot to a new physical raster size.
     * @param width Requested width in pixels.
     * @param height Requested height in pixels.
     * @return True when the slot owns an idle buffer of that size.
     */
    [[nodiscard]] bool Resize(int width, int height);

    /**
     * @brief Check whether the compositor still owns this buffer.
     * @return True between attachment and release.
     */
    [[nodiscard]] bool IsBusy() const noexcept;

    /**
     * @brief Map an exclusive window with a transparent buffer before the first frame callback.
     * @return Buffer containing the transparent surface, or null on failure.
     */
    [[nodiscard]] wl_buffer* ClearTransparent() noexcept;

    /**
     * @brief Copy raster pixels and mark the buffer unavailable until release.
     * @param pixels Matching BGRA raster.
     * @return Borrowed buffer for surface attachment, or null if allocation failed.
     */
    [[nodiscard]] wl_buffer* CopyPixels(const SkPixmap& pixels) noexcept;

private:

    /**
     * @brief Reuse, grow or replace the idle slot's mapped storage as needed.
     * @param bytes Minimum bytes for the next raster.
     * @return True when the current pool has room for the raster.
     */
    [[nodiscard]] bool EnsureStorage(std::size_t bytes);

    /**
     * @brief Release the buffer, shared pool and client-side storage in that order.
     */
    void ResetStorage() noexcept;

    /**
     * @brief Mark the buffer reusable when the compositor is done.
     * @param data Borrowed ShmBuffer.
     * @param buffer Released Wayland buffer.
     */
    static void OnRelease(void* data, wl_buffer* buffer);

    /**
     * @brief Shared-memory allocator borrowed from the Wayland connection.
     */
    wl_shm* shm_ = nullptr;

    /**
     * @brief Size-independent protocol pool retained across released buffer generations.
     */
    wl_shm_pool* pool_ = nullptr;

    /**
     * @brief Owned native buffer proxy submitted to the compositor.
     */
    wl_buffer* buffer_ = nullptr;

    /**
     * @brief Client mapping of the shared memory, or null if unavailable.
     */
    void* mapping_ = nullptr;

    /**
     * @brief Capacity in bytes of the client mapping and compositor pool.
     */
    std::size_t capacity_ = 0;

    /**
     * @brief Owned file descriptor used to grow the shared pool.
     */
    int fd_ = -1;

    /**
     * @brief Protocol color format used for every generation of this slot.
     */
    std::uint32_t format_ = WL_SHM_FORMAT_XRGB8888;

    /**
     * @brief Physical raster width.
     */
    int width_ = 0;

    /**
     * @brief Physical raster height.
     */
    int height_ = 0;

    /**
     * @brief True from attachment until compositor release.
     */
    bool busy_ = false;

    /**
     * @brief UI-thread notification when the compositor releases a submitted frame.
     */
    std::function<void()> release_;
};

}

#endif
