/**
 * @file harmony.cc
 * @brief HarmonyOS AVScreenCapture, Camera Kit, and OHAudio input backend.
 */

#include "../async-stream.h"
#include "../pixels.h"

#include <multimedia/image_framework/image/image_native.h>
#include <multimedia/image_framework/image/image_receiver_native.h>
#include <multimedia/player_framework/native_avbuffer.h>
#include <multimedia/player_framework/native_avscreen_capture.h>
#include <native_buffer/native_buffer.h>
#include <ohaudio/native_audiocapturer.h>
#include <ohaudio/native_audiostreambuilder.h>
#include <ohcamera/camera.h>
#include <ohcamera/camera_input.h>
#include <ohcamera/camera_manager.h>
#include <ohcamera/capture_session.h>
#include <ohcamera/preview_output.h>
#include <window_manager/oh_display_manager.h>

#include <charconv>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace XOS::Capture::Detail {
namespace {

using OpenResult = Result<std::unique_ptr<Stream>>;

Error ScreenError(int32_t code, const char* operation) {
    ErrorCode kind = ErrorCode::UNAVAILABLE;
    if (code == AV_SCREEN_CAPTURE_ERR_UNSUPPORT) {
        kind = ErrorCode::UNSUPPORTED;
    } else if (code == AV_SCREEN_CAPTURE_ERR_TIMEOUT) {
        kind = ErrorCode::TIMEOUT;
    } else if (code == AV_SCREEN_CAPTURE_ERR_IO) {
        kind = ErrorCode::IO_ERROR;
    }
    return {kind, std::string(operation) + " (HarmonyOS error " + std::to_string(code) + ")"};
}

void PushPixels(SampleQueue& queue, OH_NativeBuffer* buffer) {
    OH_NativeBuffer_Config config{};
    OH_NativeBuffer_GetConfig(buffer, &config);
    const int width = config.width;
    const int height = config.height;
    if (!ValidDimensions(width, height)) {
        return;
    }
    std::array<const std::uint8_t*, 4> input{};
    std::array<int, 4> stride{};
    PixelFormat format;
    switch (config.format) {
        case NATIVEBUFFER_PIXEL_FMT_RGBA_8888:
        case NATIVEBUFFER_PIXEL_FMT_RGBX_8888:
            format = PixelFormat::RGBA;
            break;
        case NATIVEBUFFER_PIXEL_FMT_BGRA_8888:
        case NATIVEBUFFER_PIXEL_FMT_BGRX_8888:
            format = PixelFormat::BGRA;
            break;
        case NATIVEBUFFER_PIXEL_FMT_YCBCR_420_SP:
            format = PixelFormat::NV12;
            break;
        case NATIVEBUFFER_PIXEL_FMT_YCRCB_420_SP:
            format = PixelFormat::NV21;
            break;
        default:
            queue.Fail({ErrorCode::UNSUPPORTED, "Unsupported HarmonyOS capture pixel format"});
            return;
    }
    VideoFrame frame{width, height, Clock::now(), std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
    void* address = nullptr;
    if (format == PixelFormat::NV12 || format == PixelFormat::NV21) {
        OH_NativeBuffer_Planes planes{};
        if (OH_NativeBuffer_MapPlanes(buffer, &address, &planes) != 0) {
            return;
        }
        if (!address || planes.planeCount < 2 || planes.planes[0].rowStride < static_cast<unsigned int>(width) ||
            planes.planes[1].rowStride < static_cast<unsigned int>((width + 1) & ~1)) {
            OH_NativeBuffer_Unmap(buffer);
            return;
        }
        const auto* base = static_cast<const std::uint8_t*>(address);
        input[0] = base + planes.planes[0].offset;
        input[1] = base + planes.planes[1].offset;
        stride[0] = static_cast<int>(planes.planes[0].rowStride);
        stride[1] = static_cast<int>(planes.planes[1].rowStride);
    } else {
        if (config.stride < width * 4 || OH_NativeBuffer_Map(buffer, &address) != 0) {
            return;
        }
        input[0] = static_cast<const std::uint8_t*>(address);
        stride[0] = config.stride;
    }
    const bool copied = address && ConvertPixels(frame, format, input, stride);
    OH_NativeBuffer_Unmap(buffer);
    if (copied) {
        queue.Push(std::move(frame));
    }
}

OpenResult OpenScreen(const Options& options, const OpenControl& control) {
    int32_t window = 0;
    if (options.source_ == Source::WINDOW) {
        const auto end = options.id_.data() + options.id_.size();
        const auto parsed = std::from_chars(options.id_.data(), end, window);
        if (parsed.ec != std::errc{} || parsed.ptr != end || window <= 0) {
            return OpenResult::Failure({ErrorCode::INVALID_ARGUMENT, "Expected a HarmonyOS window ID"});
        }
    } else if (!options.id_.empty()) {
        return OpenResult::Failure({ErrorCode::INVALID_ARGUMENT, "Use an empty ID to capture the HarmonyOS primary display"});
    }
    int32_t width = 0;
    int32_t height = 0;
    if (OH_NativeDisplayManager_GetDefaultDisplayWidth(&width) != DISPLAY_MANAGER_OK ||
        OH_NativeDisplayManager_GetDefaultDisplayHeight(&height) != DISPLAY_MANAGER_OK || !ValidDimensions(width, height)) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "The HarmonyOS display is unavailable"});
    }
    auto queue = std::make_shared<SampleQueue>();
    auto* capture = OH_AVScreenCapture_Create();
    if (!capture) {
        return OpenResult::Failure({ErrorCode::UNSUPPORTED, "This HarmonyOS device does not expose AVScreenCapture"});
    }
    auto close = [capture] { OH_AVScreenCapture_Release(capture); };
    const auto guard = [close](void*) { close(); };
    std::unique_ptr<void, decltype(guard)> pending(capture, guard);
    OH_AVScreenCaptureConfig config{};
    config.dataType = OH_ORIGINAL_STREAM;
    config.captureMode = options.source_ == Source::WINDOW ? OH_CAPTURE_SPECIFIED_WINDOW : OH_CAPTURE_HOME_SCREEN;
    config.videoInfo.videoCapInfo.videoFrameWidth = width;
    config.videoInfo.videoCapInfo.videoFrameHeight = height;
    config.videoInfo.videoCapInfo.videoSource = OH_VIDEO_SOURCE_SURFACE_RGBA;
    if (options.source_ == Source::WINDOW) {
        config.videoInfo.videoCapInfo.missionIDs = &window;
        config.videoInfo.videoCapInfo.missionIDsLen = 1;
    }
    if (const auto status = OH_AVScreenCapture_Init(capture, config); status != AV_SCREEN_CAPTURE_ERR_OK) {
        return OpenResult::Failure(ScreenError(status, "Could not configure screen capture"));
    }
    if (OH_AVScreenCapture_SetMicrophoneEnabled(capture, false) != AV_SCREEN_CAPTURE_ERR_OK ||
        OH_AVScreenCapture_SetDataCallback(capture,
            [](OH_AVScreenCapture*, OH_AVBuffer* media, OH_AVScreenCaptureBufferType type, int64_t, void* context) {
                if (media && type == OH_SCREEN_CAPTURE_BUFFERTYPE_VIDEO) {
                    if (auto* buffer = OH_AVBuffer_GetNativeBuffer(media)) {
                        PushPixels(*static_cast<SampleQueue*>(context), buffer);
                        OH_NativeBuffer_Unreference(buffer);
                    }
                }
            }, queue.get()) != AV_SCREEN_CAPTURE_ERR_OK ||
        OH_AVScreenCapture_SetStateCallback(capture,
            [](OH_AVScreenCapture*, OH_AVScreenCaptureStateCode state, void* context) {
                auto& samples = *static_cast<SampleQueue*>(context);
                if (state == OH_SCREEN_CAPTURE_STATE_CANCELED) {
                    samples.Fail({ErrorCode::PERMISSION_DENIED, "The user declined HarmonyOS screen capture"});
                } else if (state == OH_SCREEN_CAPTURE_STATE_STOPPED_BY_USER ||
                    state == OH_SCREEN_CAPTURE_STATE_INTERRUPTED_BY_OTHER || state == OH_SCREEN_CAPTURE_STATE_STOPPED_BY_CALL) {
                    samples.Fail({ErrorCode::UNAVAILABLE, "HarmonyOS screen capture ended"});
                }
            }, queue.get()) != AV_SCREEN_CAPTURE_ERR_OK ||
        OH_AVScreenCapture_SetErrorCallback(capture, [](OH_AVScreenCapture*, int32_t code, void* context) {
            static_cast<SampleQueue*>(context)->Fail(ScreenError(code, "Screen capture ended"));
        }, queue.get()) != AV_SCREEN_CAPTURE_ERR_OK) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "Could not configure HarmonyOS capture callbacks"});
    }
    if (const auto status = OH_AVScreenCapture_StartScreenCapture(capture); status != AV_SCREEN_CAPTURE_ERR_OK) {
        return OpenResult::Failure(ScreenError(status, "Could not start screen capture"));
    }
    auto stream = std::make_unique<AsyncStream>(queue, [capture, close] {
        OH_AVScreenCapture_StopScreenCapture(capture);
        close();
    });
    pending.release();
    // StartScreenCapture can return before the user has answered the system dialog.
    if (auto ready = queue->WaitReady(control); !ready) {
        return OpenResult::Failure(std::move(ready).GetError());
    }
    return OpenResult::Success(std::move(stream));
}

