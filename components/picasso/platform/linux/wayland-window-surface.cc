/**
 * @file wayland-window-surface.cc
 * @brief Shared-memory Wayland frame allocation, release, and presentation.
 */

#include "wayland-window-surface.h"
#include "../../core/failure.h"

#include <wayland-client.h>

#include <fcntl.h>
#include <sys/mman.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <vector>

namespace XOS::Picasso {

namespace {

/**
 * @brief Holds mapped memory and its proxy until the server releases the frame.
 */
struct SharedFrame {
    /**
     * @brief Owned protocol proxy representing this shared frame.
     */
    wl_buffer* proxy_ = nullptr;

    /**
     * @brief Writable CPU mapping of the shared frame.
     */
    void* mapping_ = MAP_FAILED;

    /**
     * @brief Length of the shared frame mapping in bytes.
     */
    std::size_t bytes_ = 0;

    /**
     * @brief Whether the compositor holds the frame until its release event.
     */
    bool busy_ = false;

    /**
     * @brief Releases the client lifetime of the proxy and its local mapping.
     */
    ~SharedFrame() {
        if (proxy_) {
            wl_buffer_destroy(proxy_);
        }
        if (mapping_ != MAP_FAILED) {
            munmap(mapping_, bytes_);
        }
    }
};

/**
 * @brief Marks the stable frame slot reusable after the compositor returns it.
 * @param data Client SharedFrame pointer.
 * @param proxy Released Wayland buffer.
 */
void BufferReleased(void* data, wl_buffer* proxy) noexcept {
    auto& frame = *static_cast<SharedFrame*>(data);
    if (frame.proxy_ == proxy) {
        frame.busy_ = false;
    }
}

/**
 * @brief Opens anonymous shared memory or an immediately unlinked POSIX shared object.
 * @return Open file descriptor, or -1 if unavailable.
 */
int OpenSharedMemory() noexcept {
#if defined(__linux__) && defined(SYS_memfd_create)
    constexpr unsigned kCloseOnExec = 1;
    const auto         file         = syscall(SYS_memfd_create, "picasso-wayland", kCloseOnExec);
    if (file >= 0) {
        return static_cast<int>(file);
    }
#endif
    static std::atomic<unsigned> next{0};
    for (int attempt = 0; attempt < 16; ++attempt) {
        char name[96]{};
        std::snprintf(
            name,
            sizeof(name),
            "/picasso-%ld-%u",
            static_cast<long>(getpid()),
            next.fetch_add(1, std::memory_order_relaxed));
        /*
         * POSIX sets FD_CLOEXEC on shm_open descriptors. Some BSD implementations
         * reject unrelated open flags in this call.
         */
        const int descriptor = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (descriptor >= 0) {
            if (shm_unlink(name) == 0) {
                return descriptor;
            }
            close(descriptor);
            return -1;
        }
    }
    return -1;
}

/**
 * @brief Allocates a premultiplied shared-memory buffer for one reusable frame slot.
 * @param shm Wayland shared-memory global.
 * @param width Frame width in pixels.
 * @param height Frame height in pixels.
 * @return Owned frame buffer and client mapping.
 */
std::unique_ptr<SharedFrame> CreateFrame(wl_shm* shm, int width, int height) {
    auto           frame       = std::make_unique<SharedFrame>();
    constexpr auto kMax        = std::numeric_limits<std::int32_t>::max();
    constexpr auto kPixelBytes = static_cast<std::int32_t>(sizeof(std::uint32_t));
    if (width > kMax / kPixelBytes || height > kMax / (kPixelBytes * width)) {
        Detail::Fail<std::length_error>("Picasso Wayland frame exceeds SHM protocol size");
    }
    const auto stride = kPixelBytes * width;
    const auto bytes  = stride * height;
    const int  fd     = OpenSharedMemory();
    if (fd < 0) {
        Detail::Fail<std::runtime_error>("Picasso could not allocate Wayland shared memory");
    }
    if (ftruncate(fd, bytes) != 0) {
        close(fd);
        Detail::Fail<std::runtime_error>("Picasso could not size Wayland shared memory");
    }
    frame->bytes_   = static_cast<std::size_t>(bytes);
    frame->mapping_ = mmap(nullptr, frame->bytes_, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (frame->mapping_ == MAP_FAILED) {
        close(fd);
        Detail::Fail<std::runtime_error>("Picasso could not map Wayland shared memory");
    }

    /*
     * The Wayland connection transfers its own reference to the backing file.
     * A buffer retains the server pool after the client's temporary pool is destroyed.
     */
    wl_shm_pool* pool = wl_shm_create_pool(shm, fd, bytes);
    close(fd);
    if (pool == nullptr) {
        Detail::Fail<std::bad_alloc>("Picasso allocation failed");
    }
    frame->proxy_ =
        wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    if (!frame->proxy_) {
        Detail::Fail<std::bad_alloc>("Picasso allocation failed");
    }

    static constexpr wl_buffer_listener kListener{BufferReleased};
    if (wl_buffer_add_listener(frame->proxy_, &kListener, frame.get()) != 0) {
        Detail::Fail<std::runtime_error>("Picasso could not track Wayland buffer release");
    }
    return frame;
}

}

/**
 * @brief Maintains a capped set of reusable and retiring Wayland buffers.
 */
class WaylandWindowSurface::State {
public:

