/**
 * @file position.cc
 * @brief Calls the Android LocationManager through an app-installed Java bridge.
 */

#include "../backend.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

#include <jni.h>

namespace XOS::Location::Detail {
namespace {

/**
 * @brief Protects the process-wide Java VM and bridge class registration.
 */
std::mutex bridge_mutex;
JavaVM*    bridge_vm    = nullptr;
jclass     bridge_class = nullptr;

/**
 * @brief Attaches a worker to the JVM while owning its bounded JNI local frame.
 */
class Environment {
public:

    /**
     * @brief Borrow an existing JNI environment or attach this native worker.
     */
    Environment() {
        {
            const std::lock_guard lock(bridge_mutex);
            vm_ = bridge_vm;
        }
        if (!vm_) {
            return;
        }
        if (vm_->GetEnv(reinterpret_cast<void**>(&env_), JNI_VERSION_1_6) == JNI_EDETACHED) {
            attached_ = vm_->AttachCurrentThread(&env_, nullptr) == JNI_OK;
        }
        if (env_) {
            frame_ = env_->PushLocalFrame(16) == JNI_OK;
            if (!frame_ && env_->ExceptionCheck()) {
                env_->ExceptionClear();
            }
        }
    }

    /**
     * @brief Release owned local references and detach only threads attached here.
     */
    ~Environment() {
        if (frame_) {
            env_->PopLocalFrame(nullptr);
        }
        if (attached_) {
            vm_->DetachCurrentThread();
        }
    }

    /**
     * @brief Access the JNI environment while its local frame is active.
     * @return JNI environment, or null if the bridge is unavailable.
     */
    [[nodiscard]] JNIEnv* Get() const noexcept {
        return frame_ ? env_ : nullptr;
    }

private:

