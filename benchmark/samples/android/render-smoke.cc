/**
 * @file render-smoke.cc
 * @brief Exercise retained NXR Views, readback and ANativeWindow presentation from NativeActivity.
 */

#include "../samba/playback.h"

#include "../../../components/nerion/asset/fbx/fbx-loader.h"
#include "../../../components/nerion/isolated.h"
#include "../../../components/nerion/platform/android/surface.h"
#include "../../../components/nerion/scene/camera/perspective.h"
#include "../../../components/nerion/scene/mesh.h"
#include "../../../components/nerion/scene/scene-bounds.h"
#include "../../../components/nerion/scene/scene.h"
#include "../../tests/draco-fixture.h"

#include <android/asset_manager.h>
#include <android/log.h>
#include <android/native_activity.h>
#include <android/native_window.h>

#if defined(NXR_HAS_SKIA)
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPaint.h"
#endif

#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

namespace {

/**
 * @brief Tag used by the host-side smoke runner and adb logcat.
 */
constexpr auto kLogTag = "NXRRenderSmoke";

/**
 * @brief Validate one interior texel of the RGBA8 composite.
 * @param image Completed offscreen composite.
 * @param x Horizontal coordinate in physical pixels.
 * @param y Vertical coordinate from the top edge in physical pixels.
 * @param rgba Expected RGBA8 channels, allowing one byte of rounding error.
 */
void ExpectPixel(const XOS::Nerion::Image& image, int x, int y, const std::array<int, 4>& rgba) {
    const auto offset = static_cast<std::size_t>(y * image.size_.width_ + x) * rgba.size();
    for (std::size_t channel = 0; channel < rgba.size(); ++channel) {
        if (std::abs(static_cast<int>(image.pixels_.at(offset + channel)) - rgba[channel]) > 1) {
            __android_log_print(
                ANDROID_LOG_ERROR, kLogTag, "pixel (%d,%d) channel %zu expected %d got %u",
                x, y, channel, rgba[channel], image.pixels_.at(offset + channel));
            throw std::runtime_error("Offscreen View composition differs from the smoke fixture");
        }
    }
}

/**
 * @brief Check the scene and separately composited HUD in a top-down output.
 * @param image RGBA image from the renderer's View tree.
 * @param attached Whether an Android window is consuming display RGB.
 */
void ExpectScene(const XOS::Nerion::Image& image, bool attached) {
    if (attached) {
        ExpectPixel(image, 1, 1, {0, 0, 0, 0});
        ExpectPixel(image, 10, 12, {99, 225, 240, 255});
        ExpectPixel(image, image.size_.width_ / 2, image.size_.height_ / 2, {255, 137, 71, 255});
        return;
    }
    ExpectPixel(image, 1, 1, {0, 0, 0, 0});
    ExpectPixel(image, 10, 12, {32, 191, 223, 255});
    ExpectPixel(image, image.size_.width_ / 2, image.size_.height_ / 2, {255, 64, 16, 255});
}

/**
 * @brief Stage a packaged fixture for the public filesystem-based asset loaders.
 * @param activity Framework asset manager and private file directory.
 * @param filename Name of the immutable fixture in the APK.
 * @return Staged file path in the Activity's private directory.
 */
std::filesystem::path StageAsset(const ANativeActivity& activity, const char* filename) {
    const std::unique_ptr<AAsset, decltype(&AAsset_close)> asset{
        AAssetManager_open(activity.assetManager, filename, AASSET_MODE_BUFFER), AAsset_close};
    const auto* bytes = asset ? static_cast<const char*>(AAsset_getBuffer(asset.get())) : nullptr;
    if (!bytes) {
        throw std::runtime_error(std::string{"Missing Android smoke asset "} + filename);
    }
    const auto    path = std::filesystem::path{activity.internalDataPath} / filename;
    std::ofstream file(path, std::ios::binary);
    file.write(bytes, AAsset_getLength(asset.get()));
    file.close();
    if (!file) {
        throw std::runtime_error(std::string{"Could not stage Android smoke asset "} + filename);
    }
    return path;
}

/**
 * @brief Load the packaged ASCII FBX with Bionic and verify its fractional translation.
 * @param activity Framework asset manager and private file directory.
 */
void CheckAsciiAsset(const ANativeActivity& activity) {
    const auto path   = StageAsset(activity, "fbx-concave.fbx");
    const auto model  = XOS::Nerion::FBXLoader{}.Load(path);
    const auto bounds = model.scene_ ? XOS::Nerion::SceneBounds::From(*model.scene_) : std::nullopt;
    if (!bounds || bounds->minimum_.x_ != 0.25f || bounds->maximum_.x_ != 2.25f) {
        throw std::runtime_error("Android ASCII FBX bounds do not match the source asset");
    }
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "NXR_FBX_ASCII_LOADED");
}

