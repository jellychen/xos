/**
 * @file capture-probe.cc
 * @brief Exercise one explicitly selected source on a target OS during release verification.
 */

#include <components/capture/capture.h>

#include <charconv>
#include <cmath>
#include <cstdio>
#if !defined(XOS_CAPTURE_STUB)
#include <thread>
#endif

#if defined(XOS_CAPTURE_APPLE)
#include <CoreFoundation/CoreFoundation.h>
#endif
#if defined(NXR_CAPTURE_ANDROID_PROBE)
#include <android/log.h>
#include <jni.h>
#endif

namespace {

using namespace XOS::Capture;
using namespace std::chrono_literals;

int ShowError(const Error& error) {
    const char* category = "IO_ERROR";
    int exitStatus = 1;
    switch (error.code_) {
        case ErrorCode::UNSUPPORTED: category = "UNSUPPORTED"; exitStatus = 77; break;
        case ErrorCode::INVALID_ARGUMENT: category = "INVALID_ARGUMENT"; exitStatus = 2; break;
        case ErrorCode::PERMISSION_DENIED: category = "PERMISSION_DENIED"; exitStatus = 78; break;
        case ErrorCode::UNAVAILABLE: category = "UNAVAILABLE"; break;
        case ErrorCode::TIMEOUT: category = "TIMEOUT"; break;
        case ErrorCode::CANCELLED: category = "CANCELLED"; break;
        case ErrorCode::IO_ERROR: break;
    }
    std::fprintf(stderr, "%s %s\n", category, error.message_.c_str());
#if defined(NXR_CAPTURE_ANDROID_PROBE)
    __android_log_print(ANDROID_LOG_ERROR, "CaptureProbe", "%s %s", category, error.message_.c_str());
#endif
    return exitStatus;
}

int Verify(const Options& options) {
    auto opened = Open(options);
    if (!opened) {
        return ShowError(opened.GetError());
    }
    const int count = options.source_ == Source::CAMERA || options.source_ == Source::MICROPHONE ? 8 : 1;
    const auto deadline = Clock::now() + 5s;
    for (int i = 0; i < count; ++i) {
        auto sample = opened.GetValue()->Read(deadline);
        if (!sample) {
            return ShowError(sample.GetError());
        }
        if (options.source_ == Source::MICROPHONE) {
            const auto* audio = std::get_if<AudioBlock>(&sample.GetValue());
            if (!audio || audio->sample_rate_ <= 0 || audio->channels_ <= 0 || audio->samples_.empty() ||
                audio->samples_.size() % audio->channels_ != 0) {
                return ShowError({ErrorCode::IO_ERROR, "Invalid PCM block"});
            }
            for (float value : audio->samples_) {
                if (!std::isfinite(value) || value < -1.0f || value > 1.0f) {
                    return ShowError({ErrorCode::IO_ERROR, "PCM sample outside the documented range"});
                }
            }
            if (i == 0) {
                std::printf("PCM %d Hz, %d channels\n", audio->sample_rate_, audio->channels_);
            }
        } else {
            const auto* video = std::get_if<VideoFrame>(&sample.GetValue());
            if (!video || video->width_ <= 0 || video->height_ <= 0 ||
                video->bgra_.size() != static_cast<std::size_t>(video->width_) * video->height_ * 4) {
                return ShowError({ErrorCode::IO_ERROR, "Invalid BGRA frame"});
            }
            if (i == 0) {
                std::printf("BGRA %d × %d\n", video->width_, video->height_);
            }
        }
    }
    return 0;
}

int Run(int argc, char** argv) {
    const std::string_view kind = argc >= 2 ? argv[1] : "";
    Options options;
#if defined(NXR_CAPTURE_ANDROID_PROBE)
    options.open_timeout_ = 12s;
#endif
    if (kind == "screen") options.source_ = Source::SCREEN;
    else if (kind == "window" || kind == "record") options.source_ = Source::WINDOW;
    else if (kind == "camera") options.source_ = Source::CAMERA;
    else if (kind == "microphone") options.source_ = Source::MICROPHONE;
    else {
        std::fputs("Usage: capture_probe screen|window|camera|microphone [id]\n"
                   "       capture_probe screen|window <id> <png>\n"
                   "       capture_probe record <window id> <mp4> <seconds>\n", stderr);
        return 2;
    }
    if (argc >= 3 && std::string_view(argv[2]) != "-") {
        options.id_ = argv[2];
    }
    if (kind != "record" && argc <= 3) {
        return Verify(options);
    }
    if (kind != "record" && argc == 4 && (options.source_ == Source::SCREEN || options.source_ == Source::WINDOW)) {
        auto saved = SaveScreenshot(argv[3], options);
        return saved ? 0 : ShowError(saved.GetError());
    }
    if (kind == "record" && argc == 5) {
        const std::string_view value = argv[4];
        int seconds = 0;
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), seconds);
        if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && seconds > 0 && seconds <= 120) {
            std::atomic_bool stop{false};
#if !defined(XOS_CAPTURE_STUB)
            // The duration includes time spent in the platform picker.
            std::thread timer([&] {
                const auto end = Clock::now() + std::chrono::seconds(seconds);
                while (!stop.load(std::memory_order_relaxed) && Clock::now() < end) {
                    std::this_thread::sleep_for(25ms);
                }
                stop.store(true, std::memory_order_relaxed);
            });
#endif
            auto recorded = RecordWindow(options, argv[3], stop);
#if !defined(XOS_CAPTURE_STUB)
            stop.store(true, std::memory_order_relaxed);
            timer.join();
#endif
            return recorded ? 0 : ShowError(recorded.GetError());
        }
    }
    return ShowError({ErrorCode::INVALID_ARGUMENT, "Invalid probe arguments"});
}

}  // namespace

#if defined(NXR_CAPTURE_ANDROID_PROBE)
extern "C" JNIEXPORT jint JNICALL Java_org_nxr_capture_benchmark_CaptureActivity_runCapture(
    JNIEnv* env, jclass, jstring kind, jstring path) {
    const auto copy = [env](jstring input) {
        const char* bytes = env->GetStringUTFChars(input, nullptr);
        const std::string value = bytes ? bytes : "";
        if (bytes) {
            env->ReleaseStringUTFChars(input, bytes);
        }
        return value;
    };
    std::string program = "capture_probe";
    auto command = copy(kind);
    auto output = copy(path);
    if (env->ExceptionCheck()) {
        return 1;
    }
    char id[] = "-";
    char seconds[] = "3";
    char* args[] = {program.data(), command.data(), id, output.data(), seconds};
    return Run(command == "record" ? 5 : command == "screen" ? 4 : 2, args);
}
#else
int main(int argc, char** argv) {
#if defined(XOS_CAPTURE_APPLE)
    int result = 1;
    std::atomic_bool done{false};
    std::thread worker([&] {
        result = Run(argc, argv);
        done.store(true, std::memory_order_release);
    });
    using namespace std::chrono_literals;
    while (!done.load(std::memory_order_acquire)) {
        if (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.025, true) == kCFRunLoopRunFinished) {
            std::this_thread::sleep_for(10ms);
        }
    }
    worker.join();
    return result;
#else
    return Run(argc, argv);
#endif
}
#endif
