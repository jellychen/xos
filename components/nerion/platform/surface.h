/**
 * @file surface.h
 * @brief Type of host object held by the surface adapter.
 */

#ifndef NXR_PLATFORM_SURFACE_H
#define NXR_PLATFORM_SURFACE_H

#include <memory>

namespace XOS::Nerion {

/**
 * @brief Type of host object held by the surface adapter.
 */
enum class SurfaceKind {
    /**
     * @brief CAMetalLayer on macOS or iOS.
     */
    APPLE_LAYER,

    /**
     * @brief HWND on Windows.
     */
    WIN32_WINDOW,

    /**
     * @brief ANativeWindow on Android.
     */
    ANDROID_WINDOW
};

/**
 * @brief Native presentation object supplied by the application, with optional retained ownership.
 */
class Surface final {
public:

    /**
     * @brief Borrow a native handle. Keep it alive until detachSurface() or renderer destruction.
     * @param kind Native type carried by handle.
     * @param handle Host-owned native object.
     * @return Surface with host-managed lifetime.
     */
    [[nodiscard]] static Surface Borrow(SurfaceKind kind, void* handle);

    /**
     * @brief Keep the host-provided ownership token alive while this surface is attached.
     * @param kind Native type carried by handle.
     * @param handle Native pointer with a retention token and deleter.
     * @return Surface retaining that ownership token.
     */
    [[nodiscard]] static Surface Retain(SurfaceKind kind, std::shared_ptr<void> handle);

    /**
     * @brief Identify how the receiving backend should interpret nativeHandle().
     */
    [[nodiscard]] SurfaceKind Kind() const noexcept {
        return kind_;
    }

    /**
     * @brief Borrow the original platform pointer or handle.
     */
    [[nodiscard]] void* NativeHandle() const noexcept {
        return handle_;
    }

private:

    /**
     * @brief Construct a surface after the factory has validated the handle.
     */
    Surface(SurfaceKind kind, void* handle, std::shared_ptr<void> owner) noexcept;

    /**
     * @brief Runtime native type tag.
     */
    SurfaceKind kind_;

    /**
     * @brief Opaque handle consumed by the platform graphics adapter.
     */
    void* handle_;

    /**
     * @brief Optional lifetime token supplied by the host.
     */
    std::shared_ptr<void> owner_;
};

}  // namespace XOS::Nerion
#endif