/**
 * @brief Verify Draco GLB animation and GPU deformation against its raw glTF equivalent.
 * @param activity Framework asset manager and private file directory.
 * @param renderer Device that will present the Activity's native window.
 */
void CheckAnimatedAsset(const ANativeActivity& activity, XOS::Nerion::Isolated& renderer) {
    using XOS::Nerion::test::CaptureDraco;

    // Reuse the desktop fixture to check shared geometry, independent skeletons and two poses.
    const auto raw = CaptureDraco(renderer, StageAsset(activity, "gltf-draco-raw.gltf"));
    const auto glb = CaptureDraco(renderer, StageAsset(activity, "gltf-draco.glb"));
    if (raw[0].pixels_ != glb[0].pixels_ || raw[1].pixels_ != glb[1].pixels_) {
        throw std::runtime_error("Android Draco GLB animation differs from the raw glTF fixture");
    }
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "NXR_DRACO_ANIMATION_MATCHED");
}

/**
 * @brief Read a boolean extra from the NativeActivity launch intent.
 * @param activity Framework activity and the main thread's JNI environment.
 * @param name NUL-terminated intent key.
 * @return True when the extra is present and set.
 */
bool ReadIntentFlag(const ANativeActivity& activity, const char* name) {
    auto* const env        = activity.env;
    const auto  type       = env->GetObjectClass(activity.clazz);
    const auto  getIntent  = env->GetMethodID(type, "getIntent", "()Landroid/content/Intent;");
    const auto  intent     = env->CallObjectMethod(activity.clazz, getIntent);
    const auto  intentType = env->GetObjectClass(intent);
    const auto  getExtra   = env->GetMethodID(intentType, "getBooleanExtra", "(Ljava/lang/String;Z)Z");
    const auto  key        = env->NewStringUTF(name);
    return env->CallBooleanMethod(intent, getExtra, key, JNI_FALSE) == JNI_TRUE;
}

/**
 * @brief Keep a fixed scene, its HUD and the rendering device alive across window replacement.
 */
struct SmokeHost {
    /**
     * @brief Author the same scene for GLES and Vulkan and defer device creation until attachment.
     * @param backend Explicit device selected by the launch intent.
     * @param useSkia Whether to paint the HUD through a GPU Ganesh context.
     */
    SmokeHost(XOS::Nerion::Backend backend, bool useSkia) : backend_(backend), use_skia_(useSkia) {
        using namespace XOS::Nerion;
        scene_.SetMsaaSamples(4);

        auto box = std::make_shared<Mesh>(Geometry::Box(1.1f, 1.1f, 0.4f),
                                          MeshBasicMaterial{Color{1, 0.25f, 0.0625f, 1}});
        box->rotation_.z_ = 0.15f;
        scene_.Add(box);

        // Transmissive geometry shares the same multisampled View as the opaque object.
        MeshStandardMaterial glass;
        glass.transmission_         = 1;
        glass.ior_                  = 1.32f;
        glass.roughness_            = 0.25f;
        glass.thickness_            = 0.35f;
        glass.attenuation_color_    = {0.35f, 0.75f, 1, 1};
        glass.attenuation_distance_ = 0.65f;
        auto pane = std::make_shared<Mesh>(Geometry::Box(0.36f, 0.9f, 0.12f), glass);
        pane->position_.Set(0.68f, 0, 0.2f);
        scene_.Add(pane);

        camera_.position_.z_ = 4;
        hud_.FillRect({8, 8, 20, 12}, {0.125f, 0.75f, 0.875f, 1});
    }

