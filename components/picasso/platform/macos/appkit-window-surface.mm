/**
 * @file appkit-window-surface.mm
 * @brief Presents premultiplied CPU pixels to a dedicated AppKit layer.
 */

#include "appkit-window-surface.h"
#include "../../core/failure.h"
#include "../apple/frame-image.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Checks the main-thread contract shared by all native entry points.
 * @throws std::logic_error On a non-AppKit thread.
 */
void RequireMainThread() {
    if (![NSThread isMainThread]) {
        Detail::Fail<std::logic_error>("Picasso AppKit presentation requires the main thread");
    }
}

/**
 * @brief Converts a backing extent to an integer raster size.
 * @param value Native backing extent.
 * @return Dimension in device pixels.
 */
int PixelExtent(double value) {
    if (!(value >= 0.0 && value <= std::numeric_limits<int>::max())) {
        Detail::Fail<std::length_error>("Picasso backing size is out of range");
    }
    return static_cast<int>(std::lround(value));
}

}

/**
 * @brief Retains a borrow of the existing view.
 * @param view AppKit NSView bridged to void*.
 */
AppKitWindowSurface::AppKitWindowSurface(void* view) : view_(view) {
    RequireMainThread();
    if (view_ == nullptr) {
        Detail::Fail<std::invalid_argument>("Picasso requires an AppKit view");
    }
}

/**
 * @brief Queries the drawable bounds in the view's backing coordinate system.
 * @return Backing width and height.
 */
std::pair<int, int> AppKitWindowSurface::PixelSize() const {
    RequireMainThread();
    NSView*      view   = (__bridge NSView*)view_;
    const NSRect bounds = [view convertRectToBacking:view.bounds];
    return {PixelExtent(bounds.size.width), PixelExtent(bounds.size.height)};
}

/**
 * @brief Publishes a retained copy of a CPU frame to the AppKit view layer.
 * @param image Frame image in premultiplied native ARGB layout.
 */
void AppKitWindowSurface::Present(const Image& image) {
    RequireMainThread();
    NSView* view = (__bridge NSView*)view_;
    if (image.Pixels().empty()) {
        return;
    }
    const auto frame         = Detail::CreateFrameImage(image);
    view.wantsLayer          = YES;
    view.layer.contentsScale = [view convertSizeToBacking:NSMakeSize(1.0, 1.0)].width;
    view.layer.contents      = (__bridge id)frame.get();
}

}
