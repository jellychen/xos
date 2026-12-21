/**
 * @file isolated.cc
 * @brief Coordinates the host surface, frame planning, and graphics submission.
 */

#include "isolated.h"
#include "scene/camera/cube.h"
#include "scene/camera/projection.h"
#include "utils/write-png.h"
#include "compositor/compositor.h"
#include "adapter/device.h"

#if defined(NXR_RENDER_HAS_APPLE_LAYER)
#include "platform/apple/surface.h"
#endif

#include <cmath>
#include <optional>
#include <stdexcept>
#include <thread>
#include <type_traits>

namespace XOS::Nerion {
namespace {

/**
 * @brief Apply photographic exposure for a single scene submission and restore on unwind.
 */
struct ScopedExposure {
    /**
     * @brief Borrow the renderer's output state on its submission thread.
     * @param output Live transform restored at the end of this scope.
     * @param camera Frame camera with optional photographic exposure.
     * @throws std::invalid_argument If the resulting multiplier cannot be represented.
     */
    ScopedExposure(OutputTransform& output, const Camera& camera)
        : output_(output), original_(output.exposure_) {
        const auto gain = original_ * std::exp2(camera.ExposureStops());
        if (!std::isfinite(gain)) {
            throw std::invalid_argument("Camera exposure overflow");
        }
        output_.exposure_ = gain;
    }

    /**
     * @brief Preserve the renderer exposure for subsequent frames and other cameras.
     */
    ~ScopedExposure() {
        output_.exposure_ = original_;
    }

    /**
     * @brief Borrowed output state and its previous linear multiplier.
     */
    OutputTransform& output_;
    float            original_;
};

/**
 * @brief Validate the framebuffer size before converting logical views into physical pixels.
 * @param size Requested dimensions or storage size for the resource.
 * @param ratio Scale or ratio applied to the current operation.
 */
void ValidateSize(PixelSize size, float ratio) {
    if (size.width_ < 0 || size.height_ < 0 || size.width_ > Detail::maxFramebufferExtent ||
        size.height_ > Detail::maxFramebufferExtent || !std::isfinite(ratio) || ratio < 0.125f ||
        ratio > 16) {
        throw std::invalid_argument("Invalid framebuffer size or pixel ratio");
    }
}

}  // namespace

/**
 * @brief Isolated state shared by all public entry points and kept out of the application header.
 */
class Isolated::Impl final {
public:

    /**
     * @brief Create the device on the constructing thread without attaching a surface.
     * @param options Options controlling the requested operation.
     */
    explicit Impl(const IsolatedOptions& options, const Surface* surface)
        : device_(Detail::MakeDevice(options, surface)),
          compositor_(*device_),
          transparent_background_(options.transparent_background_),
          hosted_(options.host_.backend_ != Backend::AUTOMATIC),
          display_texture_(hosted_ && options.host_.display_srgb_) {
        RefreshOutput();
    }

    /**
     * @brief Construct fresh per-view state while sharing device-owned caches and bindings.
     * @param device Existing hosted GPU device used on this thread.
     * @param displayTexture Encoding expected by the shared texture consumer.
     */
    Impl(const std::shared_ptr<Detail::Device>& device, bool displayTexture)
        : device_(device), compositor_(*device_), hosted_(true), display_texture_(displayTexture) {
        RefreshOutput();
    }

    /**
     * @brief Encode final RGB once and preserve dark linear colors on capable devices.
     * @return Display transform for the active device, retaining linear alpha.
     */
    [[nodiscard]] OutputTransform DisplayOutput() const noexcept {
        return {.srgb_ = true, .linear_hdr_ = device_->SupportsHdrComposition()};
    }

    /**
     * @brief Resolve automatic output when a destination changes, outside the frame loop.
     * @details Native swapchains and UI consumers expect display RGB in UNORM storage.
     *          Internal scene targets remain linear until the compositor's output pass.
     */
    void RefreshOutput() noexcept {
        if (automatic_output_) {
            output_ = surface_ || display_texture_ ? DisplayOutput() : OutputTransform{};
        }
    }

    /**
     * @brief Release the drawable before its native owner and restore the offscreen transfer.
     */
    void RetirePresentation() {
        if (surface_) {
            device_->Detach();
            surface_.reset();
            RefreshOutput();
        }
    }

    /**
     * @brief Select a device that can initialize the requested output, including an optional
     * window.
     * @param surface Optional native window. A null surface with nonempty size requests a headless
     * device.
     * @param size Initial physical extent. An empty extent defers the first rendering.
     * @param ratio Physical pixels per logical unit.
     * @param options Requested backend or automatic platform selection.
     * @return Initialized renderer on its submission thread.
     */
    static std::unique_ptr<Impl>
    Open(const Surface* surface, PixelSize size, float ratio, IsolatedOptions options) {
        /*
         * Reject invalid input before creating a device or trying an alternative backend.
         */
        ValidateSize(size, ratio);
        if (surface && options.host_.backend_ != Backend::AUTOMATIC) {
            throw std::invalid_argument("An exclusive window requires a renderer-owned device");
        }

        /*
         * A foreign handle must never reach a driver or an Objective-C bridge.
         * Validate the requested backend before allocating a graphics device.
         */
        if (surface &&
            GetSurfaceSupport(surface->Kind(), options.backend_) == SystemSupport::UNSUPPORTED) {
            throw std::invalid_argument("Unsupported native surface for the selected backend");
        }
        const auto open = [&] {
            auto state = std::make_unique<Impl>(options, surface);
            if (surface) {
                state->AttachPresentation(*surface, size, ratio);
            } else if (size.width_ > 0 && size.height_ > 0) {
                state->device_->InitializeOffscreen();
                state->ResizePresentation(size, ratio);
            }
            state->RememberLayout(size, ratio);
            return state;
        };
        if (options.backend_ != Backend::AUTOMATIC ||
            options.host_.backend_ != Backend::AUTOMATIC) {
            return open();
        }

        /*
         * A compiled driver can still be missing at runtime or reject this particular window.
         */
        std::string failures;
        for (const auto candidate : {
#if defined(NXR_RENDER_HAS_METAL)
                 Backend::METAL,
#endif
#if defined(NXR_RENDER_DESKTOP_VULKAN_WSI) && defined(NXR_RENDER_HAS_VULKAN)
                 /*
                  * Keep a surface-less desktop renderer attachable to either native protocol.
                  */
                 Backend::VULKAN,
#endif
#if defined(NXR_RENDER_HAS_GLES)
                 Backend::GLES,
#endif
#if !defined(NXR_RENDER_DESKTOP_VULKAN_WSI) && defined(NXR_RENDER_HAS_VULKAN)
                 Backend::VULKAN,
#endif
#if defined(NXR_RENDER_HAS_D3D12)
                 Backend::D3D12,
#endif
                 Backend::AUTOMATIC}) {
            if (candidate == Backend::AUTOMATIC) {
                break;
            }

            /*
             * Native EAGL and ANGLE use different layer types even on the same OS.
             */
            if (surface &&
                GetSurfaceSupport(surface->Kind(), candidate) == SystemSupport::UNSUPPORTED) {
                continue;
            }
            options.backend_ = candidate;
            try {
                return open();
            } catch (const std::runtime_error& error) {
                /*
                 * Only runtime driver failures justify fallback. Preserve caller input errors.
                 */
                failures += "\n";
                failures += error.what();
            }
        }
        throw std::runtime_error(
            "No available backend could initialize the requested output" + failures);
    }