    /**
     * @brief Attach the selected HUD painter to the same retained View tree as the scene.
     */
    void CreateHud() {
        using namespace XOS::Nerion;
        if (!use_skia_) {
            renderer_->CreateView<CanvasView>(hud_);
            return;
        }
#if defined(NXR_HAS_SKIA)
        if (renderer_->SupportsSkia()) {
            renderer_->CreateView<SkiaView>([this](SkCanvas& canvas) {
                // Rendering a CPU-backed substitute would miss the native resource-sharing path.
                if (!canvas.recordingContext()) {
                    throw std::runtime_error("Android SkiaView did not receive a GPU canvas");
                }
                ++skia_paints_;
                SkPaint paint;
                paint.setColor4f({0.125f, 0.75f, 0.875f, 1}, SkColorSpace::MakeSRGBLinear().get());
                canvas.drawRect(SkRect::MakeXYWH(8, 8, 20, 12), paint);
                paint.setAntiAlias(true);
                canvas.drawCircle(36, 14, 3.5f, paint);
            });
            return;
        }
#endif
        throw std::runtime_error("The selected Android backend cannot paint Skia HUDs");
    }

    /**
     * @brief Create or reattach the renderer while the framework-owned window is live.
     * @param window Window supplied by the NativeActivity creation callback.
     * @param activity Supplies the fixtures to check when the renderer is first attached.
     */
    void Attach(ANativeWindow* window, const ANativeActivity& activity) {
        using namespace XOS::Nerion;
        const auto surface = AndroidWindowSurface(window).WithCompositorAlpha();
        if (!renderer_) {
            renderer_ = std::make_unique<Isolated>(
                surface, IsolatedOptions{.backend_ = backend_, .transparent_background_ = true});
            CheckAnimatedAsset(activity, *renderer_);
            renderer_->CreateView<SceneView>(scene_, camera_);
            CreateHud();
            ExpectScene(renderer_->RenderToImage({96, 64}), true);
            if (use_skia_) {
                if (skia_paints_ != 1) {
                    throw std::runtime_error("The first Android readback did not paint the Skia HUD");
                }
                __android_log_print(ANDROID_LOG_INFO, kLogTag, "NXR_GPU_SKIA_ACTIVE");
            }
        } else {
            renderer_->AttachSurface(surface);
        }
        ++attachment_;
        first_present_ = true;
        Draw(window);
        if (ReadIntentFlag(activity, "samba")) {
            /*
             * Recreate the asset for each window generation. Sample the same skeletal poses
             * through the selected mobile device after a real ANativeWindow submission.
             */
            Benchmark::SambaPlayback samba(StageAsset(activity, "Michelle.glb"));
            samba.VerifyPoses(*renderer_);
            const auto status = samba.Present(*renderer_, 45);
            __android_log_print(ANDROID_LOG_INFO, kLogTag,
                "NXR_SAMBA_POSES_PASSED generation=%u presented=%d", attachment_, int(status));
        }
    }

    /**
     * @brief Resize the drawable and render the View tree during framework redraws.
     * @param window Live window passed by the framework.
     */
    void Draw(ANativeWindow* window) {
        if (!renderer_) {
            return;
        }
        const XOS::Nerion::PixelSize extent{ANativeWindow_getWidth(window), ANativeWindow_getHeight(window)};
        if (extent.width_ <= 0 || extent.height_ <= 0) {
            return;
        }
        renderer_->Resize(extent);
        // A same-size replacement can present the existing View images without a paint.
        const bool retained = first_present_ && attachment_ > 1 && extent == last_presented_;
        const auto paints   = skia_paints_;
        if ((retained ? renderer_->Compose() : renderer_->Render()) == XOS::Nerion::FrameStatus::RENDERED) {
            if (retained && paints != skia_paints_) {
                throw std::runtime_error("The first retained Android frame repainted the Skia HUD");
            }
            first_present_ = false;
            last_presented_ = extent;
            const auto driver = renderer_->GetDriverName();
            __android_log_print(ANDROID_LOG_INFO, kLogTag,
                "NXR_WINDOW_PRESENTED backend=%s generation=%u extent=%dx%d source=%s driver=%.*s",
                backend_ == XOS::Nerion::Backend::GLES ? "gles" : "vulkan", attachment_, extent.width_,
                extent.height_, retained ? "retained" : "repainted", static_cast<int>(driver.size()),
                driver.data());
        }
    }