OpenResult OpenMicrophone(const Options& options) {
    if (!options.id_.empty()) {
        return OpenResult::Failure({ErrorCode::INVALID_ARGUMENT, "OHAudio uses the system microphone with an empty ID"});
    }
    constexpr int kSampleRate = 48000;
    auto queue = std::make_shared<SampleQueue>(32);
    OH_AudioStreamBuilder* rawBuilder = nullptr;
    if (OH_AudioStreamBuilder_Create(&rawBuilder, AUDIOSTREAM_TYPE_CAPTURER) != AUDIOSTREAM_SUCCESS) {
        return OpenResult::Failure({ErrorCode::UNSUPPORTED, "OHAudio input is unavailable"});
    }
    const std::unique_ptr<OH_AudioStreamBuilder, decltype(&OH_AudioStreamBuilder_Destroy)> builder(rawBuilder, OH_AudioStreamBuilder_Destroy);
    OH_AudioCapturer_Callbacks callbacks{};
    callbacks.OH_AudioCapturer_OnReadData = [](OH_AudioCapturer*, void* context, void* bytes, int32_t length) -> int32_t {
        const auto count = length / static_cast<int32_t>(sizeof(std::int16_t));
        if (!bytes || count < 1 || count > kSampleRate) {
            return 0;
        }
        auto& samples = *static_cast<SampleQueue*>(context);
        AudioBlock frame{kSampleRate, 1, Clock::now(), std::vector<float>(static_cast<std::size_t>(count))};
        const auto* pcm = static_cast<const std::uint8_t*>(bytes);
        for (int i = 0; i < count; ++i) {
            std::int16_t value;
            std::memcpy(&value, pcm + i * sizeof(value), sizeof(value));
            frame.samples_[i] = value / 32768.0f;
        }
        samples.Push(std::move(frame));
        return 0;
    };
    callbacks.OH_AudioCapturer_OnError = [](OH_AudioCapturer*, void* context, OH_AudioStream_Result error) -> int32_t {
        static_cast<SampleQueue*>(context)->Fail({ErrorCode::UNAVAILABLE, "OHAudio error " + std::to_string(error)});
        return 0;
    };
    OH_AudioCapturer* input = nullptr;
    if (OH_AudioStreamBuilder_SetSamplingRate(builder.get(), kSampleRate) != AUDIOSTREAM_SUCCESS ||
        OH_AudioStreamBuilder_SetChannelCount(builder.get(), 1) != AUDIOSTREAM_SUCCESS ||
        OH_AudioStreamBuilder_SetSampleFormat(builder.get(), AUDIOSTREAM_SAMPLE_S16LE) != AUDIOSTREAM_SUCCESS ||
        OH_AudioStreamBuilder_SetEncodingType(builder.get(), AUDIOSTREAM_ENCODING_TYPE_RAW) != AUDIOSTREAM_SUCCESS ||
        OH_AudioStreamBuilder_SetCapturerInfo(builder.get(), AUDIOSTREAM_SOURCE_TYPE_MIC) != AUDIOSTREAM_SUCCESS ||
        OH_AudioStreamBuilder_SetCapturerCallback(builder.get(), callbacks, queue.get()) != AUDIOSTREAM_SUCCESS ||
        OH_AudioStreamBuilder_GenerateCapturer(builder.get(), &input) != AUDIOSTREAM_SUCCESS || !input) {
        if (input) {
            OH_AudioCapturer_Release(input);
        }
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "Could not configure the OHAudio microphone"});
    }
    auto stream = std::make_unique<AsyncStream>(queue, [input] {
        OH_AudioCapturer_Stop(input);
        OH_AudioCapturer_Release(input);
    });
    if (OH_AudioCapturer_Start(input) != AUDIOSTREAM_SUCCESS) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "Could not start the OHAudio microphone"});
    }
    return OpenResult::Success(std::move(stream));
}

