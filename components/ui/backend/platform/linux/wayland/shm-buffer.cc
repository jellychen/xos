/**
 * @file shm-buffer.cc
 * @brief Implements reusable shared memory for Wayland raster presentation.
 */

#include "shm-buffer.h"

#include "include/core/SkPixmap.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Allocate a private file descriptor for pixel sharing.
 * @param bytes Requested storage size.
 * @return Owned descriptor or -1 when allocation fails.
 */
int OpenStorage(std::size_t bytes) {
    /*
     * The compositor needs only the descriptor. An anonymous file also works without /dev/shm.
     */
    int fd = memfd_create("nxr-ui", MFD_CLOEXEC);
    if (fd < 0) {
        /*
         * Keep the POSIX path for older kernels and sandboxes that restrict memfd_create.
         */
        static std::atomic<unsigned int> kNextId{0};
        do {
            char name[64];
            std::snprintf(
                name,
                sizeof(name),
                "/nxr-ui-%ld-%u",
                static_cast<long>(getpid()),
                kNextId.fetch_add(1, std::memory_order_relaxed));
            fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
            if (fd >= 0) {
                shm_unlink(name);
            }
        } while (fd < 0 && errno == EEXIST);
    }
    if (fd >= 0 && ftruncate(fd, bytes) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

}

/**
 * @brief Construct shared backing and negotiate its native buffer.
 * @param shm Wayland shared-memory global.
 * @param width Physical width.
 * @param height Physical height.
 * @param release Release callback valid for the buffer lifetime.
 * @param format Native format for this shared raster.
 */
ShmBuffer::ShmBuffer(
    wl_shm*               shm,
    int                   width,
    int                   height,
    std::function<void()> release,
    std::uint32_t         format)
    : shm_(shm), format_(format), release_(std::move(release)) {
    static_cast<void>(Resize(width, height));
}

/**
 * @brief Retire the buffer and its backing storage.
 */
ShmBuffer::~ShmBuffer() {
    ResetStorage();
}

/**
 * @brief Release buffer and pool proxies before unmapping the client storage.
 */
void ShmBuffer::ResetStorage() noexcept {
    if (auto* buffer = std::exchange(buffer_, nullptr)) {
        wl_buffer_destroy(buffer);
    }
    if (auto* pool = std::exchange(pool_, nullptr)) {
        wl_shm_pool_destroy(pool);
    }
    if (auto* mapping = std::exchange(mapping_, nullptr)) {
        munmap(mapping, std::exchange(capacity_, 0));
    }
    if (const int fd = std::exchange(fd_, -1); fd >= 0) {
        close(fd);
    }
}

/**
 * @brief Preserve the existing SHM pool through ordinary resizes and bound capacity after shrink.
 * @param bytes Minimum number of bytes needed for the new pixels.
 * @return True when writable backing storage is available.
 */
bool ShmBuffer::EnsureStorage(std::size_t bytes) {
    const bool fits = bytes <= capacity_;
    if (fits && bytes >= capacity_ / 4) {
        return true;
    }
    if (pool_ && !fits) {
        /*
         * Reuse the fd and grow geometrically so a continuous enlargement needs few remaps.
         */
        const auto capacity =
            std::min<std::size_t>(INT_MAX, std::max(bytes, capacity_ + capacity_ / 2));
        if (ftruncate(fd_, capacity) != 0) {
            return false;
        }
        auto* memory = mmap(nullptr, capacity, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
        if (memory == MAP_FAILED) {
            return false;
        }
        wl_shm_pool_resize(pool_, static_cast<int>(capacity));
        munmap(mapping_, capacity_);
        mapping_  = memory;
        capacity_ = capacity;
        return true;
    }

    /*
     * The protocol cannot shrink a pool. Replace it only after a large size reduction.
     */
    const int fd = OpenStorage(bytes);
    if (fd < 0) {
        return fits;
    }
    auto* memory = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (memory == MAP_FAILED) {
        close(fd);
        return fits;
    }
    auto* pool = wl_shm_create_pool(shm_, fd, static_cast<int>(bytes));
    if (!pool) {
        munmap(memory, bytes);
        close(fd);
        return fits;
    }
    ResetStorage();
    fd_       = fd;
    pool_     = pool;
    mapping_  = memory;
    capacity_ = bytes;
    return true;
}

/**
 * @brief Create a new buffer generation in the idle slot's shared pool.
 * @param width Requested physical width.
 * @param height Requested physical height.
 * @return True when the slot is ready for that raster size.
 */
bool ShmBuffer::Resize(int width, int height) {
    if (busy_ || width <= 0 || height <= 0 || width > INT_MAX / 4 / height) {
        return false;
    }
    if (CanReuse(width, height)) {
        return true;
    }
    const auto stride = width * 4;
    if (!EnsureStorage(static_cast<std::size_t>(stride) * height)) {
        return false;
    }
    auto* next = wl_shm_pool_create_buffer(pool_, 0, width, height, stride, format_);
    if (!next) {
        return false;
    }
    static const wl_buffer_listener kListener{OnRelease};
    if (wl_buffer_add_listener(next, &kListener, this) < 0) {
        wl_buffer_destroy(next);
        return false;
    }
    if (auto* previous = std::exchange(buffer_, next)) {
        wl_buffer_destroy(previous);
    }
    width_  = width;
    height_ = height;
    return true;
}

/**
 * @brief Check for matching and currently writable storage.
 * @param width Requested physical width.
 * @param height Requested physical height.
 * @return True when this raster buffer can be reused.
 */
bool ShmBuffer::CanReuse(int width, int height) const noexcept {
    return buffer_ && !busy_ && width == width_ && height == height_;
}

/**
 * @brief Query the current compositor ownership.
 * @return True after submission and before release.
 */
bool ShmBuffer::IsBusy() const noexcept {
    return busy_;
}

/**
 * @brief Copy one top-down raster into the negotiated storage.
 * @param pixels Borrowed raster with the same physical dimensions.
 * @return Native buffer prepared for attachment, or null on failure.
 */
wl_buffer* ShmBuffer::ClearTransparent() noexcept {
    if (!buffer_ || busy_) {
        return nullptr;
    }
    std::memset(mapping_, 0, static_cast<std::size_t>(width_) * height_ * 4);
    busy_ = true;
    return buffer_;
}

/**
 * @brief Copy raster pixels and mark the buffer unavailable until release.
 * @param pixels Matching BGRA raster.
 * @return Borrowed buffer for surface attachment, or null if allocation failed.
 */
wl_buffer* ShmBuffer::CopyPixels(const SkPixmap& pixels) noexcept {
    if (!CanReuse(pixels.width(), pixels.height())) {
        return nullptr;
    }
    const auto stride = static_cast<std::size_t>(width_) * 4;
    if (pixels.rowBytes() == stride) {
        std::memcpy(mapping_, pixels.addr(), stride * height_);
    } else {
        for (int row = 0; row < height_; ++row) {
            auto* target = static_cast<char*>(mapping_) + row * stride;
            std::memcpy(target, pixels.addr(0, row), stride);
        }
    }
    busy_ = true;
    return buffer_;
}

/**
 * @brief Return native buffer ownership to the rendering thread.
 * @param data Borrowed ShmBuffer instance.
 * @param buffer Native buffer that was released.
 */
void ShmBuffer::OnRelease(void* data, wl_buffer* buffer) {
    static_cast<void>(buffer);
    auto& self = *static_cast<ShmBuffer*>(data);
    self.busy_ = false;
    self.release_();
}

}
