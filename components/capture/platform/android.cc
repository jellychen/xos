/**
 * @file android.cc
 * @brief Connect the C++ stream API to the Android MediaProjection, Camera2 and AudioRecord host.
 */

#include "../async-stream.h"
#include "../pixels.h"

#include <jni.h>

#include <atomic>
#include <cstring>
#include <unordered_map>

namespace XOS::Capture::Detail {
namespace {

using OpenResult = Result<std::unique_ptr<Stream>>;
std::mutex bridge_mutex;
JavaVM* bridge_vm = nullptr;
jobject bridge_object = nullptr;
jmethodID start_method = nullptr;
jmethodID stop_method = nullptr;
std::atomic<std::uint64_t> next_token{1};
std::mutex streams_mutex;
std::unordered_map<jlong, std::weak_ptr<SampleQueue>> streams;

class Environment final {
public:
    explicit Environment(JavaVM* vm) : vm_(vm) {
        void* existing = nullptr;
        const auto status = vm_->GetEnv(&existing, JNI_VERSION_1_6);
        if (status == JNI_OK) {
            env_ = static_cast<JNIEnv*>(existing);
        } else if (status == JNI_EDETACHED) {
#if defined(__ANDROID__)
            attached_ = vm_->AttachCurrentThread(&env_, nullptr) == JNI_OK;
#else
            attached_ = vm_->AttachCurrentThread(reinterpret_cast<void**>(&env_), nullptr) == JNI_OK;
#endif
        }
    }

    ~Environment() {
        if (attached_) {
            vm_->DetachCurrentThread();
        }
    }

    JNIEnv* Get() const { return env_; }

private:
    JavaVM* vm_;
    JNIEnv* env_ = nullptr;
    bool attached_ = false;
};

std::shared_ptr<SampleQueue> Lookup(jlong token) {
    const std::lock_guard lock(streams_mutex);
    const auto found = streams.find(token);
    return found == streams.end() ? nullptr : found->second.lock();
}

void Remove(jlong token) {
    const std::lock_guard lock(streams_mutex);
    streams.erase(token);
}

Error Status(jint code) {
    switch (code) {
        case 1: return {ErrorCode::UNSUPPORTED, "This Android version or device does not provide the capture source"};
        case 2: return {ErrorCode::INVALID_ARGUMENT, "The Android capture source ID or projection type is invalid"};
        case 3: return {ErrorCode::PERMISSION_DENIED, "The Android host must grant the requested camera, microphone or MediaProjection access"};
        case 4: return {ErrorCode::UNAVAILABLE, "The Android capture source ended or is unavailable"};
        default: return {ErrorCode::IO_ERROR, "Android capture failed"};
    }
}

const std::uint8_t* Plane(JNIEnv* env, jobject buffer, int stride, int width, int height, int step) {
    const jlong row = static_cast<jlong>(width - 1) * step + 1;
    if (!buffer || width <= 0 || height <= 0 || step <= 0 || stride < row ||
        env->GetDirectBufferCapacity(buffer) < static_cast<jlong>(height - 1) * stride + row) {
        return nullptr;
    }
    return static_cast<const std::uint8_t*>(env->GetDirectBufferAddress(buffer));
}

}  // namespace

Result<std::unique_ptr<Stream>> OpenPlatform(const Options& options, const OpenControl& control) {
    JavaVM* vm = nullptr;
    jobject object = nullptr;
    jmethodID start = nullptr;
    jmethodID stop = nullptr;
    {
        const std::lock_guard lock(bridge_mutex);
        vm = bridge_vm;
        object = bridge_object;
        start = start_method;
        stop = stop_method;
    }
    if (!vm || !object) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "Install the Android CaptureBridge in the host first"});
    }
    Environment environment(vm);
    auto* env = environment.Get();
    if (!env) {
        return OpenResult::Failure({ErrorCode::IO_ERROR, "Could not attach the capture thread to Android"});
    }
    const auto token = static_cast<jlong>(next_token.fetch_add(1));
    auto queue = std::make_shared<SampleQueue>(options.source_ == Source::MICROPHONE ? 32 : 1);
    auto handle = std::make_unique<AsyncStream>(queue, [vm, object, stop, token] {
        Remove(token);
        Environment environment(vm);
        if (auto* env = environment.Get()) {
            env->CallVoidMethod(object, stop, token);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
    });
    {
        const std::lock_guard lock(streams_mutex);
        streams.emplace(token, queue);
    }
    auto id = env->NewStringUTF(options.id_.c_str());
    if (!id) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        return OpenResult::Failure({ErrorCode::IO_ERROR, "Could not allocate the Android source ID"});
    }
    const auto status = env->CallIntMethod(object, start, static_cast<jint>(options.source_), id,
        static_cast<jint>(options.frames_per_second_), token);
    env->DeleteLocalRef(id);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return OpenResult::Failure(Status(5));
    }
    if (status != 0) {
        return OpenResult::Failure(Status(status));
    }
    // Camera2 and MediaProjection can fail after the Java method accepts startup.
    if (auto ready = queue->WaitReady(control); !ready) {
        return OpenResult::Failure(std::move(ready).GetError());
    }
    return OpenResult::Success(std::move(handle));
}

}  // namespace XOS::Capture::Detail

