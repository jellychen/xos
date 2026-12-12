/**
 * @file uikit-window-surface.mm
 * @brief Presents premultiplied CPU pixels to a dedicated UIKit layer.
 */

#include "uikit-window-surface.h"
#include "../../core/failure.h"
#include "../apple/frame-image.h"

#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>

#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Checks the main-thread contract shared by all native entry points.
 * @throws std::logic_error On a non-UIKit thread.
 */
void RequireMainThread() {
    if (![NSThread isMainThread]) {
        Detail::Fail<std::logic_error>("Picasso UIKit presentation requires the main thread");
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
 * @param view UIKit UIView bridged to void*.
 */
UIKitWindowSurface::UIKitWindowSurface(void* view) : view_(view) {
    RequireMainThread();
    if (view_ == nullptr) {
        Detail::Fail<std::invalid_argument>("Picasso requires a UIKit view");
    }
}

/**
 * @brief Queries the drawable bounds in the view's backing coordinate system.
 * @return Backing width and height.
 */
std::pair<int, int> UIKitWindowSurface::PixelSize() const {
    RequireMainThread();
    UIView*      view  = (__bridge UIView*)view_;
    const CGSize size  = view.bounds.size;
    const double scale = view.contentScaleFactor;
    return {PixelExtent(size.width * scale), PixelExtent(size.height * scale)};
}

/**
 * @brief Publishes a retained copy of a CPU frame to the UIKit view layer.
 * @param image Frame image in premultiplied native ARGB layout.
 */
void UIKitWindowSurface::Present(const Image& image) {
    RequireMainThread();
    UIView* view = (__bridge UIView*)view_;
    if (image.Pixels().empty()) {
        return;
    }
    const auto frame         = Detail::CreateFrameImage(image);
    view.layer.contentsScale = view.contentScaleFactor;
    view.layer.contents      = (__bridge id)frame.get();
}

}
