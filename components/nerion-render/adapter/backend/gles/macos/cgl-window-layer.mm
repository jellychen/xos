/**
 * @file cgl-window-layer.mm
 * @brief Keep ANGLE's pixel-sized CAOpenGLLayer aligned with its AppKit parent.
 */

#include "cgl-window-layer.h"

/*
 * CAOpenGLLayer is the surface provided by ANGLE's legacy CGL translator on macOS.
 */
#define GL_SILENCE_DEPRECATION
#import <QuartzCore/QuartzCore.h>

#include <cmath>

namespace XOS::Nerion::Detail {

/**
 * @brief Map one swap texel to one physical screen pixel.
 * @param window Unit-scale EGL window mounted inside a transformed parent.
 * @param size Positive drawable width and height in pixels; a minimized window may be empty.
 * @param ratio Current backing scale of the window's screen.
 */
void ResizeCglWindowLayer(void* window, PixelSize size, float ratio) noexcept {
    if (size.width_ <= 0 || size.height_ <= 0 || ratio <= 0) {
        return;
    }
    CALayer*     layer     = (__bridge CALayer*)window;
    CALayer*     container = layer.superlayer;
    const CGRect bounds    = CGRectMake(0, 0, size.width_, size.height_);
    /*
     * CGL uses native window frame times contentsScale for its texture, then expresses the
     * texture dimensions as points in its swap sublayer. Keep its coordinate space at 1:1
     * and apply the points conversion outside the layer that EGL queries.
     */
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    container.bounds          = bounds;
    container.affineTransform = CGAffineTransformMakeScale(1.0 / ratio, 1.0 / ratio);
    layer.bounds              = bounds;
    [CATransaction commit];
}

/**
 * @brief Keep the native EGL window mounted until the last owning surface releases it.
 * @param parent Host CAMetalLayer to receive the swap content.
 * @return Owned native window suitable for eglCreateWindowSurface.
 */
std::shared_ptr<void> CreateCglWindowLayer(void* parent) {
    CALayer* host      = (__bridge CALayer*)parent;
    CALayer* container = [CALayer layer];
    CALayer* window    = [CALayer layer];
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    container.anchorPoint = CGPointZero;
    window.anchorPoint    = CGPointZero;
    window.contentsScale  = 1;
    [container addSublayer:window];
    [host addSublayer:container];
    const auto ratio = host.contentsScale;
    ResizeCglWindowLayer(
        (__bridge void*)window,
        {static_cast<int>(std::lround(host.bounds.size.width * ratio)),
         static_cast<int>(std::lround(host.bounds.size.height * ratio))},
        ratio);
    [CATransaction commit];
    return {(__bridge_retained void*)window, [](void* handle) {
                CALayer* layer = (__bridge_transfer CALayer*)handle;
                [layer.superlayer removeFromSuperlayer];
            }};
}

/**
 * @brief Core Animation color-matches the layer carrying the actual OpenGL pixels.
 * @param window Native window to which ANGLE has attached its swap sublayer.
 */
void SetCglWindowColorSpace(void* window) noexcept {
    CALayer*      layer = (__bridge CALayer*)window;
    CAMetalLayer* host  = (CAMetalLayer*)layer.superlayer.superlayer;
    for (CALayer* child in layer.sublayers) {
        if ([child isKindOfClass:CAOpenGLLayer.class]) {
            ((CAOpenGLLayer*)child).colorspace = host.colorspace;
        }
    }
}

}  // namespace XOS::Nerion::Detail
