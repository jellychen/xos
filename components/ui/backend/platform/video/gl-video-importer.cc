/**
 * @file gl-video-importer.cc
 * @brief Imports native video planes without reading pixels through the CPU.
 */

#include "gl-video-importer.h"
#include "common/functional/scope-exit.h"

#include "include/gpu/ganesh/GrYUVABackendTextures.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"

#include <algorithm>

namespace XOS::UI::Detail {
namespace {
constexpr GrGLenum kTexture2D        = 0x0DE1;
constexpr GrGLenum kTextureBinding2D = 0x8069;
constexpr GrGLenum kComplete         = 0x9117;
constexpr GrGLenum kSignaled         = 0x911A;
constexpr GrGLenum kSatisfied        = 0x911C;
constexpr GrGLenum kTimeout          = 0x911B;
constexpr GrGLenum kRed8             = 0x8229;
constexpr GrGLenum kRedGreen8        = 0x822B;
constexpr GrGLenum kRed16            = 0x822A;
constexpr GrGLenum kRedGreen16       = 0x822C;
}  // namespace

/**
 * @brief A slot cannot be reused until both Skia and the GPU have finished sampling it.
 */
struct GlVideoImporter::Slot {
    /**
     * @brief Decoder or shared texture lease.
     */
    std::shared_ptr<const void> owner_;

    /**
     * @brief Y and UV texture names in this context only.
     */
    GrGLuint names_[2]{};

