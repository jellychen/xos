/**
 * @file cameras.cc
 * @brief Enumerates and observes HarmonyOS cameras through optional CameraKit symbols.
 */

#include "observation.h"
#include "../../backend-internal.h"
#include "../../peripheral-native.h"
#include "../../../../../common/functional/scope-exit.h"

#if __has_include(<ohcamera/camera_manager.h>)
#include <ohcamera/camera_manager.h>
#define NXR_PLATFORM_HAS_HARMONY_CAMERA_HEADERS
#elif __has_include(<camera/camera_manager.h>)
#include <camera/camera_manager.h>
#define NXR_PLATFORM_HAS_HARMONY_CAMERA_HEADERS
#endif

#if defined(NXR_PLATFORM_HAS_HARMONY_CAMERA_HEADERS)
#include <mutex>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Holds the process-lifetime optional CameraKit function table.
 */
struct CameraApi {
    void* library_ = dlopen("libohcamera.so", RTLD_LOCAL | RTLD_NOW);
    decltype(&OH_Camera_GetCameraManager) manager_ =
        HarmonySymbol<decltype(manager_)>(library_, "OH_Camera_GetCameraManager");
    decltype(&OH_Camera_DeleteCameraManager) delete_ =
        HarmonySymbol<decltype(delete_)>(library_, "OH_Camera_DeleteCameraManager");
    decltype(&OH_CameraManager_GetSupportedCameras) list_ =
        HarmonySymbol<decltype(list_)>(library_, "OH_CameraManager_GetSupportedCameras");
    decltype(&OH_CameraManager_DeleteSupportedCameras) free_ =
        HarmonySymbol<decltype(free_)>(library_, "OH_CameraManager_DeleteSupportedCameras");
    decltype(&OH_CameraManager_RegisterCallback) add_ =
        HarmonySymbol<decltype(add_)>(library_, "OH_CameraManager_RegisterCallback");
    decltype(&OH_CameraManager_UnregisterCallback) remove_ =
        HarmonySymbol<decltype(remove_)>(library_, "OH_CameraManager_UnregisterCallback");
};

/**
 * @brief Resolves CameraKit once, retaining its code for native callback teardown.
 * @return Immutable function table.
 */
const CameraApi& Api() {
    static const CameraApi api;
    return api;
}

/**
 * @brief Wakes camera subscribers without retaining native callback arguments.
 */
void CamerasChanged(Camera_Manager*, Camera_StatusInfo*) {
    PublishStatusSignal(StatusTopic::CAMERAS);
}

/**
 * @brief Owns the manager and callback record shared by camera subscriptions.
 */
class CameraObservation {
public:

    Camera_Manager*         manager_ = nullptr;
    CameraManager_Callbacks callback_{.onCameraStatus = CamerasChanged};
    bool                    registered_ = false;

    /**
     * @brief Retires the native callback before releasing its manager.
     */
    ~CameraObservation() {
        if (manager_) {
            if (registered_) {
                Api().remove_(manager_, &callback_);
            }
            Api().delete_(manager_);
        }
    }
};

}  // namespace

/** @brief Checks whether supported camera enumeration is present at runtime. */
bool HasHarmonyCameraReader() {
    const auto& api = Api();
    return api.manager_ && api.delete_ && api.list_ && api.free_;
}

/**
 * @brief Reads cameras visible to the application without opening a capture session.
 * @return Camera inventory or a CameraKit failure.
 */
Result<CameraStatus> ReadNativeCameras() {
    const auto& api = Api();
    if (!HasHarmonyCameraReader()) {
        return Unsupported();
    }
    Camera_Manager*              manager = nullptr;
    const auto                   status  = api.manager_(&manager);
    const XOS::Common::ScopeExit closeManager([&]() noexcept {
        if (manager) {
            api.delete_(manager);
        }
    });
    if (status != CAMERA_OK || !manager) {
        return Unavailable("Could not obtain the HarmonyOS camera manager");
    }
    Camera_Device*               cameras = nullptr;
    std::uint32_t                count   = 0;
    const XOS::Common::ScopeExit release([&]() noexcept {
        if (cameras) {
            api.free_(manager, cameras, count);
        }
    });
    if (const auto result = api.list_(manager, &cameras, &count);
        result != CAMERA_OK || (count && !cameras)) {
        return Unavailable("Could not enumerate HarmonyOS cameras");
    }
    CameraStatus snapshot;
    for (std::uint32_t index = 0; index < count; ++index) {
        if (const auto* id = cameras[index].cameraId; id && *id) {
            snapshot.device_ids_.emplace_back(id);
        }
    }
    return snapshot;
}

/**
 * @brief Shares a single CameraKit register callback among portable subscriptions.
 * @param signal Worker notification callback.
 * @return Native observation or an empty registration for sampled fallback.
 */
NativeObservation ObserveHarmonyCameras(SignalStatus signal) {
    const auto& api = Api();
    if (!HasHarmonyCameraReader() || !api.add_ || !api.remove_) {
        return {};
    }
    static std::mutex                       mutex;
    static std::weak_ptr<CameraObservation> active;
    std::lock_guard                         lock(mutex);
    auto                                    native = active.lock();
    if (!native) {
        native = std::make_shared<CameraObservation>();
        if (api.manager_(&native->manager_) != CAMERA_OK || !native->manager_ ||
            api.add_(native->manager_, &native->callback_) != CAMERA_OK) {
            return {};
        }
        native->registered_ = true;
        active              = native;
    }
    return {
        ObservationSource::NATIVE_AND_SAMPLED,
        std::make_shared<std::pair<std::shared_ptr<CameraObservation>, std::shared_ptr<void>>>(
            std::move(native), ListenForStatusSignals(StatusTopic::CAMERAS, std::move(signal)))};
}

}  // namespace XOS::Platform::Internal

#else

namespace XOS::Platform::Internal {

/** @brief Reports that this SDK has no CameraKit inventory declarations. */
bool HasHarmonyCameraReader() {
    return false;
}

/** @brief Returns the unsupported camera inventory result for older SDKs. */
Result<CameraStatus> ReadNativeCameras() {
    return Unsupported();
}

/** @brief Returns an empty camera notification registration for older SDKs. */
NativeObservation ObserveHarmonyCameras(SignalStatus) {
    return {};
}

}  // namespace XOS::Platform::Internal

#endif
