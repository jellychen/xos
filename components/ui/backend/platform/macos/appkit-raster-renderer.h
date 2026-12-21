/**
 * @file appkit-raster-renderer.h
 * @brief Manages CPU pixel storage shared by Skia and AppKit presentation.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_RASTER_RENDERER_H
#define NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_RASTER_RENDERER_H

#include "backend/window-metrics.h"

#include "include/core/SkData.h"
#include "include/core/SkSurface.h"

#import <CoreGraphics/CoreGraphics.h>

#include <array>
#include <cstddef>

namespace XOS::UI::Detail {

/**
 * @brief Reuses raster memory once Skia and Core Animation have released the prior frame.
 */
class AppKitRasterRenderer final {
public:

    /**
     * @brief Wrap a writable buffer in a Skia surface for this frame.
     * @param metrics Current client size in physical pixels.
     * @param opaque True when the native window does not need per-pixel alpha.
     * @return Surface with exclusive write access to its pixels, or empty on failure.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(WindowMetrics metrics, bool opaque);

    /**
     * @brief Provide Core Animation with an immutable reference to the completed pixels.
     * @param pixels Borrowed completed frame.
     * @return Retained native image, or null on failure.
     */
    [[nodiscard]] CGImageRef MakeImage(const SkPixmap& pixels) const;

    /**
     * @brief Release this render pass's reference, including when presentation was skipped.
     */
    void Finish() noexcept;

    /**
     * @brief Drop cached bitmap storage after the window publishes a shared surface.
     * @details Outstanding Skia and Core Graphics references keep their own pixels alive.
     */
    void ReleaseCachedBuffers() noexcept;

private:

    /**
     * @brief Reserve reusable storage or allocate temporary storage when the pool is busy.
     * @param bytes Required writable pixel capacity.
     * @return Shared backing data or empty on allocation failure.
     */
    [[nodiscard]] sk_sp<SkData> AcquirePixels(std::size_t bytes);

    /**
     * @brief Buffers eligible for reuse when their only reference is from this pool.
     */
    std::array<sk_sp<SkData>, 3> pool_;

    /**
     * @brief Storage of the current frame until the paint pass finishes.
     */
    sk_sp<SkData> frame_;
};

}

#endif