    /**
     * @brief Last submitted use of these planes.
     */
    GrGLsync fence_{};
};

/**
 * @brief Keep GL dispatch paired with the context, including on application-bundled ANGLE.
 * @param context Context for the current operation.
 * @param gl OpenGL entry points for the active context.
 */
GlVideoImporter::GlVideoImporter(GrDirectContext& context, sk_sp<const GrGLInterface> gl)
    : VideoImporter(context), gl_(std::move(gl)) {
}

/**
 * @brief Use zero-timeout fence queries. Never stall the UI thread waiting for a free slot.
 */
void GlVideoImporter::Collect() noexcept {
    if (sync_failed_) {
        return;
    }
    const auto& gl = gl_->fFunctions;
    for (auto& slot : slots_) {
        if (!slot || slot.use_count() > 1) {
            continue;
        }
        if (!slot->fence_) {
            slot->fence_ = gl.fFenceSync(kComplete, 0);
            if (!slot->fence_) {
                sync_failed_ = true;
                return;
            }
            continue;
        }
        const auto state = gl.fClientWaitSync(slot->fence_, 0, 0);
        if (state == kSatisfied || state == kSignaled) {
            gl.fDeleteSync(slot->fence_);
            gl.fDeleteTextures(2, slot->names_);
            slot.reset();
        } else if (state != kTimeout) {
            sync_failed_ = true;
            return;
        }
    }
}

/**
 * @brief Only renderer teardown may wait for outstanding reads of decoder-owned memory.
 */
void GlVideoImporter::Drain() noexcept {
    if (std::any_of(slots_.begin(), slots_.end(), [](const auto& slot) { return !!slot; })) {
        const auto& gl = gl_->fFunctions;
        gl.fFinish();
        for (auto& slot : slots_) {
            if (slot) {
                if (slot->fence_) {
                    gl.fDeleteSync(slot->fence_);
                }
                gl.fDeleteTextures(2, slot->names_);
                slot.reset();
            }
        }
    }
}

/**
 * @brief Stop borrowing decoder memory when completion cannot be established.
 * @return True while synchronization and teardown commands remain available.
 */
bool GlVideoImporter::CanSynchronize() const noexcept {
    const auto& gl = gl_->fFunctions;
    return !sync_failed_ && gl.fFenceSync && gl.fClientWaitSync && gl.fDeleteSync && gl.fFinish;
}

/**
 * @brief Only enable sharing when image import and nonblocking fences work together.
 * @return True if the operation succeeds.
 */
bool GlVideoImporter::Available() const noexcept {
    return bind_ && destroy_ && display_ && CanSynchronize() &&
           gl_->hasExtension("GL_OES_EGL_image");
}

/**
 * @brief The GL memory object is held by the texture independently of the original handle.
 * @param name Name used for lookup.
 * @param size Requested dimensions.
 * @return Image referencing the RGBA plane, or null if wrapping failed.
 */
sk_sp<SkImage> GlVideoImporter::WrapRgba(GrGLuint name, SkISize size) {
    Common::ScopeExit cleanup([&]() noexcept { gl_->fFunctions.fDeleteTextures(1, &name); });
    Collect();
    if (sync_failed_) {
        return {};
    }
    auto available = std::find(slots_.begin(), slots_.end(), nullptr);
    if (available == slots_.end()) {
        busy_ = true;
        return {};
    }
    auto slot       = std::make_shared<Slot>();
    slot->names_[0] = name;
    *available      = slot;
    cleanup.Release();
    const GrGLTextureInfo texture{kTexture2D, name, 0x8058};  // GL_RGBA8
    const auto            backend =
        GrBackendTextures::MakeGL(size.width(), size.height(), skgpu::Mipmapped::kNo, texture);
    return SkImages::BorrowTextureFrom(
        &context_,
        backend,
        kTopLeft_GrSurfaceOrigin,
        kRGBA_8888_SkColorType,
        kOpaque_SkAlphaType,
        nullptr,
        [](void* state) { delete static_cast<std::shared_ptr<Slot>*>(state); },
        new std::shared_ptr<Slot>(std::move(slot)));
}

/**
 * @brief Bind the images temporarily and restore the caller's active texture binding.
 * @param source Source of the operation.
 * @param info Metadata for the current operation.
 * @return Imported image, or null when this path cannot handle the frame.
 */
sk_sp<SkImage> GlVideoImporter::Import(
    const std::shared_ptr<const AV::VideoSurface>& source,
    const SkYUVAInfo&                              info) {
    const auto& gl   = gl_->fFunctions;
    const bool  wide = source->format_ == AV::VideoSurface::Format::P010;
    if (!Available() || (!wide && source->format_ != AV::VideoSurface::Format::NV12) ||
        (wide && gl_->fStandard == kGLES_GrGLStandard &&
         !gl_->hasExtension("GL_EXT_texture_norm16")) ||
        info.numPlanes() != 2 || context_.abandoned()) {
        return {};
    }
    Collect();
    if (sync_failed_) {
        return {};
    }
    auto available = std::find(slots_.begin(), slots_.end(), nullptr);
    if (available == slots_.end()) {
        busy_ = true;
        return {};
    }
    SkISize sizes[SkYUVAInfo::kMaxPlanes];
    info.planeDimensions(sizes);
    auto              slot = std::make_shared<Slot>();
    void*             images[2]{};
    Common::ScopeExit releaseViews([&]() noexcept {
        for (auto image : images) {
            if (image) {
                destroy_(display_, image);
            }
        }
    });
    Common::ScopeExit releaseNames([&]() noexcept { gl.fDeleteTextures(2, slot->names_); });
    slot->owner_ = Create(source, sizes[0], images);
    GrBackendTexture planes[SkYUVAInfo::kMaxPlanes];
    bool             valid = slot->owner_ && images[0] && images[1];
    if (valid) {
        GrGLint previous = 0;
        gl.fGetIntegerv(kTextureBinding2D, &previous);
        gl.fGenTextures(2, slot->names_);
        for (int i = 0; i < 2 && valid; ++i) {
            if (!slot->names_[i]) {
                valid = false;
                break;
            }
            gl.fBindTexture(kTexture2D, slot->names_[i]);
            bind_(kTexture2D, images[i]);
            valid           = gl.fGetError() == 0;
            const auto type = wide ? (i ? kRedGreen16 : kRed16) : (i ? kRedGreen8 : kRed8);
            const GrGLTextureInfo texture{kTexture2D, slot->names_[i], type};
            planes[i] = GrBackendTextures::MakeGL(
                sizes[i].width(), sizes[i].height(), skgpu::Mipmapped::kNo, texture);
        }
        gl.fBindTexture(kTexture2D, previous);
    }
    if (!valid) {
        return {};
    }
    GrYUVABackendTextures textures(info, planes, kTopLeft_GrSurfaceOrigin);
    if (!textures.isValid()) {
        return {};
    }
    *available = slot;
    releaseNames.Release();

    /*
     * Release callbacks may run when a different GL context is current. Collect on the owner.
     */
    return SkImages::TextureFromYUVATextures(
        &context_,
        textures,
        nullptr,
        [](void* state) { delete static_cast<std::shared_ptr<Slot>*>(state); },
        new std::shared_ptr<Slot>(std::move(slot)));
}

}  // namespace XOS::UI::Detail