using namespace XOS::Capture;
using namespace XOS::Capture::Detail;

extern "C" JNIEXPORT jboolean JNICALL Java_org_nxr_capture_CaptureBridge_nativeInstall(
    JNIEnv* env, jclass, jobject object) {
    const std::lock_guard lock(bridge_mutex);
    if (bridge_object) {
        return env->IsSameObject(bridge_object, object);
    }
    auto type = env->GetObjectClass(object);
    const auto start = env->GetMethodID(type, "start", "(ILjava/lang/String;IJ)I");
    const auto stop = env->GetMethodID(type, "stop", "(J)V");
    env->DeleteLocalRef(type);
    JavaVM* vm = nullptr;
    if (!start || !stop || env->GetJavaVM(&vm) != JNI_OK) {
        return JNI_FALSE;
    }
    auto retained = env->NewGlobalRef(object);
    if (!retained) {
        return JNI_FALSE;
    }
    bridge_vm = vm;
    bridge_object = retained;
    start_method = start;
    stop_method = stop;
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL Java_org_nxr_capture_CaptureBridge_nativeFailure(
    JNIEnv*, jclass, jlong token, jint status) {
    if (auto queue = Lookup(token)) {
        queue->Fail(Status(status));
    }
}

extern "C" JNIEXPORT void JNICALL Java_org_nxr_capture_CaptureBridge_nativeRgba(
    JNIEnv* env, jclass, jlong token, jint width, jint height, jobject input, jint stride) {
    auto queue = Lookup(token);
    if (!queue || !ValidDimensions(width, height)) {
        return;
    }
    const auto* pixels = Plane(env, input, stride, width * 4, height, 1);
    if (!pixels) {
        return;
    }
    VideoFrame frame{width, height, Clock::now(), std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
    if (ConvertPixels(frame, PixelFormat::RGBA, {pixels}, {stride})) {
        queue->Push(std::move(frame));
    }
}

extern "C" JNIEXPORT void JNICALL Java_org_nxr_capture_CaptureBridge_nativeYuv(
    JNIEnv* env, jclass, jlong token, jint width, jint height, jobject luma, jint lumaStride,
    jobject blue, jint blueStride, jint blueStep, jobject red, jint redStride, jint redStep) {
    auto queue = Lookup(token);
    if (!queue || !ValidDimensions(width, height)) {
        return;
    }
    const int halfWidth = (width + 1) / 2;
    const int halfHeight = (height + 1) / 2;
    const auto* y = Plane(env, luma, lumaStride, width, height, 1);
    const auto* u = Plane(env, blue, blueStride, halfWidth, halfHeight, blueStep);
    const auto* v = Plane(env, red, redStride, halfWidth, halfHeight, redStep);
    if (!y || !u || !v) {
        return;
    }
    // Android can return U and V as overlapping views of one interleaved plane.
    const auto planeSize = static_cast<std::size_t>(halfWidth) * halfHeight;
    std::vector<std::uint8_t> packed(planeSize * 2);
    for (int row = 0; row < halfHeight; ++row) {
        for (int col = 0; col < halfWidth; ++col) {
            const auto index = static_cast<std::size_t>(row) * halfWidth + col;
            packed[index] = u[static_cast<std::size_t>(row) * blueStride + col * blueStep];
            packed[planeSize + index] = v[static_cast<std::size_t>(row) * redStride + col * redStep];
        }
    }
    const std::array<const std::uint8_t*, 4> planes = {y, packed.data(), packed.data() + planeSize};
    const std::array<int, 4> strides = {lumaStride, halfWidth, halfWidth};
    VideoFrame frame{width, height, Clock::now(), std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
    if (ConvertPixels(frame, PixelFormat::I420, planes, strides)) {
        queue->Push(std::move(frame));
    }
}

extern "C" JNIEXPORT void JNICALL Java_org_nxr_capture_CaptureBridge_nativeAudio(
    JNIEnv* env, jclass, jlong token, jint rate, jfloatArray input, jint count) {
    auto queue = Lookup(token);
    if (!queue || !input || rate <= 0 || count < 1 || count > rate || count > env->GetArrayLength(input)) {
        return;
    }
    AudioBlock frame{rate, 1, Clock::now(), std::vector<float>(static_cast<std::size_t>(count))};
    env->GetFloatArrayRegion(input, 0, count, frame.samples_.data());
    if (!env->ExceptionCheck()) {
        queue->Push(std::move(frame));
    }
}
