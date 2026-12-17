/**
 * @file video-unsupported.cc
 * @brief Checks VideoView availability without a media SDK or native window.
 */

#include <ui/system-support.h>

#if defined(XOS_TEST_VIDEO_DISABLED)
#include <ui/builder/view-factory.h>
#endif

#if defined(XOS_TEST_VIDEO_VIEW)
#include <components/ui/view/controller/basic/video-view.h>

#include <chrono>
#include <thread>
#include <vector>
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
    using Event = VideoView::Event;
    std::vector<Event> events;
    VideoView view;
    view.SetOnEvent([&](Event event, const auto&) { events.push_back(event); });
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
    if (events != std::vector{Event::LOADING, Event::ERROR, Event::CLOSED}) {
        return 4;
    }
#elif defined(XOS_TEST_VIDEO_DISABLED)
    if (IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED ||
        ViewFactory{}.Create("VideoView")) {
        return 5;
    }
#else
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) {
        return 3;
    }
#endif
    return 0;
}