std::mutex receivers_mutex;
std::unordered_map<OH_ImageReceiverNative*, SampleQueue*> receivers;

void ReadCamera(OH_ImageReceiverNative* receiver) {
    const std::lock_guard lock(receivers_mutex);
    const auto owner = receivers.find(receiver);
    if (owner == receivers.end()) {
        return;
    }
    OH_ImageNative* image = nullptr;
    if (OH_ImageReceiverNative_ReadLatestImage(receiver, &image) != IMAGE_SUCCESS || !image) {
        return;
    }
    const std::unique_ptr<OH_ImageNative, decltype(&OH_ImageNative_Release)> owned(image, OH_ImageNative_Release);
    size_t count = 0;
    if (OH_ImageNative_GetComponentTypes(image, nullptr, &count) != IMAGE_SUCCESS || count < 1 || count > 8) {
        return;
    }
    std::array<uint32_t, 8> componentStorage{};
    uint32_t* components = componentStorage.data();
    if (OH_ImageNative_GetComponentTypes(image, &components, &count) != IMAGE_SUCCESS || !components) {
        return;
    }
    OH_NativeBuffer* buffer = nullptr;
    if (OH_ImageNative_GetByteBuffer(image, components[0], &buffer) == IMAGE_SUCCESS && buffer) {
        PushPixels(*owner->second, buffer);
    }
}