    /**
     * @brief VM, thread-local environment, and cleanup obligations held by this scope.
     */
    JavaVM* vm_       = nullptr;
    JNIEnv* env_      = nullptr;
    bool    attached_ = false;
    bool    frame_    = false;
};

/**
 * @brief Reference the current installed bridge from the caller's local JNI frame.
 * @param env Attached thread environment with a live frame.
 * @return Local reference or null if installation has not completed.
 */
jclass GetBridge(JNIEnv* env) {
    const std::lock_guard lock(bridge_mutex);
    return static_cast<jclass>(env->NewLocalRef(bridge_class));
}

/**
 * @brief Convert an unexpected Java exception into a native failure.
 * @param env Attached thread environment.
 * @return True if a pending exception was cleared.
 */
bool ClearException(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

/**
 * @brief Convert the Java bridge's fixed numeric payload into a position.
 * @param values Latitude, longitude, epoch milliseconds, optional measurements, and source.
 * @return Converted fix or invalid data.
 */
PositionResult ReadFix(const std::array<jdouble, 9>& values) {
    if (!std::isfinite(values[2]) || values[2] <= 0 || values[2] >= 9.0e12) {
        return PositionResult::Failure(Error::INVALID_DATA);
    }
    Position fix;
    fix.latitude_  = values[0];
    fix.longitude_ = values[1];
    fix.timestamp_ = std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(
            std::chrono::milliseconds(static_cast<long long>(values[2]))));

    if (std::isfinite(values[3])) {
        fix.altitude_meters_ = values[3];
    }
    if (std::isfinite(values[4]) && values[4] >= 0) {
        fix.horizontal_accuracy_meters_ = values[4];
    }
    if (std::isfinite(values[5]) && values[5] >= 0) {
        fix.vertical_accuracy_meters_ = values[5];
    }
    if (std::isfinite(values[6]) && values[6] >= 0) {
        fix.speed_meters_per_second_ = values[6];
    }
    if (values[7] >= 0 && values[7] < 360) {
        fix.course_degrees_ = values[7];
    }
    if (values[8] == 1) {
        fix.source_ = PositionSource::SATELLITE;
    } else if (values[8] == 2) {
        fix.source_ = PositionSource::NETWORK;
    }
    return PositionResult::Success(fix);
}

}  // namespace

/**
 * @brief Retain the application's bridge class using its class loader.
 * @param env JNI environment for the Java installer.
 * @param bridge Java bridge class from the app.
 * @return Whether installation succeeded.
 */
extern "C" JNIEXPORT jboolean JNICALL
Java_org_xos_location_LocationBridge_NativeInstall(JNIEnv* env, jclass bridge) {
    JavaVM* vm = nullptr;
    if (env->GetJavaVM(&vm) != JNI_OK) {
        return JNI_FALSE;
    }
    const auto reference = static_cast<jclass>(env->NewGlobalRef(bridge));
    if (!reference) {
        return JNI_FALSE;
    }
    const std::lock_guard lock(bridge_mutex);
    env->DeleteGlobalRef(bridge_class);
    bridge_vm    = vm;
    bridge_class = reference;
    return JNI_TRUE;
}

/**
 * @brief Start an Android request, then wait in cancellable slices for a Java location event.
 * @param options Cache age and accuracy preferences.
 * @param deadline End of the total request budget.
 * @param stop Shared cancellation handle.
 * @return Fix or a platform failure.
 */
PositionResult
GetSystemPosition(const RequestOptions& options, Deadline deadline, const Cancellation& stop) {
    const Environment scope;
    auto*             env = scope.Get();
    if (!env) {
        return PositionResult::Failure(Error::PROVIDER_UNAVAILABLE);
    }
    const auto bridge = GetBridge(env);
    if (ClearException(env) || !bridge) {
        return PositionResult::Failure(Error::PROVIDER_UNAVAILABLE);
    }
    // Resolve the listener's cleanup methods before starting native subscriptions.
    const auto getClass = env->GetStaticMethodID(bridge, "RequestClass", "()Ljava/lang/Class;");
    if (ClearException(env) || !getClass) {
        return PositionResult::Failure(Error::PLATFORM_ERROR);
    }
    const auto requestClass = static_cast<jclass>(env->CallStaticObjectMethod(bridge, getClass));
    if (ClearException(env) || !requestClass) {
        return PositionResult::Failure(Error::PLATFORM_ERROR);
    }
    const auto start =
        env->GetStaticMethodID(bridge, "Start", "(JZ)Lorg/xos/location/LocationBridge$Request;");
    if (ClearException(env) || !start) {
        return PositionResult::Failure(Error::PLATFORM_ERROR);
    }
    const auto close = env->GetMethodID(requestClass, "Close", "()V");
    if (ClearException(env) || !close) {
        return PositionResult::Failure(Error::PLATFORM_ERROR);
    }
    const auto await = env->GetMethodID(requestClass, "Await", "(J)[D");
    if (ClearException(env) || !await) {
        return PositionResult::Failure(Error::PLATFORM_ERROR);
    }
    const auto getError = env->GetMethodID(requestClass, "ErrorCode", "()I");
    if (ClearException(env) || !getError) {
        return PositionResult::Failure(Error::PLATFORM_ERROR);
    }

    const auto release = [env, close](jobject request) {
        env->CallVoidMethod(request, close);
        ClearException(env);
    };
    // Android compares elapsed-realtime timestamps. Include time since submission without
    // mixing the Java elapsed-realtime epoch with the C++ steady clock's epoch.
    const auto wait = Remaining(deadline);
    if (stop.IsCancelled() || wait.count() == 0) {
        return PositionResult::Failure(stop.IsCancelled() ? Error::CANCELLED : Error::TIMED_OUT);
    }
    const auto maximumAgeAtSetup =
        options.maximum_age_ + options.timeout_ - std::min(wait, options.timeout_);
    const std::unique_ptr<_jobject, decltype(release)> request(
        env->CallStaticObjectMethod(
            bridge,
            start,
            static_cast<jlong>(maximumAgeAtSetup.count()),
            static_cast<jboolean>(options.high_accuracy_)),
        release);
    if (ClearException(env) || !request) {
        return PositionResult::Failure(Error::PLATFORM_ERROR);
    }

    while (!stop.IsCancelled()) {
        const auto wait = std::min(Remaining(deadline), std::chrono::milliseconds(25));
        if (wait.count() == 0) {
            break;
        }
        const auto data = static_cast<jdoubleArray>(
            env->CallObjectMethod(request.get(), await, static_cast<jlong>(wait.count())));
        if (ClearException(env)) {
            return PositionResult::Failure(Error::PLATFORM_ERROR);
        }
        if (data) {
            std::array<jdouble, 9> values{};
            if (env->GetArrayLength(data) != static_cast<jsize>(values.size())) {
                return PositionResult::Failure(Error::INVALID_DATA);
            }
            env->GetDoubleArrayRegion(data, 0, static_cast<jsize>(values.size()), values.data());
            return ClearException(env) ? PositionResult::Failure(Error::PLATFORM_ERROR)
                                       : ReadFix(values);
        }
        const auto failure = env->CallIntMethod(request.get(), getError);
        if (ClearException(env)) {
            return PositionResult::Failure(Error::PLATFORM_ERROR);
        }
        switch (failure) {
        case 1:  return PositionResult::Failure(Error::PERMISSION_DENIED);
        case 2:  return PositionResult::Failure(Error::SERVICE_DISABLED);
        case 3:  return PositionResult::Failure(Error::PROVIDER_UNAVAILABLE);
        default: break;
        }
    }
    return PositionResult::Failure(stop.IsCancelled() ? Error::CANCELLED : Error::TIMED_OUT);
}

/**
 * @brief Read Android's system switch and foreground permission flags.
 * @param status Output status populated only when the app installed the bridge.
 */
void QuerySystemStatus(LocationStatus& status) {
    const Environment scope;
    auto*             env = scope.Get();
    if (!env) {
        return;
    }
    const auto bridge = GetBridge(env);
    if (ClearException(env) || !bridge) {
        return;
    }
    const auto query = [env, bridge](const char* name) {
        const auto method = env->GetStaticMethodID(bridge, name, "()I");
        if (ClearException(env) || !method) {
            return 0;
        }
        const auto value = env->CallStaticIntMethod(bridge, method);
        return ClearException(env) ? 0 : value;
    };
    switch (query("ServiceStatus")) {
    case 1:  status.services_ = LocationServiceStatus::DISABLED; break;
    case 2:  status.services_ = LocationServiceStatus::ENABLED; break;
    default: break;
    }
    switch (query("PermissionStatus")) {
    case 1:  status.permission_ = LocationPermissionStatus::DENIED; break;
    case 2:  status.permission_ = LocationPermissionStatus::GRANTED; break;
    default: break;
    }
}

}  // namespace XOS::Location::Detail
