/**
 * @file watchkit-window-surface.mm
 * @brief WatchKit submission through a retained Core Graphics image.
 */

#include "watchkit-window-surface.h"
#include "../apple/frame-image.h"
#include "../../core/failure.h"

#import <UIKit/UIImage.h>
#import <WatchKit/WKInterfaceImage.h>

#include <stdexcept>

namespace XOS::Picasso {

/**
 * @brief Records the view and the device extent supplied by the watch interface.
 * @param control Borrowed image outlet.
 * @param width Width in pixels.
 * @param height Height in pixels.
 */
WatchKitWindowSurface::WatchKitWindowSurface(void* control, int width, int height)
    : control_(control), size_(width, height) {
    if (!control || width < 0 || height < 0) {
        Detail::Fail<std::invalid_argument>(
            "Picasso requires a WatchKit image and valid dimensions");
    }
}

/**
 * @brief Reports the extent of the current interface image.
 * @return Configured width and height.
 */
std::pair<int, int> WatchKitWindowSurface::PixelSize() const {
    return size_;
}

/**
 * @brief Retains independent pixels for WatchKit after the CPU canvas resumes drawing.
 * @param image Current software backing store.
 */
void WatchKitWindowSurface::Present(const Image& image) {
    if (![NSThread isMainThread]) {
        Detail::Fail<std::logic_error>("Picasso WatchKit presentation requires the main thread");
    }
    if (size_ != std::pair{image.Width(), image.Height()}) {
        Detail::Fail<std::invalid_argument>("Picasso WatchKit frame size mismatch");
    }
    if (image.Pixels().empty()) {
        return;
    }
    const auto        frame   = Detail::CreateFrameImage(image);
    WKInterfaceImage* control = (__bridge WKInterfaceImage*)control_;
    [control setImage:[UIImage imageWithCGImage:frame.get()]];
}

}