class CameraResources final {
public:
    ~CameraResources() {
        if (receiver_) {
            {
                const std::lock_guard lock(receivers_mutex);
                receivers.erase(receiver_);
            }
            OH_ImageReceiverNative_Off(receiver_);
        }
        if (session_) {
            OH_CaptureSession_Stop(session_);
            OH_CaptureSession_Release(session_);
        }
        if (output_) {
            OH_PreviewOutput_Release(output_);
        }
        if (input_) {
            OH_CameraInput_Close(input_);
            OH_CameraInput_Release(input_);
        }
        if (receiver_) {
            OH_ImageReceiverNative_Release(receiver_);
        }
        if (capability_) {
            OH_CameraManager_DeleteSupportedCameraOutputCapability(manager_, capability_);
        }
        if (devices_) {
            OH_CameraManager_DeleteSupportedCameras(manager_, devices_, device_count_);
        }
        if (manager_) {
            OH_Camera_DeleteCameraManager(manager_);
        }
    }

    Result<void> Start(const Options& options, SampleQueue& samples) {
        if (OH_Camera_GetCameraManager(&manager_) != CAMERA_OK ||
            OH_CameraManager_GetSupportedCameras(manager_, &devices_, &device_count_) != CAMERA_OK) {
            return Result<void>::Failure({ErrorCode::UNAVAILABLE, "Could not query HarmonyOS cameras"});
        }
        const Camera_Device* selected = nullptr;
        for (uint32_t i = 0; i < device_count_; ++i) {
            if (options.id_.empty() || (devices_[i].cameraId && options.id_ == devices_[i].cameraId)) {
                selected = &devices_[i];
                break;
            }
        }
        if (!selected) {
            return Result<void>::Failure({ErrorCode::UNAVAILABLE, "No matching HarmonyOS camera"});
        }
        if (OH_CameraManager_GetSupportedCameraOutputCapability(manager_, selected, &capability_) != CAMERA_OK) {
            return Result<void>::Failure({ErrorCode::UNAVAILABLE, "Could not query HarmonyOS camera formats"});
        }
        const Camera_Profile* profile = nullptr;
        int best = std::numeric_limits<int>::max();
        for (uint32_t i = 0; i < capability_->previewProfilesSize; ++i) {
            const auto* candidate = capability_->previewProfiles[i];
            if (candidate && candidate->format == CAMERA_FORMAT_YUV_420_SP &&
                candidate->size.width <= kMaxVideoDimension && candidate->size.height <= kMaxVideoDimension &&
                ValidDimensions(candidate->size.width, candidate->size.height)) {
                const int score = std::abs(static_cast<int>(candidate->size.width) - 1280) +
                    std::abs(static_cast<int>(candidate->size.height) - 720);
                if (score < best) {
                    best = score;
                    profile = candidate;
                }
            }
        }
        if (!profile) {
            return Result<void>::Failure({ErrorCode::UNSUPPORTED, "The camera does not expose a supported preview format"});
        }
        OH_ImageReceiverOptions* receiverOptions = nullptr;
        if (OH_ImageReceiverOptions_Create(&receiverOptions) != IMAGE_SUCCESS) {
            return Result<void>::Failure({ErrorCode::IO_ERROR, "Could not create HarmonyOS image receiver options"});
        }
        const std::unique_ptr<OH_ImageReceiverOptions, decltype(&OH_ImageReceiverOptions_Release)> owned(receiverOptions, OH_ImageReceiverOptions_Release);
        const Image_Size size{profile->size.width, profile->size.height};
        uint64_t surface = 0;
        if (OH_ImageReceiverOptions_SetSize(receiverOptions, size) != IMAGE_SUCCESS ||
            OH_ImageReceiverOptions_SetCapacity(receiverOptions, 4) != IMAGE_SUCCESS ||
            OH_ImageReceiverNative_Create(receiverOptions, &receiver_) != IMAGE_SUCCESS ||
            OH_ImageReceiverNative_GetReceivingSurfaceId(receiver_, &surface) != IMAGE_SUCCESS) {
            return Result<void>::Failure({ErrorCode::IO_ERROR, "Could not create the HarmonyOS preview surface"});
        }
        const auto surfaceId = std::to_string(surface);
        if (OH_CameraManager_CreateCameraInput(manager_, selected, &input_) != CAMERA_OK) {
            return Result<void>::Failure({ErrorCode::UNAVAILABLE, "Could not create the HarmonyOS camera input"});
        }
        if (const auto status = OH_CameraInput_Open(input_); status != CAMERA_OK) {
            return Result<void>::Failure({status == CAMERA_DEVICE_DISABLED ? ErrorCode::PERMISSION_DENIED : ErrorCode::UNAVAILABLE,
                "Could not open the HarmonyOS camera input"});
        }
        if (OH_CameraManager_CreatePreviewOutput(manager_, profile, surfaceId.c_str(), &output_) != CAMERA_OK ||
            OH_CameraManager_CreateCaptureSession(manager_, &session_) != CAMERA_OK ||
            OH_CaptureSession_BeginConfig(session_) != CAMERA_OK ||
            OH_CaptureSession_AddInput(session_, input_) != CAMERA_OK ||
            OH_CaptureSession_AddPreviewOutput(session_, output_) != CAMERA_OK ||
            OH_CaptureSession_CommitConfig(session_) != CAMERA_OK) {
            return Result<void>::Failure({ErrorCode::UNAVAILABLE, "Could not open the HarmonyOS camera session"});
        }
        {
            const std::lock_guard lock(receivers_mutex);
            receivers.emplace(receiver_, &samples);
        }
        if (OH_ImageReceiverNative_On(receiver_, ReadCamera) != IMAGE_SUCCESS || OH_CaptureSession_Start(session_) != CAMERA_OK) {
            return Result<void>::Failure({ErrorCode::UNAVAILABLE, "Could not start the HarmonyOS camera preview"});
        }
        return Result<void>::Success();
    }

private:
    Camera_Manager* manager_ = nullptr;
    Camera_Device* devices_ = nullptr;
    uint32_t device_count_ = 0;
    Camera_OutputCapability* capability_ = nullptr;
    Camera_Input* input_ = nullptr;
    Camera_PreviewOutput* output_ = nullptr;
    Camera_CaptureSession* session_ = nullptr;
    OH_ImageReceiverNative* receiver_ = nullptr;
};

}  // namespace

Result<std::unique_ptr<Stream>> OpenPlatform(const Options& options, const OpenControl& control) {
    if (options.source_ == Source::SCREEN || options.source_ == Source::WINDOW) {
        return OpenScreen(options, control);
    }
    if (options.source_ == Source::MICROPHONE) {
        return OpenMicrophone(options);
    }
    auto queue = std::make_shared<SampleQueue>();
    auto camera = std::make_shared<CameraResources>();
    auto started = camera->Start(options, *queue);
    if (!started) {
        return OpenResult::Failure(std::move(started).GetError());
    }
    return OpenResult::Success(std::make_unique<AsyncStream>(queue, [camera] {}));
}

}  // namespace XOS::Capture::Detail
