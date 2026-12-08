/**
 * @file schedule.cc
 * @brief Validates calendar and reminder operations and dispatches to the target adapter.
 */

#include "schedule-internal.h"
#include "callback-context.h"

#include <atomic>
#include <memory>

namespace XOS::Platform {
namespace {

/**
 * @brief Builds a validation error before a scheduling operation reaches the operating system.
 * @param message Diagnostic text or message delivered by the underlying subsystem.
 * @return A portable error with the relevant category and diagnostic.
 */
Error InvalidSchedule(std::string message) {
    return {ErrorCode::INVALID_ARGUMENT, std::move(message)};
}

/**
 * @brief Checks that a calendar or reminder title can be sent to a native provider.
 * @param title User-visible calendar event or reminder title.
 * @return True when the title passes the shared validation checks.
 */
bool ValidTitle(std::string_view title) {
    return title.find_first_not_of(" \t\r\n") != std::string_view::npos &&
           Internal::ValidNativeText(title);
}

/**
 * @brief Validates an explicitly chosen calendar or reminders list identifier.
 * @param identifier Optional native identifier. Absence selects the platform default.
 * @return True for an omitted or nonempty, well-formed identifier.
 */
bool ValidStoreIdentifier(const std::optional<std::string>& identifier) {
    return !identifier || (!identifier->empty() && Internal::ValidNativeText(*identifier));
}

/**
 * @brief Owns an application completion across copies retained by a native provider.
 */
struct ScheduleDelivery {
    /**
     * @brief Takes ownership of one permission or scheduling completion.
     * @param completion Application callback to invoke at most once.
     */
    explicit ScheduleDelivery(ScheduleCompletion completion) : completion_(std::move(completion)) {
    }

    /**
     * @brief Releases captures safely if the provider discards the completion without replying.
     */
    ~ScheduleDelivery() {
        const Internal::CallbackContext context;
        completion_ = {};
    }

    /**
     * @brief Delivers the first reply and retires its captures within the callback context.
     * @param result Native result from this invocation.
     */
    void Complete(ActionResult result) noexcept {
        // Only the first caller touches the completion's storage.
        if (delivered_.exchange(true, std::memory_order_relaxed)) {
            return;
        }
        const Internal::CallbackContext context;
        ScheduleCompletion              completion;
        completion.swap(completion_);
        Internal::NotifyScheduleCompletion(completion, std::move(result));
    }

    // The provider's copies share a claim on the application callback and its captures.
    ScheduleCompletion completion_;
    std::atomic_bool   delivered_{false};
};

/**
 * @brief Protects an application callback before handing it to a native scheduling provider.
 * @param completion Application callback from the public API.
 * @return Copyable native callback with shared single-delivery state.
 */
ScheduleCompletion RetainScheduleCompletion(ScheduleCompletion completion) {
    return [delivery =
                std::make_shared<ScheduleDelivery>(std::move(completion))](ActionResult result) {
        const auto active = delivery;
        active->Complete(std::move(result));
    };
}

}  // namespace

/**
 * @brief Delivers a scheduling result at the boundary of a native completion handler.
 * @param completion Callback for the completed operation, which may be empty.
 * @param result Result delivered to the application.
 */
void Internal::NotifyScheduleCompletion(
    const ScheduleCompletion& completion,
    ActionResult              result) noexcept {
    if (completion) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
#endif
            const CallbackContext context;
            completion(std::move(result));
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        } catch (...) {
            // Application exceptions cannot unwind through a native completion handler.
        }
#endif
    }
}

/**
 * @brief Checks access to a calendar, reminder or notification service.
 * @param capability Scheduling operation to check.
 * @return Current authorization and availability for the service.
 */
Availability Backend::Query(ScheduleCapability capability) const {
    const auto query = Internal::NativeScheduleAdapter().query_;
    if (!query) {
        return Availability::UNSUPPORTED;
    }
    const auto result =
        Internal::GuardNativeResult([&]() -> Result<Availability> { return query(capability); });
    if (const auto* error = std::get_if<Error>(&result)) {
        return Internal::ErrorAvailability(*error);
    }
    return std::get<Availability>(result);
}

/**
 * @brief Starts the platform’s scheduling permission flow.
 * @param capability Service requiring authorization.
 * @param completion Receives the permission outcome after submission. It may run inline or on a
 * system-owned thread.
 * @return Success if the flow was accepted, or an immediate error if it could not be started.
 */
