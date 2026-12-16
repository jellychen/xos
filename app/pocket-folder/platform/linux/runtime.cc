/**
 * @file runtime.cc
 * @brief Connect the POSIX instance lock and Linux StatusNotifier to the application.
 */

#include "../runtime.h"
#include "../instance.h"
#include "../indicator.h"

#include <components/platform/backend/backend.h>

#include <deque>
#include <mutex>
#include <optional>
#include <utility>

namespace XOS::PocketFolder::Platform {

namespace {

/**
 * @brief Convert the shared indicator cache to network-order ARGB for D-Bus.
 * @return Artwork with immutable pixel data and an atomic frame selector.
 */
std::shared_ptr<XOS::Platform::TrayAnimation> Animation() {
    auto art   = std::make_shared<XOS::Platform::TrayAnimation>();
    art->side_ = kSide;
    art->frames_.reserve(kFrames);
    for (unsigned frame = 0; frame < kFrames; ++frame) {
        const auto& source = Indicator(frame);
        auto&       bytes  = art->frames_.emplace_back(source.size());
        for (std::size_t i = 0; i < source.size(); i += 4) {
            bytes[i]     = source[i + 3];
            bytes[i + 1] = source[i];
            bytes[i + 2] = source[i + 1];
            bytes[i + 3] = source[i + 2];
        }
    }
    return art;
}

/**
 * @brief Keep callback delivery independent of the lifetime of the UI session.
 */
class Mailbox final {
public:

    /**
     * @brief Commands are copied under this lock and dispatched on the UI thread.
     */
    std::mutex          mutex_;
    std::deque<Command> commands_;
};

}  // namespace

/**
 * @brief Linux service ownership. Release the tray before the callback queue and lock.
 */
struct Runtime::Native {
    /**
     * @brief Primary election and system backend.
     */
    Instance                                instance_;
    std::unique_ptr<XOS::Platform::Backend> backend_ = XOS::Platform::CreateBackend();

    /**
     * @brief Commands bound to the current registration and its menu.
     */
    std::vector<Command>                          entries_;
    std::shared_ptr<Mailbox>                      queue_ = std::make_shared<Mailbox>();
    std::shared_ptr<XOS::Platform::TrayAnimation> animation_;
    std::optional<XOS::Platform::TrayItem>        tray_;
};

/**
 * @brief Allocate an inactive Linux session.
 */
Runtime::Runtime() : native_(std::make_unique<Native>()) {
}

/**
 * @brief Release the registration before the single-instance lock.
 */
Runtime::~Runtime() = default;

/**
 * @brief Claim the current profile or notify its owner.
 * @param profile Absolute user profile.
 * @return Kernel lock election result.
 */
Admission Runtime::Acquire(const std::filesystem::path& profile) {
    return native_->instance_.Acquire(profile);
}

/**
 * @brief Rebuild the registration only when the native menu changes.
 * @param items Ordered and localized menu commands.
 * @return True if the desktop accepted a tray item.
 */
bool Runtime::Publish(const std::vector<Command>& items) {
    auto& state = *native_;
    if (state.tray_ && state.entries_ == items) {
        return true;
    }
    if (!state.backend_) {
        return false;
    }
    if (!state.animation_) {
        state.animation_ = Animation();
    }
    XOS::Platform::TrayItemOptions options;
    options.tooltip_   = "PocketFolder";
    options.animation_ = state.animation_;
    for (std::size_t i = 0; i < items.size(); ++i) {
        options.menu_.push_back({static_cast<std::uint32_t>(i + 1), items[i].title_, true});
    }
    auto queue = std::make_shared<Mailbox>();
    auto result =
        state.backend_->AddTrayItem(options, [queue, items](const XOS::Platform::TrayEvent& event) {
            Command command{Action::SHOW};
            if (event.kind_ == XOS::Platform::TrayEventKind::MENU_ACTION) {
                const auto id = event.menu_id_.value_or(0);
                if (!id || id > items.size()) {
                    return;
                }
                command = items[id - 1];
            }
            std::lock_guard guard(queue->mutex_);
            if (queue->commands_.size() < 32) {
                queue->commands_.push_back(std::move(command));
            }
        });
    if (auto* handle = std::get_if<XOS::Platform::TrayItem>(&result)) {
        state.tray_.emplace(std::move(*handle));
        state.entries_ = items;
        state.queue_   = std::move(queue);
        return true;
    }
    state.tray_.reset();
    return false;
}

/**
 * @brief Advance the drive frame and consume one user request.
 * @param frame Wrapping animation index.
 * @return A queued tray or activation command.
 */
Command Runtime::Tick(unsigned frame) {
    auto& state = *native_;
    if (state.animation_) {
        state.animation_->current_.store(frame, std::memory_order_relaxed);
    }
    if (state.instance_.Wake()) {
        return {Action::SHOW};
    }
    std::lock_guard guard(state.queue_->mutex_);
    if (state.queue_->commands_.empty()) {
        return {};
    }
    auto command = std::move(state.queue_->commands_.front());
    state.queue_->commands_.pop_front();
    return command;
}

/**
 * @brief Request focus for the main window or its active dialog.
 * @param window Native UI window.
 */
void Raise(UI::Window& window) {
    (void)window.PerformFrameAction(UI::WindowFrameAction::ACTIVATE);
}

/**
 * @brief Withdraw the window or request minimization on compositors without hide support.
 * @param window Main window.
 * @return True if the application can keep its services running.
 */
bool HideToTray(UI::Window& window) {
    return window.PerformFrameAction(UI::WindowFrameAction::HIDE) || window.Minimize();
}

}  // namespace XOS::PocketFolder::Platform
