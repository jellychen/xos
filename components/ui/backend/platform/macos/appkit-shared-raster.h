/**
 * @file appkit-shared-raster.h
 * @brief Provides large CPU drawables that Core Animation can consume as shared images.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_SHARED_RASTER_H
#define NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_SHARED_RASTER_H

#include "../../window-metrics.h"

#include "include/core/SkSize.h"
#include "include/core/SkSurface.h"

#import <IOSurface/IOSurfaceRef.h>

#include <array>
#include <memory>
#include <type_traits>

namespace XOS::UI::Detail {

/**
 * @brief Allocate compositor-readable BGRA storage with explicit sRGB metadata.
 * @param width Physical width in pixels.
 * @param height Physical height in pixels.
 * @param cpuWrites Whether to select a cache mode optimized for CPU rasterization.
 * @return New retained surface or null on failure.
 */
[[nodiscard]] IOSurfaceRef CreateDisplaySurface(int width, int height, bool cpuWrites);

/**
 * @brief Renders a CPU frame into shared storage and publishes it to Core Animation.
 * @details Use on the AppKit thread. The caller pairs each acquisition with Finish, even when
 *          the frame is discarded. Pixels must not be written after Publish.
 */
class AppKitSharedRaster final {
public:

    /**
     * @brief Use the default initial state of the app kit shared raster.
     */
    AppKitSharedRaster() = default;

    /**
     * @brief Prevent copying of the app kit shared raster instance.
     */
    AppKitSharedRaster(const AppKitSharedRaster&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    AppKitSharedRaster& operator=(const AppKitSharedRaster&) = delete;

    /**
     * @brief Release an outstanding write scope and the drawable.
     */
    ~AppKitSharedRaster();

    /**
     * @brief Wrap a shareable BGRA drawable when the bitmap handoff would be expensive.
     * @param metrics Current physical drawable dimensions.
     * @param opaque True when the native window does not need per-pixel alpha.
     * @return CPU surface, or empty when the caller should use the bitmap path.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(WindowMetrics metrics, bool opaque);

    /**
     * @brief Query whether the current paint acquired shared storage.
     * @return True if the current frame belongs to this renderer.
     */
    [[nodiscard]] bool HasFrame() const noexcept;

    /**
     * @brief End CPU access and make the immutable frame eligible for native presentation.
     * @param pixels Borrowed view of the current CPU drawable.
     * @return IOSurface borrowed until Finish, or null to request a bitmap retry.
     */
    [[nodiscard]] IOSurfaceRef Publish(const SkPixmap& pixels) noexcept;

    /**
     * @brief Record that Core Animation received the published surface.
     * @pre Called once after a successful Publish and the ensuing layer transaction, before Finish.
     */
    void ObservePresentation() noexcept;

    /**
     * @brief Retire the frame after publication or an aborted paint.
     */
    void Finish() noexcept;

private:

    /**
     * @brief Shared ownership of a native image and the Skia wrapper's pixel lease.
     */
    using Backing = std::shared_ptr<std::remove_pointer_t<IOSurfaceRef>>;

    /**
     * @brief Same-size surfaces whose previous handoff was acknowledged by native use counting.
     */
    std::array<Backing, 3> pool_;

    /**
     * @brief Current IOSurface, shared with Skia for the lifetime of its wrapped pixels.
     */
    Backing frame_;

    /**
     * @brief Surface still installed on the native layer, even during a gap in native use.
     */
    IOSurfaceID displayed_ = 0;

    /**
     * @brief Previous requested size in backing pixels, also recorded on a bitmap fallback.
     */
    SkISize previous_size_{};

    /**
     * @brief True while Skia is allowed to write to the current drawable.
     */
    bool writing_ = false;

    /**
     * @brief True when a published frame could not complete its native write scope.
     */
    bool presentation_failed_ = false;
};

}

#endif