    /**
     * @brief Tear down the device before allowing retained native handles to be released.
     */
    ~Impl() {
        // Release the graphics device while the retained native surface is still alive.
        device_.reset();
    }

    /**
     * @brief Reject cross-thread or reentrant use before touching a device or its frame plan.
     */
    void RequireRenderThread() const {
        if (std::this_thread::get_id() != thread_) {
            throw std::logic_error("Isolated must be used on its submission thread");
        }
        if (device_->submitting_) {
            throw std::logic_error("Isolated cannot be called recursively from a view painter");
        }
    }

    /**
     * @brief Replace the surface after validating the new layout, keeping the old handle retained
     *        until the graphics device accepts the replacement.
     * @param surface Host-supplied native presentation target.
     * @param size Physical framebuffer extent of the replacement surface.
     * @param ratio Physical pixels per logical unit.
     */
    void AttachPresentation(const Surface& surface, PixelSize size, float ratio) {
        /*
         * Hosted devices already belong to an application command stream.
         */
        if (hosted_) {
            throw std::logic_error("Host graphics can only render offscreen");
        }
        ValidateSize(size, ratio);

        /*
         * Reject incompatible replacements before mutating a retained drawable.
         */
        if (GetSurfaceSupport(surface.Kind(), device_->GetBackend()) ==
            SystemSupport::UNSUPPORTED) {
            throw std::invalid_argument("Unsupported native surface for the active backend");
        }

        /*
         * Duplicate configure callbacks must not re-create a swapchain for the same window.
         */
        const bool same = surface_ && surface_->Kind() == surface.Kind() &&
                          surface_->NativeDisplay() == surface.NativeDisplay() &&
                          surface_->NativeHandle() == surface.NativeHandle() &&
                          surface_->X11Window() == surface.X11Window() &&
                          surface_->RequiresCompositorAlpha() == surface.RequiresCompositorAlpha();
        if (!same) {
#if defined(NXR_RENDER_HAS_APPLE_LAYER)
            /*
             * EGL may allocate its swap images during attach. Supply the Retina scale before
             * that allocation so the first frame already has the requested physical size.
             */
            Detail::ResizeAppleLayer(surface, size, ratio);
#endif
            device_->Attach(surface);
        }

        /*
         * Keep the ownership contract of the newest successful attach, even for the same handle.
         */
        surface_ = surface;
        if (!same) {
            RefreshOutput();
        }
        if (same && !layout_pending_ && size_ == size && pixel_ratio_ == ratio) {
            return;
        }

        /*
         * Configure the replacement directly at its requested extent.
         */
        ResizePresentation(size, ratio);
    }

    /**
     * @brief Publish the new framebuffer layout after the backend accepts its drawable extent.
     * @param size Requested dimensions or storage size for the resource.
     * @param ratio Scale or ratio applied to the current operation.
     */
    void ResizePresentation(PixelSize size, float ratio) {
        /*
         * A failed resize can leave the drawable unavailable, even when the next request
         * has the same dimensions as the last successful layout.
         */
        layout_pending_ = true;
#if defined(NXR_RENDER_HAS_APPLE_LAYER)
        if (surface_) {
            Detail::ResizeAppleLayer(*surface_, size, ratio);
        }
#endif
        device_->Resize(size, ratio);
        size_           = size;
        pixel_ratio_    = ratio;
        layout_pending_ = false;
    }

    /**
     * @brief Keep the plan stable and publish retained images after the backend accepts them.
     * @return The result of submitting the recorded frame to the backend.
     */
    template <class Plan, class Execute>
    auto Submit(Plan&& plan, Execute&& execute) {
        device_->submitting_             = true;
        device_->may_have_failed_writes_ = true;
        bool began                       = false;
        try {
            const auto& frame = std::forward<Plan>(plan)();
            began             = true;
            auto result       = std::forward<Execute>(execute)(frame);
            if constexpr (std::is_same_v<decltype(result), Detail::PresentResult>) {
                if (result.status_ == FrameStatus::RENDERED) {
                    mesh_instance_stats_ = frame.mesh_instance_stats_;
                }
                compositor_.Finish(
                    result.status_ == FrameStatus::RENDERED, result.may_have_failed_writes_);
            } else {
                mesh_instance_stats_ = frame.mesh_instance_stats_;
                compositor_.Finish(true);
            }
            device_->submitting_ = false;
            return result;
        } catch (...) {
            compositor_.Finish(false, began && device_->may_have_failed_writes_);
            device_->submitting_ = false;
            throw;
        }
    }