ActionResult Backend::RequestScheduleAccess(
    ScheduleCapability capability,
    ScheduleCompletion completion) const {
    if (!completion) {
        return InvalidSchedule("A permission completion callback is required");
    }
    const auto access = Internal::NativeScheduleAdapter().access_;
    if (!access) {
        return Internal::Unsupported();
    }
    return Internal::GuardNativeResult(
        [&] { return access(capability, RetainScheduleCompletion(std::move(completion))); });
}

/**
 * @brief Reads calendars visible to the application.
 * @return Calendar identifiers and write-access flags, or an authorization or platform error.
 */
Result<std::vector<CalendarInfo>> Backend::ListCalendars() const {
    const auto list = Internal::NativeScheduleAdapter().calendars_;
    return Internal::InvokeNative(list);
}

/**
 * @brief Queries visible calendar events in an absolute time interval.
 * @param start First instant of the requested time window.
 * @param end Final boundary of the window, strictly later than start.
 * @return Events matched by the system calendar provider or an error.
 */
Result<std::vector<CalendarEvent>> Backend::GetCalendarEvents(ScheduleTime start, ScheduleTime end)
    const {
    if (start >= end) {
        return InvalidSchedule("The calendar interval must end after it starts");
    }
    const auto events = Internal::NativeScheduleAdapter().events_;
    return Internal::InvokeNative(events, start, end);
}

/**
 * @brief Writes an event to a writable system calendar.
 * @param event Event data with a title, a valid interval and any requested calendar and alarm.
 * @return The event’s native identifier or an error.
 */
Result<std::string> Backend::AddCalendarEvent(const CalendarEvent& event) const {
    if (!ValidTitle(event.title_) || !Internal::ValidNativeText(event.notes_) ||
        !ValidStoreIdentifier(event.calendar_id_) || event.start_ >= event.end_ ||
        (event.alarm_before_ && *event.alarm_before_ < std::chrono::minutes::zero())) {
        return InvalidSchedule(
            "The event requires valid text and calendar ID, a valid interval, and a nonnegative "
            "alarm offset");
    }
    const auto add = Internal::NativeScheduleAdapter().add_event_;
    return Internal::InvokeNative(add, event);
}

/**
 * @brief Writes a reminder to the system reminders store.
 * @param reminder Reminder data, with a required title and optional due time and list.
 * @return The reminder’s native identifier or an error.
 */
Result<std::string> Backend::AddSystemReminder(const SystemReminder& reminder) const {
    if (!ValidTitle(reminder.title_) || !Internal::ValidNativeText(reminder.notes_) ||
        !ValidStoreIdentifier(reminder.list_id_)) {
        return InvalidSchedule("The reminder requires valid text and an optional list ID");
    }
    const auto add = Internal::NativeScheduleAdapter().add_reminder_;
    return Internal::InvokeNative(add, reminder);
}

/**
 * @brief Schedules an application notification for a future instant.
 * @param reminder Notification identifier, title and time. An existing pending request with the
 * same identifier can be replaced.
 * @param completion Receives the scheduling outcome. It may run inline or on a system-owned
 * thread.
 * @return Success if submission was accepted, or an immediate error if it could not be started.
 */
ActionResult Backend::ScheduleLocalReminder(
    const LocalReminder& reminder,
    ScheduleCompletion   completion) const {
    if (!Internal::ValidApplicationId(reminder.id_) || !ValidTitle(reminder.title_) ||
        !Internal::ValidNativeText(reminder.text_) || !completion ||
        reminder.time_ <= std::chrono::system_clock::now()) {
        return InvalidSchedule(
            "A notification requires a valid ID, UTF-8 text, future time and completion callback");
    }
    const auto schedule = Internal::NativeScheduleAdapter().schedule_;
    if (!schedule) {
        return Internal::Unsupported();
    }
    return Internal::GuardNativeResult(
        [&] { return schedule(reminder, RetainScheduleCompletion(std::move(completion))); });
}

/**
 * @brief Cancels a pending application notification.
 * @param id Application-defined identifier used to schedule the reminder.
 * @return Success if cancellation was accepted, or a platform error.
 */
ActionResult Backend::CancelLocalReminder(std::string_view id) const {
    if (!Internal::ValidApplicationId(id)) {
        return InvalidSchedule("A valid notification ID is required");
    }
    const auto cancel = Internal::NativeScheduleAdapter().cancel_;
    return Internal::InvokeNative(cancel, id);
}

}  // namespace XOS::Platform