    /**
     * @brief Release presentation state synchronously while the host still owns the window.
     */
    void Detach() {
        if (renderer_) {
            renderer_->DetachSurface();
            if (renderer_->Compose() != XOS::Nerion::FrameStatus::SKIPPED) {
                throw std::runtime_error("Detached ANativeWindow accepted a presentation");
            }
            if (last_presented_.width_ > 0 && last_presented_.height_ > 0) {
                ExpectScene(renderer_->ComposeToImage(last_presented_), false);
                __android_log_print(
                    ANDROID_LOG_INFO, kLogTag, "NXR_DETACHED_VIEWS_RETAINED generation=%u", attachment_);
            }
            __android_log_print(ANDROID_LOG_INFO, kLogTag, "NXR_WINDOW_DETACHED generation=%u", attachment_);
        }
    }

    /**
     * @brief Requested backend, independent of the device's automatic selection.
     */
    XOS::Nerion::Backend backend_;

    /**
     * @brief Selected HUD painter and the number of native Skia recordings in this Activity.
     */
    bool     use_skia_;
    unsigned skia_paints_{};

    /**
     * @brief Scene, camera and canvas borrowed by the View tree for the life of the device.
     */
    XOS::Nerion::Scene             scene_;
    XOS::Nerion::PerspectiveCamera camera_{49, 0.1f, 20};
    XOS::Nerion::Canvas2D          hud_;

    /**
     * @brief Retained across detach and destroyed before the borrowed scene and canvas.
     */
    std::unique_ptr<XOS::Nerion::Isolated> renderer_;

    /**
     * @brief Number of native windows attached during this Activity's lifetime.
     */
    unsigned attachment_{};

    /**
     * @brief Last completed layout and whether the newest window still needs its first frame.
     */
    XOS::Nerion::PixelSize last_presented_{};
    bool first_present_{true};
};

/**
 * @brief Run a NativeActivity callback without allowing C++ exceptions into the framework.
 * @param activity Owner of the sample state and its callback table.
 * @param call Operation to execute on the Activity's main thread.
 */
template<class Operation>
void Invoke(ANativeActivity* activity, Operation&& call) noexcept {
    try {
        call(*static_cast<SmokeHost*>(activity->instance));
    } catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "NXR_WINDOW_FAILED %s", error.what());
        ANativeActivity_finish(activity);
    }
}

}  // namespace

/**
 * @brief Initialize a native-only Android test Activity and install window callbacks.
 * @param activity Framework object available until onDestroy.
 * @param savedState Saved state bytes, unused by the fixed scene.
 * @param savedStateSize Length of the unused state payload.
 */
extern "C" __attribute__((visibility("default"))) void
ANativeActivity_onCreate(
    ANativeActivity* activity, [[maybe_unused]] void* savedState,
    [[maybe_unused]] std::size_t savedStateSize) {
    try {
        ANativeActivity_setWindowFormat(activity, WINDOW_FORMAT_RGBA_8888);
        CheckAsciiAsset(*activity);
        const auto backend = ReadIntentFlag(*activity, "vulkan") ? XOS::Nerion::Backend::VULKAN
                                                                : XOS::Nerion::Backend::GLES;
        auto host = std::make_unique<SmokeHost>(backend, ReadIntentFlag(*activity, "skia"));
        activity->callbacks->onNativeWindowCreated = [](ANativeActivity* owner, ANativeWindow* window) {
            Invoke(owner, [&](SmokeHost& host) { host.Attach(window, *owner); });
        };
        activity->callbacks->onNativeWindowResized = [](ANativeActivity* owner, ANativeWindow* window) {
            Invoke(owner, [&](SmokeHost& host) { host.Draw(window); });
        };
        activity->callbacks->onNativeWindowRedrawNeeded = activity->callbacks->onNativeWindowResized;
        activity->callbacks->onNativeWindowDestroyed = [](ANativeActivity* owner, ANativeWindow*) {
            Invoke(owner, [](SmokeHost& host) { host.Detach(); });
        };
        activity->callbacks->onDestroy = [](ANativeActivity* owner) {
            const std::unique_ptr<SmokeHost> released{static_cast<SmokeHost*>(owner->instance)};
            owner->instance = nullptr;
        };
        activity->instance = host.release();
    } catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "NXR_WINDOW_FAILED %s", error.what());
        ANativeActivity_finish(activity);
    }
}