    /**
     * @brief Share the surface entry point between automatic updates and compose-only frames.
     * @param root Root node or directory for the operation.
     * @param update Values or state provided by the current update.
     * @param standalone Whether this is the private single-scene entry point.
     * @return Whether the frame was rendered or could not be submitted.
     */
    [[nodiscard]] FrameStatus Present(const View& root, bool update, bool standalone = false) {
        RequireRenderThread();
        if (!surface_ || layout_pending_ || size_.width_ == 0 || size_.height_ == 0) {
            return FrameStatus::SKIPPED;
        }
        const auto result = Submit(
            [&]() -> const Detail::Frame& {
                return compositor_.Build(
                    root,
                    size_,
                    pixel_ratio_,
                    FrameClearColor(),
                    output_,
                    update,
                    PostEffects(),
                    false,
                    false,
                    standalone);
            },
            [&](const Detail::Frame& frame) { return device_->Present(frame); });
        if (result.status_ == FrameStatus::RENDERED) {
            RememberLayout(size_, pixel_ratio_);
        } else if (result.status_ == FrameStatus::SURFACE_LOST) {
            /*
             * Retire the driver's window resources before releasing the native lifetime token.
             */
            RetirePresentation();
        }
        return result.status_;
    }

    /**
     * @brief Keep the compositor plan identical with and without final pixel transfer.
     * @tparam Execute Synchronous device operation consuming the completed plan.
     * @param root Scene or view hierarchy to compose.
     * @param extent Framebuffer dimensions in physical pixels.
     * @param ratio Physical pixels per logical layout unit.
     * @param update Refresh the retained contents before composition.
     * @param previewEffects Preserve the current temporal history when true.
     * @param standalone Select the direct single-scene output path where supported.
     * @param execute Finish the planned frame before returning to its owner.
     * @return Completed operation result after publishing retained state.
     * @throws std::exception For invalid dimensions, recording errors or a device failure.
     */
    template <class Execute>
    auto SubmitOffscreen(
        const View& root,
        PixelSize   extent,
        float       ratio,
        bool        update,
        bool        previewEffects,
        bool        standalone,
        Execute&&   execute) {
        RequireRenderThread();
        ValidateSize(extent, ratio);
        if (extent.width_ == 0 || extent.height_ == 0) {
            throw std::invalid_argument("Offscreen rendering requires a nonempty framebuffer");
        }
        auto result = Submit(
            [&]() -> const Detail::Frame& {
                return compositor_.Build(
                    root,
                    extent,
                    ratio,
                    FrameClearColor(),
                    output_,
                    update,
                    PostEffects(),
                    false,
                    previewEffects,
                    standalone,
                    standalone && device_->GetBackend() != Backend::GLES);
            },
            std::forward<Execute>(execute));
        RememberLayout(extent, ratio);
        return result;
    }

    /**
     * @brief Share the offscreen path between full rendering and retained composition.
     * @param root Root node or directory for the operation.
     * @param extent Native image extent in pixels.
     * @param ratio Scale or ratio applied to the current operation.
     * @param update Values or state provided by the current update.
     * @param previewEffects Whether the readback should leave temporal history unchanged.
     * @param standalone Whether this is the private single-scene entry point.
     * @return Owning image containing the requested pixels.
     */
    [[nodiscard]] Image Readback(
        const View& root,
        PixelSize   extent,
        float       ratio,
        bool        update,
        bool        previewEffects = false,
        bool        standalone     = false) {
        return SubmitOffscreen(
            root,
            extent,
            ratio,
            update,
            previewEffects,
            standalone,
            [&](const Detail::Frame& frame) { return device_->Readback(frame); });
    }

    /**
     * @brief Resolve the frame stack before the compositor selects any fullscreen targets.
     * @return Borrowed effects in order, or an empty span while the stack is bypassed.
     */
    [[nodiscard]] std::span<const PostEffect> PostEffects() const noexcept {
        return post_effects_enabled_ ? std::span<const PostEffect>{effects_}
                                     : std::span<const PostEffect>{};
    }

    /**
     * @brief Read a renderer-local checkpoint without executing its producing stack again.
     * @param capture Logical checkpoint requested by the application.
     * @param srgb Receives whether the published pixels are already encoded sRGB.
     * @return Owning top-down premultiplied RGBA8 image.
     */
    [[nodiscard]] Image ReadCapture(const PostCapture& capture, bool& srgb) {
        RequireRenderThread();
        return Submit(
            [&]() -> const Detail::Frame& { return compositor_.BuildCaptureExport(capture, srgb); },
            [&](const Detail::Frame& frame) { return device_->Readback(frame); });
    }

    /**
     * @brief Store the last usable root extent for retained PNG exports.
     * @param extent Native image extent in pixels.
     * @param ratio Scale or ratio applied to the current operation.
     */
    void RememberLayout(PixelSize extent, float ratio) noexcept {
        if (extent.width_ > 0 && extent.height_ > 0) {
            export_size_        = extent;
            export_pixel_ratio_ = ratio;
        }
    }

    /**
     * @brief Submit a View tree into a texture owned by the same host graphics stream.
     * @param root Scene or View tree supplying the frame contents.
     * @param target Host-owned native destination.
     * @param pixelRatio Physical pixels per logical point.
     * @param standalone Whether the root is the private single-scene convenience View.
     */
    void
    WriteTexture(const View& root, const HostTexture& target, float pixelRatio, bool standalone) {
        RequireRenderThread();

        /*
         * Reject native handles from independent devices before recording any View changes.
         */
        if (!hosted_) {
            throw std::logic_error("RenderToTexture requires HostGraphics");
        }
        ValidateSize(target.size_, pixelRatio);
        if (!target.handle_ || target.backend_ != device_->GetBackend() ||
            target.size_.width_ == 0 || target.size_.height_ == 0) {
            throw std::invalid_argument(
                "RenderToTexture requires a matching nonempty host texture");
        }

        /*
         * Keep the regular View and post-processing plan, replacing only its final destination.
         */
        Submit(
            [&]() -> const Detail::Frame& {
                return compositor_.Build(
                    root,
                    target.size_,
                    pixelRatio,
                    FrameClearColor(),
                    output_,
                    true,
                    PostEffects(),
                    false,
                    false,
                    standalone);
            },
            [&](const Detail::Frame& frame) {
                device_->RenderToTexture(frame, target);
                return true;
            });
        RememberLayout(target.size_, pixelRatio);
    }

