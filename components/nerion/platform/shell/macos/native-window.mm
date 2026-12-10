/**
 * @file native-window.mm
 * @brief Bind the AppKit layer to an exclusive transparent presentation surface.
 */

#include "../native-window.h"
#include "../../apple/surface.h"

#import <QuartzCore/CAMetalLayer.h>

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Preserve the native drawable and output transparency contract.
 * @param native Descriptor borrowed from the window on the event thread.
 * @return An alpha-capable presentation target.
 * @throws std::runtime_error If the window is closed or uses an unexpected protocol.
 */
Surface PresentationSurface(const UI::NativeDrawable& native) {
    /*
     * Use only handles obtained from the backend that owns the event connection.
     */
    if (native.kind_ == UI::NativeDrawable::Kind::APPLE_LAYER) {
        /*
         * The shell supplies sRGB-encoded pixels. Tag its layer so Core Animation can
         * transform them to the current display profile, including wide-gamut monitors.
         */
        CAMetalLayer* layer = (__bridge CAMetalLayer*)native.handle_;
        if (CGColorSpaceRef color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB)) {
            layer.colorspace = color;
            CGColorSpaceRelease(color);
        }
        return AppleLayerSurface(native.handle_).WithCompositorAlpha();
    }
    throw std::runtime_error("The desktop shell has no compatible native drawable");
}

}
