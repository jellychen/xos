/**
 * @file video-unsupported.cc
 * @brief Checks VideoView availability without a media SDK or native window.
 */

#include <ui/system-support.h>

#if defined(XOS_TEST_VIDEO_VIEW)
#include <components/ui/view/controller/basic/video-view.h>

#include <chrono>
#include <thread>
#endif

/**
 * @brief Check both platform-only queries and the optional desktop control.
 * @return Zero if the host can reliably detect an unavailable backend.
 */
int main() {
    using namespace XOS::UI;
    if (IsVideoViewSupported() != XOS::SystemSupport::UNSUPPORTED) {
        return 1;
    }
#if defined(XOS_TEST_VIDEO_VIEW)
    using State = VideoPlaybackStatus::State;
    using namespace std::chrono_literals;
    VideoView view;
    view.SetPresentationPolicy(VideoPresentationPolicy::DIRECT);
    view.OpenUrl("https://example.invalid/unsupported.mp4");
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (view.PollPlayback() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(1ms);
    }
    const auto& status = view.Status();
    if (status.state_ != State::FAILED || !status.error_ ||
        status.error_->code_ != XOS::AV::Error::Code::UNSUPPORTED || view.PollPlayback()) {
        return 2;
    }
    view.Close();
#else
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        return 3;
    }
#endif
    return 0;
}