    /**
     * @brief Provide a backend submission operation for an offscreen update plan.
     */
    template <class Plan>
    void Update(Plan&& plan) {
        Submit(std::forward<Plan>(plan), [&](const Detail::Frame& frame) {
            if (!frame.passes_.empty() || !frame.skia_.empty()) {
                device_->Update(frame);
            }
            return true;
        });
    }

    /**
     * @brief Retain the backing target for consecutive calls to the single-scene API.
     * @param scene Scene whose objects or effects are traversed.
     * @param camera Camera and projection used by the scene.
     * @return The current scene view exposed by the convenience API.
     */
    [[nodiscard]] const SceneView& ConvenienceScene(
        const Scene&               scene,
        const XOS::Nerion::Camera& camera) {
        if (scene_view_) {
            scene_view_->Bind(scene, camera);
        } else {
            scene_view_.emplace(scene, camera);
        }
        return *scene_view_;
    }

    /**
     * @brief Use the same clear-color override for presentation and offscreen readback.
     * @return Clear color selected for the current frame.
     */
    [[nodiscard]] Color FrameClearColor() const noexcept {
        return transparent_background_ ? Color{0, 0, 0, 0} : clear_color_;
    }

    /**
     * @brief Render submission owner.
     */
    const std::thread::id thread_{std::this_thread::get_id()};

    /**
     * @brief Mesh instance counts published only by successful submissions.
     */
    MeshInstanceStats mesh_instance_stats_;

    /**
     * @brief Attached presentation object, if any.
     */
    std::optional<Surface> surface_;

    /**
     * @brief Owns the backend context and GPU resources.
     */
    std::shared_ptr<Detail::Device> device_;

    /**
     * @brief Holds and reuses CPU frame plan buffers.
     */
    Detail::Compositor compositor_;

    /**
     * @brief Last framebuffer extent accepted by the graphics backend.
     */
    PixelSize size_;

    /**
     * @brief Scale between logical view bounds and the framebuffer.
     */
    float pixel_ratio_{1};

    /**
     * @brief A failed drawable configuration must be retried before presenting again.
     */
    bool layout_pending_{};

    /**
     * @brief Last nonempty root layout from Resize, update or a completed frame.
     */
    PixelSize export_size_;

    /**
     * @brief Physical-to-logical scale for the saved root layout.
     */
    float export_pixel_ratio_{1};

    /**
     * @brief Default opaque background.
     */
    Color clear_color_{0.035f, 0.045f, 0.06f, 1};

    /**
     * @brief Whether to clear to zero alpha while retaining the user's configured clear color.
     */
    bool transparent_background_{};

    /**
     * @brief Final transform shared by the presentation and readback paths.
     */
    OutputTransform output_;

    /**
     * @brief Follow destination changes until the caller explicitly selects a transform.
     */
    bool automatic_output_ = true;

    /**
     * @brief Authored final effects and their optional output conversion marker.
     */
    std::vector<PostEffect> effects_;

    /**
     * @brief Whether to submit the authored final effect stack.
     */
    bool post_effects_enabled_{true};

    /**
     * @brief Last single-scene View, retaining a GPU backing image between convenience calls.
     */
    std::optional<SceneView> scene_view_;

    /**
     * @brief Persistent root for app-owned SceneView, SkiaView, and other layers.
     */
    ViewGroup root_;

    /**
     * @brief True when the renderer borrows the application's offscreen graphics stream.
     */
    bool hosted_{};

