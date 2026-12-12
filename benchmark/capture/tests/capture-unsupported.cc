/** Check the public API without opening any device or creating an output file. */
#include <components/capture/capture.h>

#include <cstdio>

using namespace XOS::Capture;

template <class T>
bool Unsupported(const Result<T>& result) {
    return !result && result.GetError().code_ == ErrorCode::UNSUPPORTED && !result.GetError().message_.empty();
}

int main() {
    const std::atomic_bool stop{false};
    const Options window{.source_ = Source::WINDOW};
    if (!Unsupported(SaveScreenshot("capture.png")) || !Unsupported(RecordWindow(window, "capture.mp4", stop))) {
        std::puts("Expected UNSUPPORTED for file output");
        return 1;
    }
#if defined(XOS_CAPTURE_OPTIONAL_DISPLAY)
    if (IsCurrentSystemSupported() == XOS::SystemSupport::PARTIALLY_SUPPORTED) {
        return 0;
    }
#endif
#if defined(XOS_CAPTURE_STUB) || defined(XOS_CAPTURE_OPTIONAL_DISPLAY)
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED ||
        !Unsupported(Screenshot()) || !Unsupported(Screenshot(window))) {
        std::puts("Expected UNSUPPORTED for system query and screenshots");
        return 1;
    }
    for (auto source : {Source::SCREEN, Source::WINDOW, Source::CAMERA, Source::MICROPHONE}) {
        Options options;
        options.source_ = source;
        if (!Unsupported(Open(options)) || !Unsupported(Open(options, stop))) {
            std::puts("Expected UNSUPPORTED for both Open overloads");
            return 1;
        }
    }
#else
    if (IsCurrentSystemSupported() != XOS::SystemSupport::PARTIALLY_SUPPORTED) {
        std::puts("Expected a native backend without file encoders");
        return 1;
    }
#endif
    std::puts("Capture fallback checks passed");
    return 0;
}