    /**
     * @brief Borrowed Wayland shared memory global.
     */
    wl_shm* shm_ = nullptr;

    /**
     * @brief Borrowed Wayland surface receiving committed frames.
     */
    wl_surface* surface_ = nullptr;

    /**
     * @brief Configured drawable width in physical pixels.
     */
    int width_ = 0;

    /**
     * @brief Configured drawable height in physical pixels.
     */
    int height_ = 0;

    /**
     * @brief Integer scale between surface coordinates and buffer pixels.
     */
    int scale_ = 1;

    /**
     * @brief Reusable buffer pool for the current drawable extent.
     */
    std::vector<std::unique_ptr<SharedFrame>> current_;

    /**
     * @brief Older buffers retained until the compositor releases them.
     */
    std::vector<std::unique_ptr<SharedFrame>> retired_;

    /**
     * @brief Maximum live buffers for the current drawable extent.
     */
    static constexpr std::size_t current_limit_ = 3;

    /**
     * @brief Maximum outstanding buffers, including those awaiting release after resizes.
     */
    static constexpr std::size_t total_limit_ = 6;
};

/**
 * @brief Borrows host-configured Wayland objects and prepares to allocate on first present.
 * @param shm Borrowed wl_shm global.
 * @param surface Borrowed wl_surface proxy.
 * @param width Device-pixel buffer width.
 * @param height Device-pixel buffer height.
 * @param scale Integer buffer scale.
 */
WaylandWindowSurface::WaylandWindowSurface(
    void* shm,
    void* surface,
    int   width,
    int   height,
    int   scale)
    : state_(std::make_unique<State>()) {
    if (shm == nullptr || surface == nullptr) {
        Detail::Fail<std::invalid_argument>(
            "Picasso requires an existing Wayland SHM global and surface");
    }
    state_->shm_     = static_cast<wl_shm*>(shm);
    state_->surface_ = static_cast<wl_surface*>(surface);
    Resize(width, height, scale);
}

/**
 * @brief Releases all client-side buffer resources before returning to the host.
 */
WaylandWindowSurface::~WaylandWindowSurface() = default;

/**
 * @brief Retires older busy buffers and changes the extent used by new frames.
 * @param width New buffer width in device pixels.
 * @param height New buffer height in device pixels.
 * @param scale New positive integer scale.
 */
void WaylandWindowSurface::Resize(int width, int height, int scale) {
    if (width < 0 || height < 0 || scale <= 0 || width % scale != 0 || height % scale != 0 ||
        (scale > 1 &&
         wl_surface_get_version(state_->surface_) < WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION)) {
        Detail::Fail<std::invalid_argument>("Picasso Wayland dimensions or scale are unsupported");
    }
    if (width == state_->width_ && height == state_->height_ && scale == state_->scale_) {
        return;
    }

    /*
     * A released buffer may be destroyed now. Keep in-flight storage intact
     * across a resize so an asynchronous composite cannot read overwritten pixels.
     */
    std::erase_if(state_->retired_, [](const auto& frame) { return !frame->busy_; });
    state_->retired_.reserve(state_->retired_.size() + state_->current_.size());
    for (auto& frame : state_->current_) {
        if (frame->busy_) {
            state_->retired_.push_back(std::move(frame));
        }
    }
    state_->current_.clear();
    state_->width_  = width;
    state_->height_ = height;
    state_->scale_  = scale;
}

/**
 * @brief Tests readiness without dispatching events or allocating memory.
 * @return Whether one frame slot can be used immediately.
 */
bool WaylandWindowSurface::CanPresent() const noexcept {
    const auto available =
        std::ranges::any_of(state_->current_, [](const auto& frame) { return !frame->busy_; });
    const auto retiredBusy = static_cast<std::size_t>(
        std::ranges::count_if(state_->retired_, [](const auto& frame) { return frame->busy_; }));
    return state_->width_ > 0 && state_->height_ > 0 &&
           (available || (state_->current_.size() < State::current_limit_ &&
                          state_->current_.size() + retiredBusy < State::total_limit_));
}

/**
 * @brief Returns the current backing extent.
 * @return Width and height in pixels.
 */
std::pair<int, int> WaylandWindowSurface::PixelSize() const {
    return {state_->width_, state_->height_};
}

/**
 * @brief Commits a frame and marks it busy until wl_buffer.release arrives.
 * @param image Matching native premultiplied raster.
 */
void WaylandWindowSurface::Present(const Image& image) {
    const auto [width, height] = PixelSize();
    if (width != image.Width() || height != image.Height()) {
        Detail::Fail<std::invalid_argument>(
            "Picasso Wayland frame must match the current buffer size");
    }
    if (image.Pixels().empty()) {
        return;
    }
    if (!CanPresent()) {
        Detail::Fail<std::runtime_error>(
            "Picasso Wayland buffers are busy; dispatch release events before retrying");
    }

    std::erase_if(state_->retired_, [](const auto& frame) { return !frame->busy_; });
    auto& current = state_->current_;
    auto  slot    = std::ranges::find_if(current, [](const auto& frame) { return !frame->busy_; });
    if (slot == current.end()) {
        current.push_back(CreateFrame(state_->shm_, width, height));
        slot = current.end() - 1;
    }
    auto&          frame  = **slot;
    const auto     bytes  = std::span(static_cast<std::uint8_t*>(frame.mapping_), frame.bytes_);
    constexpr auto format = std::endian::native == std::endian::little
                                ? PixelFormat::ARGB32_PREMULTIPLIED
                                : PixelFormat::BGRA8888_PREMULTIPLIED;
    image.CopyTo({bytes, width, height, 0, format});

    /*
     * Damage and scale are applied with the committed buffer. For older
     * protocol versions, damage is expressed in logical surface coordinates.
     */
    auto*      surface = state_->surface_;
    const auto version = wl_surface_get_version(surface);
    if (version >= WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION) {
        wl_surface_set_buffer_scale(surface, state_->scale_);
    }
    wl_surface_attach(surface, frame.proxy_, 0, 0);
    if (version >= WL_SURFACE_DAMAGE_BUFFER_SINCE_VERSION) {
        wl_surface_damage_buffer(surface, 0, 0, width, height);
    } else {
        wl_surface_damage(surface, 0, 0, width / state_->scale_, height / state_->scale_);
    }
    frame.busy_ = true;
    wl_surface_commit(surface);
}

}