    /**
     * @brief A hosted UI peer inherits its consumer's encoding independently of any override.
     */
    bool display_texture_{};
};

/**
 * @brief Start with an initialized device and no attached native target.
 * @param options Options controlling the requested operation.
 */
Isolated::Isolated(IsolatedOptions options)
    : impl_(Impl::Open(nullptr, {}, 1, std::move(options))) {
}

/**
 * @brief Validate a backend-specific handoff before exposing the private submission device.
 * @return Device owned by this renderer.
 */
Detail::Device& Isolated::SubmissionDevice() const {
    impl_->RequireRenderThread();
    return *impl_->device_;
}

/**
 * @brief Validate the headless extent before initializing the selected backend.
 * @param width Positive physical width of the default image.
 * @param height Positive physical height of the default image.
 * @param options Backend selection and runtime settings.
 */
Isolated::Isolated(int width, int height, IsolatedOptions options) {
    const PixelSize extent{width, height};
    ValidateSize(extent, 1);
    if (width == 0 || height == 0) {
        throw std::invalid_argument("Headless rendering requires a positive width and height");
    }
    impl_ = Impl::Open(nullptr, extent, 1, std::move(options));
}

/**
 * @brief Delegate initialization and attach the supplied host target.
 * @param surface Native presentation surface supplied by the host.
 * @param options Options controlling the requested operation.
 */
Isolated::Isolated(Surface surface, IsolatedOptions options)
    : Isolated(std::move(surface), PixelSize{}, 1.0f, std::move(options)) {
}

/**
 * @brief Create an Isolated and install the host surface with a usable initial framebuffer size.
 * @param surface Host window or layer retained according to its Surface ownership policy.
 * @param framebufferSize Physical pixel size, or a zero dimension to pause presentation.
 * @param pixelRatio Physical pixels per logical unit.
 * @param options Backend and runtime settings used to create the device.
 */
Isolated::Isolated(
    Surface         surface,
    PixelSize       framebufferSize,
    float           pixelRatio,
    IsolatedOptions options)
    : impl_(Impl::Open(&surface, framebufferSize, pixelRatio, std::move(options))) {
}

/**
 * @brief Release the privately owned device and compositor in submission order.
 */
Isolated::~Isolated() = default;

/**
 * @brief Create a new compositor and retain the common backend for its submissions.
 * @param host Existing hosted renderer on the current submission thread.
 */
Isolated::Isolated(Impl& host)
    : impl_(std::make_unique<Impl>(host.device_, host.display_texture_)) {
}

/**
 * @brief Allocate per-client state for offscreen rendering on the same host stream.
 * @return Independent logical renderer sharing this hosted device.
 */
std::unique_ptr<Isolated> Isolated::CreateHostedPeer() const {
    impl_->RequireRenderThread();
    if (!impl_->hosted_) {
        throw std::logic_error("Renderer peers require a borrowed host device");
    }
    return std::unique_ptr<Isolated>(new Isolated(*impl_));
}

/**
 * @brief Keep the old handle alive until the backend accepts the new one.
 * @param surface Native presentation surface supplied by the host.
 */
void Isolated::AttachSurface(Surface surface) {
    impl_->RequireRenderThread();
    impl_->AttachPresentation(surface, impl_->size_, impl_->pixel_ratio_);
}

/**
 * @brief Attach and configure a new drawable before accepting presentation work.
 * @param surface Replacement native surface supplied by the host.
 * @param framebufferSize Current physical extent of the replacement drawable.
 * @param pixelRatio Physical pixels per logical unit.
 */
void Isolated::AttachSurface(Surface surface, PixelSize framebufferSize, float pixelRatio) {
    impl_->RequireRenderThread();
    impl_->AttachPresentation(surface, framebufferSize, pixelRatio);
    impl_->RememberLayout(framebufferSize, pixelRatio);
}

/**
 * @brief Detach at the native API before releasing the host handle.
 */
void Isolated::DetachSurface() {
    impl_->RequireRenderThread();

    /*
     * A texture renderer has no presentation resources or surface-owned handles to retire.
     */
    impl_->RetirePresentation();
}

/**
 * @brief Validate the host extent and propagate only changed dimensions or scale.
 * @param size Requested dimensions or storage size for the resource.
 * @param pixelRatio Scale from logical dimensions to device pixels.
 */
void Isolated::Resize(PixelSize size, float pixelRatio) {
    impl_->RequireRenderThread();
    ValidateSize(size, pixelRatio);
    if (impl_->layout_pending_ || impl_->size_ != size || impl_->pixel_ratio_ != pixelRatio) {
        impl_->ResizePresentation(size, pixelRatio);
    }
    impl_->RememberLayout(size, pixelRatio);
}

/**
 * @brief Update the clear color on the submission thread for subsequent frames.
 * @param color Color value or attachment used by the operation.
 */
void Isolated::SetClearColor(Color color) {
    impl_->RequireRenderThread();
    impl_->clear_color_ = color;
}

/**
 * @brief Override the clear color with transparent black. Disable to restore the clear color.
 * @param enabled Whether the frame should start with zero alpha.
 */
void Isolated::SetTransparentBackground(bool enabled) {
    impl_->RequireRenderThread();
    impl_->transparent_background_ = enabled;
}

/**
 * @brief Set the output transform for the composited View Tree.
 * @param transform Tone mapper, exposure and transfer function for subsequent frames.
 */
void Isolated::SetOutputTransform(OutputTransform transform) {
    impl_->RequireRenderThread();
    if (!std::isfinite(transform.exposure_) || transform.exposure_ < 0) {
        throw std::invalid_argument("Output exposure must be finite and nonnegative");
    }
    impl_->output_           = transform;
    impl_->automatic_output_ = false;
}

/**
 * @brief Drop an explicit override and follow the current and subsequent destinations.
 */
void Isolated::UseAutomaticOutput() {
    impl_->RequireRenderThread();
    impl_->automatic_output_ = true;
    impl_->RefreshOutput();
}

/**
 * @brief Return the same transform used to build the next frame and tag its PNG export.
 */
OutputTransform Isolated::GetOutputTransform() const {
    impl_->RequireRenderThread();
    return impl_->output_;
}

/**
 * @brief Encode linear scene color once when the destination expects display sRGB.
 */
void Isolated::UseDisplayOutput() {
    impl_->RequireRenderThread();
    SetOutputTransform(impl_->DisplayOutput());
}

/**
 * @brief Replace the renderer-local curve and snapshot its application inputs.
 * @param options Program, textures and finite application uniforms for the output pass.
 * @throws std::invalid_argument If an installed program has a nonfinite uniform.
 */
void Isolated::SetCustomToneMapping(const ShaderOptions& options) {
    impl_->RequireRenderThread();
    if (!options.program_) {
        impl_->compositor_.SetCustomToneMapping({});
        return;
    }
    // The shared ShaderPass validator snapshots options before the previous curve is replaced.
    impl_->compositor_.SetCustomToneMapping(PostEffect::Shader(options).ShaderSettings());
}

/**
 * @brief Replace the ordered effect stack run after View Tree composition.
 * @param effects Full-frame effects. Place OUTPUT where conversion should occur, or omit it to
 * use display color throughout the stack. An empty list skips the effects.
 */
void Isolated::SetPostEffects(const std::vector<PostEffect>& effects) {
    impl_->RequireRenderThread();
    impl_->effects_ = effects;
}

/**
 * @brief Bypass the final stack without clearing the authored effect list.
 * @param enabled Whether to run the stack on the next composition.
 */
void Isolated::SetPostEffectsEnabled(bool enabled) {
    impl_->RequireRenderThread();
    impl_->post_effects_enabled_ = enabled;
}

/**
 * @brief Drop temporal post-process images while keeping the configured effect stacks.
 */
void Isolated::ResetPostProcessingHistory() {
    impl_->RequireRenderThread();
    impl_->compositor_.ResetPostProcessingHistory();
}

/**
 * @brief Report the device selected at construction.
 * @return Graphics backend implemented by this device.
 */
Backend Isolated::GetBackend() const noexcept {
    return impl_->device_->GetBackend();
}

/**
 * @brief Report whether the selected backend supports GPU-backed SkiaView layers.
 * @return True when the active backend can paint GPU-backed Skia views.
 */
bool Isolated::SupportsSkia() const noexcept {
    return impl_->device_->SupportsSkia();
}

/**
 * @brief Report whether the backend can run SceneView's opaque screen-space reflections.
 * @return True when the backend supports the view's screen-space reflection pass.
 */
bool Isolated::SupportsScreenSpaceReflections() const noexcept {
    return impl_->device_->SupportsScreenSpaceReflections();
}

/**
 * @brief Report whether the backend supports diffuse screen-space indirect light.
 * @return True when the backend can run the diffuse screen-space light pass.
 */
bool Isolated::SupportsScreenSpaceIndirectLight() const noexcept {
    return impl_->device_->SupportsScreenSpaceIndirectLight();
}

/**
 * @brief Report whether the backend supports screen-space ambient occlusion.
 * @return True when the backend can run screen-space contact occlusion.
 */
bool Isolated::SupportsScreenSpaceAmbientOcclusion() const noexcept {
    return impl_->device_->SupportsScreenSpaceAmbientOcclusion();
}

/**
 * @brief Count forward pipeline creations or GLES program links.
 * @return Cumulative count since creation of the current device, including cache evictions.
 */
std::uint64_t Isolated::ForwardPipelineBuildCount() const noexcept {
    return impl_->device_->ForwardPipelineBuildCount();
}

/**
 * @brief Query the current device without creating a forward pipeline.
 * @return Number of resident lighting pipelines or GLES programs.
 */
std::size_t Isolated::ForwardPipelineCacheSize() const noexcept {
    return impl_->device_->ForwardPipelineCacheSize();
}

/**
 * @brief Trim the active device's reusable material pipelines without waiting for the GPU.
 * @param keep Upper bound on resident forward entries after retirement.
 * @throws std::runtime_error If activation of the graphics context fails.
 */
void Isolated::TrimForwardPipelineCache(std::size_t keep) {
    impl_->device_->TrimForwardPipelineCache(keep);
}

/**
 * @brief Borrow the active backend's native driver description for this renderer's lifetime.
 * @return Driver description borrowed from the renderer's backend.
 */
std::string_view Isolated::GetDriverName() const noexcept {
    return impl_->device_->GetDriverName();
}

/**
 * @brief Transfer a View to the root of this Isolated instance in back-to-front order.
 * @param view View being painted, exported or located in the compositor cache.
 * @return Reference to the view now owned by the root group.
 */
View& Isolated::Add(std::unique_ptr<View> view) {
    return Root().Add(std::move(view));
}

/**
 * @brief Construct a retained scene layer through the same insertion path as custom Views.
 * @param scene Shared object tree consumed by the layer.
 * @param camera Shared camera used for this layer's projection.
 * @return Layer owned by the root group.
 */
SceneView& Isolated::CreateSceneView(
    const std::shared_ptr<const Scene>&               scene,
    const std::shared_ptr<const XOS::Nerion::Camera>& camera) {
    return CreateView<SceneView>(scene, camera);
}

/**
 * @brief Access the owned View Tree for ordering, grouping or removing layers.
 * @return Mutable reference to the root group, valid for the renderer's lifetime.
 */
ViewGroup& Isolated::Root() {
    impl_->RequireRenderThread();
    return impl_->root_;
}

/**
 * @brief Update and present the owned View Tree in one submission.
 * @return Outcome of recording and presenting the updated frame.
 */
FrameStatus Isolated::Render() {
    return Render(Root());
}

/**
 * @brief Skip unrenderable surfaces before planning or submitting a frame.
 * @param root Root node or directory for the operation.
 * @return Whether the frame was rendered or could not be submitted.
 */
FrameStatus Isolated::Render(const View& root) {
    return impl_->Present(root, true);
}

/**
 * @brief Warm visible materials, textures and native pipelines without presenting or reading back.
 * @param scene Scene with the same features, pass configuration and geometry used for drawing.
 * @param camera Camera defining the visible draw set.
 * @details Call on the submission thread after sizing the renderer. This submits an offscreen
 * update, which may advance temporal effects. Pipelines remain subject to the device LRU budget.
 * @throws std::logic_error If the renderer has no drawable extent.
 * @throws std::runtime_error If the device cannot prepare the requested scene.
 */
void Isolated::Compile(const Scene& scene, const XOS::Nerion::Camera& camera) {
    impl_->RequireRenderThread();
    if (impl_->export_size_.width_ <= 0 || impl_->export_size_.height_ <= 0) {
        throw std::logic_error("Set a positive size before compiling a scene");
    }
    const ScopedExposure exposure{impl_->output_, camera};
    UpdateView(
        impl_->ConvenienceScene(scene, camera), impl_->export_size_, impl_->export_pixel_ratio_);
}

/**
 * @brief Render the reusable single-scene View through the View Tree entry point.
 * @param scene Scene whose objects or effects are traversed.
 * @param camera Camera and projection used by the scene.
 * @return Whether the frame was rendered or could not be submitted.
 */
FrameStatus Isolated::Render(const Scene& scene, const XOS::Nerion::Camera& camera) {
    impl_->RequireRenderThread();
    // Keep the simple scene entry point's backing image reusable across sequential frames.
    const ScopedExposure exposure{impl_->output_, camera};
    return impl_->Present(impl_->ConvenienceScene(scene, camera), true, true);
}

/**
 * @brief Refresh all drawable layers of the owned tree without presenting.
 */
void Isolated::UpdateViews() {
    UpdateView(Root());
}

/**
 * @brief Update a View or subtree using the renderer's current size and pixel ratio.
 * @param root Root of the scene or view tree to traverse.
 */
void Isolated::UpdateView(const View& root) {
    UpdateView(root, impl_->size_, impl_->pixel_ratio_);
}

/**
 * @brief Update drawable Views into their own GPU targets without presentation.
 * @param root View or subtree to paint using the supplied root layout extent.
 * @param size Physical extent of the layout containing the View.
 * @param pixelRatio Physical pixels per logical pixel.
 */
void Isolated::UpdateView(const View& root, PixelSize size, float pixelRatio) {
    impl_->RequireRenderThread();
    ValidateSize(size, pixelRatio);
    if (size.width_ == 0 || size.height_ == 0) {
        return;
    }
    impl_->Update([&]() -> const Detail::Frame& {
        return impl_->compositor_.BuildUpdate(
            root, size, pixelRatio, impl_->FrameClearColor(), impl_->output_.RequiresHdr());
    });
    impl_->RememberLayout(size, pixelRatio);
}

/**
 * @brief Record the capture using the same device as the eventual reflection draw.
 * @param renderer Offscreen submission owner on its render thread.
 * @param scene Source scene borrowed for frame recording.
 */
void CubeCamera::Update(Isolated& renderer, const Scene& scene) const {
    renderer.UpdateCube(*this, scene);
}

/**
 * @brief Record and submit a cube capture independently of the attached surface.
 * @param camera Capture origin, clipping interval and destination.
 * @param scene Borrowed source scene evaluated while recording.
 */
void Isolated::UpdateCube(const CubeCamera& camera, const Scene& scene) {
    impl_->RequireRenderThread();
    impl_->Update([&]() -> const Detail::Frame& {
        return impl_->compositor_.BuildCube(camera, scene, impl_->FrameClearColor());
    });
}

/**
 * @brief Paint a SkiaView using its explicit bounds or the renderer's size when it fills.
 * @param view View that retains the completed drawing on this renderer.
 * @param painter Receives the GPU-backed canvas for the duration of the call.
 */
void Isolated::Draw(const SkiaView& view, const SkiaView::Painter& painter) {
    impl_->RequireRenderThread();
    auto size = impl_->size_;
    if (const auto bounds = view.Bounds()) {
        const double width  = std::round(double(bounds->width_) * impl_->pixel_ratio_);
        const double height = std::round(double(bounds->height_) * impl_->pixel_ratio_);
        if (width > Detail::maxFramebufferExtent || height > Detail::maxFramebufferExtent) {
            throw std::invalid_argument(
                "SkiaView backing image exceeds the maximum framebuffer extent");
        }
        size = {static_cast<int>(width), static_cast<int>(height)};
    }
    Draw(view, painter, size, impl_->pixel_ratio_);
}

/**
 * @brief Paint a SkiaView of a supplied physical size before attaching or composing it.
 * @param view View that retains the completed drawing on this renderer.
 * @param painter Receives a clean SkCanvas in local logical pixels for the duration of the
 * call.
 * @param size Physical extent of the View's backing image.
 * @param pixelRatio Physical pixels per logical pixel.
 */
void Isolated::Draw(
    const SkiaView&          view,
    const SkiaView::Painter& painter,
    PixelSize                size,
    float                    pixelRatio) {
    impl_->RequireRenderThread();
    ValidateSize(size, pixelRatio);
    if (!painter || size.width_ == 0 || size.height_ == 0) {
        throw std::invalid_argument("Drawing a SkiaView requires a painter and nonempty size");
    }
    impl_->Update([&]() -> const Detail::Frame& {
        return impl_->compositor_.BuildSkia(
            view, painter, size, pixelRatio, impl_->output_.RequiresHdr());
    });
}

/**
 * @brief Present the last completed GPU images from the owned View Tree.
 * @return Presentation status for the retained GPU images.
 */
FrameStatus Isolated::Compose() {
    return Compose(Root());
}

/**
 * @brief Present the latest painted images in tree order without running any content painters.
 * @param root View hierarchy ordered from back to front.
 * @return Submission status for the current frame.
 */
FrameStatus Isolated::Compose(const View& root) {
    return impl_->Present(root, false);
}

/**
 * @brief Submit a fully composed View tree into a host-owned GPU texture.
 * @param root View tree to render.
 * @param target Host-owned destination texture and its physical extent.
 * @param pixelRatio Physical pixels per logical point.
 */
void Isolated::RenderToTexture(const View& root, const HostTexture& target, float pixelRatio) {
    impl_->WriteTexture(root, target, pixelRatio, false);
}

/**
 * @brief Render all layers attached to this renderer into the host texture.
 * @param target Native destination in the host graphics device.
 * @param pixelRatio Physical pixels per logical point.
 */
void Isolated::RenderToTexture(const HostTexture& target, float pixelRatio) {
    RenderToTexture(Root(), target, pixelRatio);
}

/**
 * @brief Draw a scene into the host's texture with the frame plan used for direct scene rendering.
 * @param scene Scene borrowed while recording.
 * @param camera Camera used for the scene's projection.
 * @param target Native destination in the host graphics device.
 * @param pixelRatio Physical pixels per logical point.
 */
void Isolated::RenderToTexture(
    const Scene&               scene,
    const XOS::Nerion::Camera& camera,
    const HostTexture&         target,
    float                      pixelRatio) {
    impl_->RequireRenderThread();
    const ScopedExposure exposure{impl_->output_, camera};
    impl_->WriteTexture(impl_->ConvenienceScene(scene, camera), target, pixelRatio, true);
}

/**
 * @brief Drain recent presented-frame GPU durations in milliseconds.
 * @details Enable IsolatedOptions::enable_gpu_timing_ at construction and call this method on
 * the submission thread. Empty until a timed frame completes or when timing is unavailable.
 * @return Up to 128 completed frame samples in completion order.
 */
std::vector<float> Isolated::TakeGpuFrameTimes() {
    impl_->RequireRenderThread();
    return impl_->device_->TakeGpuFrameTimes();
}

/**
 * @brief Return the native mesh instance commands recorded on the submission thread.
 * @return Counts from the most recent successful renderer submission.
 */
MeshInstanceStats Isolated::LastMeshInstanceStats() const noexcept {
    return impl_->mesh_instance_stats_;
}

/**
 * @brief Run the same frame plan through the device's explicit synchronous readback path.
 * @param size Requested dimensions or storage size for the resource.
 * @param pixelRatio Scale from logical dimensions to device pixels.
 * @return Owning image containing the requested pixels.
 */
Image Isolated::RenderToImage(PixelSize size, float pixelRatio) {
    return RenderToImage(Root(), size, pixelRatio);
}

/**
 * @brief Update and capture the owned View Tree using its configured image layout.
 * @return Owned top-down premultiplied RGBA8 image.
 */
Image Isolated::RenderToImage() {
    return RenderToImage(impl_->export_size_, impl_->export_pixel_ratio_);
}

/**
 * @brief Update and compose offscreen, then wait for a top-down RGBA8 readback with
 * premultiplied alpha.
 * @param root View tree to compose.
 * @param size Physical extent of the offscreen target.
 * @param pixelRatio Conversion from logical bounds to physical pixels.
 * @return CPU image after completion of rendering.
 */
Image Isolated::RenderToImage(const View& root, PixelSize size, float pixelRatio) {
    return impl_->Readback(root, size, pixelRatio, true);
}

/**
 * @brief Render a standalone scene into a top-down premultiplied RGBA8 image.
 * @param scene Scene containing the objects to render.
 * @param camera Camera used with the image aspect ratio.
 * @param size Physical dimensions of the result.
 * @param pixelRatio Conversion from logical points to physical pixels.
 * @return Image after rendering and readback complete.
 */
Image Isolated::RenderToImage(
    const Scene&               scene,
    const XOS::Nerion::Camera& camera,
    PixelSize                  size,
    float                      pixelRatio) {
    impl_->RequireRenderThread();
    const ScopedExposure exposure{impl_->output_, camera};
    return impl_->Readback(
        impl_->ConvenienceScene(scene, camera), size, pixelRatio, true, false, true);
}

/**
 * @brief Submit the ordinary offscreen scene and wait for its final color write.
 * @param scene Borrowed scene with live graph bindings.
 * @param camera Camera used to record this frame.
 * @throws std::exception For invalid inputs or a device completion failure.
 */
void Isolated::RenderOffscreenAndWait(const Scene& scene, const XOS::Nerion::Camera& camera) {
    impl_->RequireRenderThread();
    const ScopedExposure exposure{impl_->output_, camera};
    impl_->SubmitOffscreen(
        impl_->ConvenienceScene(scene, camera),
        impl_->export_size_,
        impl_->export_pixel_ratio_,
        true,
        false,
        true,
        [&](const Detail::Frame& frame) {
            impl_->device_->RenderOffscreenAndWait(frame);
            return FrameStatus::RENDERED;
        });
}

/**
 * @brief Reuse the configured layout for a standalone scene capture.
 * @param scene Scene containing the objects to render.
 * @param camera Camera used at the image aspect ratio.
 * @return Owned top-down premultiplied RGBA8 image.
 */
Image Isolated::RenderToImage(const Scene& scene, const XOS::Nerion::Camera& camera) {
    return RenderToImage(scene, camera, impl_->export_size_, impl_->export_pixel_ratio_);
}

/**
 * @brief Read back the latest completed layers of the owned View Tree.
 * @param size Physical dimensions in pixels.
 * @param pixelRatio Physical pixels per logical point.
 * @return Owned image containing the composed readback pixels.
 */
Image Isolated::ComposeToImage(PixelSize size, float pixelRatio) {
    return ComposeToImage(Root(), size, pixelRatio);
}

/**
 * @brief Read back a composition of already-painted Views without running content painters.
 * @param root Root of the scene or view tree to traverse.
 * @param size Physical dimensions in pixels.
 * @param pixelRatio Physical pixels per logical point.
 * @return Owned image containing the composed readback pixels.
 */
Image Isolated::ComposeToImage(const View& root, PixelSize size, float pixelRatio) {
    return impl_->Readback(root, size, pixelRatio, false);
}

/**
 * @brief Save the owned tree's composed output to a straight-alpha PNG.
 * @param path Filesystem path to the local asset or output file.
 */
void Isolated::SavePng(const std::filesystem::path& path) {
    const auto image =
        impl_->Readback(Root(), impl_->export_size_, impl_->export_pixel_ratio_, false, true);
    Detail::WritePng(image, path, impl_->output_.srgb_);
}

/**
 * @brief Save one painted View or subtree as a PNG in its own coordinates.
 * @param view View being painted, exported or located in the compositor cache.
 * @param path Filesystem path to the local asset or output file.
 * @details Uses retained GPU contents and View effects. Uses the current output color
 * transform. Paint the View before saving it. Uncovered pixels remain transparent.
 */
void Isolated::SavePng(const View& view, const std::filesystem::path& path) {
    impl_->RequireRenderThread();
    const auto image = impl_->Submit(
        [&]() -> const Detail::Frame& {
            return impl_->compositor_.BuildViewExport(
                view, impl_->export_size_, impl_->export_pixel_ratio_, impl_->output_);
        },
        [&](const Detail::Frame& frame) { return impl_->device_->Readback(frame); });
    Detail::WritePng(image, path, impl_->output_.srgb_);
}

/**
 * @brief Render a standalone scene and encode its final output in one export call.
 * @param scene Scene to render in the offscreen image.
 * @param camera Camera used at the image's aspect ratio.
 * @param path Destination for the straight-alpha PNG.
 * @param size Image dimensions in physical pixels.
 * @param pixelRatio Physical pixels per logical unit.
 */
void Isolated::SavePng(
    const Scene&                 scene,
    const XOS::Nerion::Camera&   camera,
    const std::filesystem::path& path,
    PixelSize                    size,
    float                        pixelRatio) {
    const auto image = RenderToImage(scene, camera, size, pixelRatio);
    Detail::WritePng(image, path, impl_->output_.srgb_);
}

/**
 * @brief Render and save using the configured image layout.
 * @param scene Scene to render.
 * @param camera Camera used at the image aspect ratio.
 * @param path Destination straight-alpha PNG file.
 */
void Isolated::SavePng(
    const Scene&                 scene,
    const XOS::Nerion::Camera&   camera,
    const std::filesystem::path& path) {
    SavePng(scene, camera, path, impl_->export_size_, impl_->export_pixel_ratio_);
}

/**
 * @brief Determine whether a saved sample is available on this renderer's device.
 * @param capture Identity previously supplied to a Save effect.
 * @return True when an accepted composition has published its image.
 */
bool Isolated::HasCapture(const PostCapture& capture) const {
    impl_->RequireRenderThread();
    return impl_->compositor_.HasCapture(capture);
}

/**
 * @brief Synchronize with the latest checkpoint and read its pixels without revisiting layers.
 * @param capture Identity of the renderer-local saved image.
 * @return Captured pixels in RGBA8, preserving alpha and the stored color encoding.
 */
Image Isolated::CaptureToImage(const PostCapture& capture) {
    bool srgb{};
    return impl_->ReadCapture(capture, srgb);
}

/**
 * @brief Save a checkpoint with the color profile from its original position in the stack.
 * @param capture Identity of the renderer-local saved image.
 * @param path File where the encoded PNG is written.
 */
void Isolated::SavePng(const PostCapture& capture, const std::filesystem::path& path) {
    bool       srgb{};
    const auto image = impl_->ReadCapture(capture, srgb);
    Detail::WritePng(image, path, srgb);
}

}  // namespace XOS::Nerion
