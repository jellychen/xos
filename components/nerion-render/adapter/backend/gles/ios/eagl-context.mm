/**
 * @file eagl-context.mm
 * @brief Adapt Apple's GLES 3 context and renderbuffer presentation to Nerion.
 */

#include "eagl-context.h"

#import <OpenGLES/EAGL.h>
#import <OpenGLES/EAGLDrawable.h>
#import <QuartzCore/CAEAGLLayer.h>

#include <stdexcept>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Keep an Objective-C resource alive from the C++ submission thread.
 */
std::shared_ptr<void> Retain(id object) {
    return {(__bridge_retained void*)object, [](void* value) { CFRelease(value); }};
}

}

/**
 * @brief Capture an existing host stream or start an independent ES3 stream without a window.
 */
void EaglContext::Open(bool borrowed) {
    EAGLContext* context = borrowed ? [EAGLContext currentContext]
                                    : [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES3];
    if (!context || context.API != kEAGLRenderingAPIOpenGLES3) {
        throw std::runtime_error("Native iOS GLES requires an OpenGL ES 3 EAGLContext");
    }
    borrowed_ = borrowed;
    context_  = Retain(context);
    if (!MakeCurrent()) {
        throw std::runtime_error("Could not bind the native iOS GLES context");
    }
}

/**
 * @brief Leave a borrowed context and its current binding under host ownership.
 */
EaglContext::~EaglContext() {
    Detach();
    if (!borrowed_ && IsCurrent()) {
        [EAGLContext setCurrentContext:nil];
    }
}

/**
 * @brief Rebind only private contexts when a different device has used this thread.
 */
bool EaglContext::MakeCurrent() const noexcept {
    return IsCurrent() || (context_ && !borrowed_ &&
                           [EAGLContext setCurrentContext:(__bridge EAGLContext*)context_.get()]);
}

/**
 * @brief Identify the physical stream that owns the device's GLES object names.
 */
bool EaglContext::IsCurrent() const noexcept {
    return context_ && (__bridge void*)[EAGLContext currentContext] == context_.get();
}

/**
 * @brief Validate the replacement before releasing any existing drawable.
 */
void EaglContext::Attach(const Surface& surface) {
    id layer = (__bridge id)surface.NativeHandle();
    if (surface.Kind() != SurfaceKind::APPLE_EAGL_LAYER ||
        ![layer isKindOfClass:CAEAGLLayer.class]) {
        throw std::invalid_argument("Native iOS GLES requires a CAEAGLLayer");
    }
    if (layer_.get() != surface.NativeHandle()) {
        auto next = Retain(layer);
        if (!MakeCurrent()) {
            throw std::runtime_error("Could not bind the drawable's EAGLContext");
        }
        Detach();
        layer_ = std::move(next);
    }
}

/**
 * @brief Release only attachment names belonging to this context.
 */
void EaglContext::Detach() noexcept {
    if (layer_ && MakeCurrent()) {
        glDeleteFramebuffers(1, &framebuffer_);
        glDeleteRenderbuffers(1, &depth_);
        glDeleteRenderbuffers(1, &color_);
    }
    extent_      = {};
    framebuffer_ = color_ = depth_ = 0;
    layer_.reset();
}

/**
 * @brief Reacquire the layer storage after a resize and verify its actual pixel dimensions.
 */
bool EaglContext::Prepare(PixelSize extent) {
    if (!layer_ || !MakeCurrent()) {
        return false;
    }
    if (extent == extent_ && framebuffer_) {
        return true;
    }
    extent_ = {};
    if (!framebuffer_) {
        glGenFramebuffers(1, &framebuffer_);
        glGenRenderbuffers(1, &color_);
        glGenRenderbuffers(1, &depth_);
    }
    EAGLContext* context = (__bridge EAGLContext*)context_.get();
    glBindRenderbuffer(GL_RENDERBUFFER, color_);
    if (![context renderbufferStorage:GL_RENDERBUFFER
                         fromDrawable:(__bridge CAEAGLLayer*)layer_.get()]) {
        return false;
    }
    GLint width{}, height{};
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &width);
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &height);
    if (width != extent.width_ || height != extent.height_) {
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color_);
    glBindRenderbuffer(GL_RENDERBUFFER, depth_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        return false;
    }
    extent_ = extent;
    return true;
}

/**
 * @brief Submit the exact color storage populated by the renderer without a CPU copy.
 */
bool EaglContext::Present() noexcept {
    glBindRenderbuffer(GL_RENDERBUFFER, color_);
    if ([(__bridge EAGLContext*)context_.get() presentRenderbuffer:GL_RENDERBUFFER]) {
        return true;
    }
    extent_ = {};
    return false;
}

}
