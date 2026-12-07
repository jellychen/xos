/**
 * @file apple-schedule.mm
 * @brief Uses EventKit and UserNotifications for system calendar and reminder operations.
 */

#include "apple-system.h"
#include "apple-notification-queue.h"
#include "apple-observation.h"
#include "schedule-internal.h"

#import <EventKit/EventKit.h>
#import <UserNotifications/UserNotifications.h>
#include <TargetConditionals.h>

#include <atomic>
#include <mutex>

namespace XOS::Platform::Internal {
namespace {

std::mutex                calendar_mutex;
std::atomic<Availability> notification_access{Availability::AUTHORIZATION_REQUIRED};

/**
 * @brief Retrieves the queue shared by local notifications within the host application.
 * @return Queue with process lifetime, allowing native completions during shutdown.
 */
AppleNotificationQueue& Notifications() {
    static auto* requests = new AppleNotificationQueue;
    return *requests;
}

/**
 * @brief Keeps a single EventKit store for queries and store-change notifications.
 * @return The shared EventKit store used by this adapter.
 */
EKEventStore* EventStore() {
    static EKEventStore* store = [EKEventStore new];
    return store;
}

/**
 * @brief Checks whether the application bundle declares a required usage description.
 * @param key Platform key, identifier, or property to resolve.
 * @return True when the application bundle declares the required usage entry.
 */
bool HasUsage(NSString* key) {
    return [NSBundle.mainBundle objectForInfoDictionaryKey:key] != nil;
}

/**
 * @brief Checks whether local notifications have an application bundle context.
 * @return True when local notifications have an application bundle context.
 */
bool HasNotificationHost() {
    return NSBundle.mainBundle.bundleIdentifier &&
           [NSBundle.mainBundle.bundleURL.pathExtension isEqualToString:@"app"];
}

/**
 * @brief Selects the EventKit entity to use for an authorization check.
 * @param capability Operation or permission to query.
 * @return EventKit entity for the requested scheduling capability.
 */
EKEntityType Entity(ScheduleCapability capability) {
    return capability == ScheduleCapability::SYSTEM_REMINDER ? EKEntityTypeReminder
                                                             : EKEntityTypeEvent;
}

/**
 * @brief Checks current EventKit access for the requested scope.
 * @param capability Operation or permission to query.
 * @return True when EventKit grants the given access scope.
 */
bool EventKitAuthorized(ScheduleCapability capability) {
    const auto status = [EKEventStore authorizationStatusForEntityType:Entity(capability)];
    if (@available(macOS 14.0, iOS 17.0, watchOS 10.0, visionOS 1.0, *)) {
        return status == EKAuthorizationStatusFullAccess ||
               (capability == ScheduleCapability::WRITE_CALENDAR &&
                status == EKAuthorizationStatusWriteOnly);
    }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    return status == EKAuthorizationStatusAuthorized;
#pragma clang diagnostic pop
}

/**
 * @brief Checks usage strings before asking EventKit for authorization.
 * @param capability Operation or permission to query.
 * @return True when the host declares the usage text required by this operation.
 */
bool HasScheduleUsage(ScheduleCapability capability) {
    if (@available(macOS 14.0, iOS 17.0, watchOS 10.0, visionOS 1.0, *)) {
        switch (capability) {
        case ScheduleCapability::READ_CALENDAR:
            return HasUsage(@"NSCalendarsFullAccessUsageDescription");
        case ScheduleCapability::WRITE_CALENDAR:
            return HasUsage(@"NSCalendarsWriteOnlyAccessUsageDescription") ||
                   HasUsage(@"NSCalendarsFullAccessUsageDescription");
        case ScheduleCapability::SYSTEM_REMINDER:
            return HasUsage(@"NSRemindersFullAccessUsageDescription");
        default: return false;
        }
    }
    return HasUsage(
        capability == ScheduleCapability::SYSTEM_REMINDER ? @"NSRemindersUsageDescription"
                                                          : @"NSCalendarsUsageDescription");
}

/**
 * @brief Reports cached notification access and refreshes it from the system.
 * @param settings Platform or device settings for the operation.
 * @return Current service availability, including permission or support limits.
 */
Availability NotificationAvailability(UNNotificationSettings* settings) {
    switch (settings.authorizationStatus) {
    case UNAuthorizationStatusAuthorized:
    case UNAuthorizationStatusProvisional:
#if TARGET_OS_IOS
    case UNAuthorizationStatusEphemeral:
#endif
        return Availability::AVAILABLE;
    default: return Availability::AUTHORIZATION_REQUIRED;
    }
}

/**
 * @brief Checks whether the Apple SDK exposes the requested scheduling operation.
 * @param capability Operation selected by the public API.
 * @return False when the SDK prohibits writing events or reminders on Apple Watch.
 */
bool HasAppleScheduleCapability([[maybe_unused]] ScheduleCapability capability) {
#if TARGET_OS_WATCH
    return capability != ScheduleCapability::WRITE_CALENDAR &&
           capability != ScheduleCapability::SYSTEM_REMINDER;
#else
    return true;
#endif
}

/**
 * @brief Combines application configuration and current permission state.
 * @param capability Operation or permission to query.
 * @return Current service availability, including permission or support limits.
 */
Availability AppleScheduleCapability(ScheduleCapability capability) {
    if (!HasAppleScheduleCapability(capability)) {
        return Availability::UNSUPPORTED;
    }
    @autoreleasepool {
        if (capability == ScheduleCapability::LOCAL_NOTIFICATION) {
            if (!HasNotificationHost()) {
                return Availability::UNAVAILABLE;
            }
            [UNUserNotificationCenter.currentNotificationCenter
                getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* settings) {
                  notification_access.store(NotificationAvailability(settings));
                }];
            return notification_access.load();
        }
        if (EventKitAuthorized(capability)) {
            return Availability::AVAILABLE;
        }
        return HasScheduleUsage(capability) ? Availability::AUTHORIZATION_REQUIRED
                                            : Availability::UNAVAILABLE;
    }
}

/**
 * @brief Preserves the system failure text in a portable scheduling error.
 * @param error Failure information from the operating system.
 * @param fallback Diagnostic or value to use when the provider omits its own.
 * @return A portable error with the relevant category and diagnostic.
 */
Error AppleScheduleError(NSError* error, std::string fallback) {
    NSString* message = error.localizedDescription;
    if (message.UTF8String) {
        fallback = message.UTF8String;
    }
    return {ErrorCode::SYSTEM_ERROR, std::move(fallback)};
}

/**
 * @brief Reports that the required calendar or reminder permission was denied.
 * @return A portable error with the relevant category and diagnostic.
 */
Error NotAuthorized() {
    return {
        ErrorCode::PERMISSION_DENIED,
        "The application has no permission for this schedule operation"};
}

/**
 * @brief Starts EventKit or notification authorization through the required Apple flow.
 * @param capability Operation or permission to query.
 * @param completion Callback that receives the native operation outcome.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AppleRequestAccess(ScheduleCapability capability, ScheduleCompletion completion) {
    if (!HasAppleScheduleCapability(capability)) {
        return Unsupported();
    }
    @autoreleasepool {
        if (capability == ScheduleCapability::LOCAL_NOTIFICATION) {
            if (!HasNotificationHost()) {
                return Unavailable("Local notifications require an application bundle");
            }
            [UNUserNotificationCenter.currentNotificationCenter
                requestAuthorizationWithOptions:UNAuthorizationOptionAlert |
                                                UNAuthorizationOptionSound
                              completionHandler:^(BOOL granted, NSError* error) {
                                notification_access.store(
                                    granted ? Availability::AVAILABLE
                                            : Availability::AUTHORIZATION_REQUIRED);
                                if (granted) {
                                    NotifyScheduleCompletion(completion, std::monostate{});
                                } else {
                                    NotifyScheduleCompletion(
                                        completion,
                                        error ? AppleScheduleError(
                                                    error, "Notification authorization failed")
                                              : NotAuthorized());
                                }
                              }];
            return std::monostate{};
        }
        if (!HasScheduleUsage(capability) && !EventKitAuthorized(capability)) {
            return Unavailable(
                "The app bundle does not declare the required EventKit usage description");
        }
        dispatch_async(dispatch_get_main_queue(), ^{
          if (EventKitAuthorized(capability)) {
              NotifyScheduleCompletion(completion, std::monostate{});
              return;
          }
          void (^handler)(BOOL, NSError*) = ^(BOOL granted, NSError* error) {
            if (granted) {
                NotifyScheduleCompletion(completion, std::monostate{});
            } else {
                NotifyScheduleCompletion(
                    completion,
                    error ? AppleScheduleError(error, "Calendar authorization failed")
                          : NotAuthorized());
            }
          };
          EKEventStore* store = EventStore();
          if (@available(macOS 14.0, iOS 17.0, watchOS 10.0, visionOS 1.0, *)) {
              if (capability == ScheduleCapability::SYSTEM_REMINDER) {
                  [store requestFullAccessToRemindersWithCompletion:handler];
              } else if (
                  capability == ScheduleCapability::READ_CALENDAR ||
                  !HasUsage(@"NSCalendarsWriteOnlyAccessUsageDescription")) {
                  [store requestFullAccessToEventsWithCompletion:handler];
              } else {
                  [store requestWriteOnlyAccessToEventsWithCompletion:handler];
              }
          } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
              [store requestAccessToEntityType:Entity(capability) completion:handler];
#pragma clang diagnostic pop
          }
        });
        return std::monostate{};
    }
}

/**
 * @brief Converts an absolute schedule instant to an NSDate.
 * @return The equivalent date in Foundation.
 * @param time Absolute instant to convert to an NSDate.
 */
NSDate* AppleDate(ScheduleTime time) {
    return
        [NSDate dateWithTimeIntervalSince1970:std::chrono::duration<double>(time.time_since_epoch())
                                                  .count()];
}

/**
 * @brief Converts an EventKit timestamp to the portable absolute time representation.
 * @param date Absolute date from the operating-system provider.
 * @return The equivalent absolute time on the system clock.
 */
ScheduleTime FromAppleDate(NSDate* date) {
    return ScheduleTime(std::chrono::duration_cast<ScheduleTime::duration>(
        std::chrono::duration<double>(date.timeIntervalSince1970)));
}

/**
 * @brief Converts a schedule instant to components used by Apple calendar triggers.
 * @return The calendar components used by the native notification trigger.
 * @param time Requested absolute delivery instant.
 */
NSDateComponents* DateComponents(ScheduleTime time) {
    NSCalendar* calendar =
        [[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian];
    NSTimeZone* utc   = [NSTimeZone timeZoneForSecondsFromGMT:0];
    calendar.timeZone = utc;
    NSDateComponents* parts =
        [calendar components:NSCalendarUnitYear | NSCalendarUnitMonth | NSCalendarUnitDay |
                             NSCalendarUnitHour | NSCalendarUnitMinute | NSCalendarUnitSecond
                    fromDate:AppleDate(time)];
    parts.calendar = calendar;
    parts.timeZone = utc;
    return parts;
}

/**
 * @brief Copies Apple text into an owning UTF-8 string.
 * @param text Text to parse, convert, or pass to the native provider.
 * @return Owning UTF-8 copy of the Apple string, or an empty string for absent text.
 */
std::string Text(NSString* text) {
    const char* value = text.UTF8String;
    return value ? value : "";
}

/**
 * @brief Reads EventKit calendars visible to the application.
 * @return The visible calendar list or a scheduling error.
 */
Result<std::vector<CalendarInfo>> AppleCalendars() {
    @autoreleasepool {
        if (!EventKitAuthorized(ScheduleCapability::READ_CALENDAR)) {
            return NotAuthorized();
        }
        std::lock_guard           lock(calendar_mutex);
        std::vector<CalendarInfo> result;
        for (EKCalendar* calendar in [EventStore() calendarsForEntityType:EKEntityTypeEvent]) {
            result.push_back(
                {Text(calendar.calendarIdentifier),
                 Text(calendar.title),
                 static_cast<bool>(calendar.allowsContentModifications)});
        }
        return result;
    }
}

/**
 * @brief Uses EventKit to query visible events in the requested date interval.
 * @param start Starting boundary of the absolute time window.
 * @param end Ending boundary of the window or range.
 * @return The events returned by the calendar provider or an error.
 */
Result<std::vector<CalendarEvent>> AppleEvents(ScheduleTime start, ScheduleTime end) {
    @autoreleasepool {
        if (!EventKitAuthorized(ScheduleCapability::READ_CALENDAR)) {
            return NotAuthorized();
        }
        std::lock_guard lock(calendar_mutex);
        EKEventStore*   store     = EventStore();
        NSPredicate*    predicate = [store predicateForEventsWithStartDate:AppleDate(start)
                                                                endDate:AppleDate(end)
                                                              calendars:nil];
        std::vector<CalendarEvent> result;
        for (EKEvent* event in [store eventsMatchingPredicate:predicate]) {
            CalendarEvent item{
                Text(event.title),
                FromAppleDate(event.startDate),
                FromAppleDate(event.endDate),
                Text(event.notes),
                Text(event.calendar.calendarIdentifier),
                std::nullopt,
                Text(event.eventIdentifier)};
            result.push_back(std::move(item));
        }
        return result;
    }
}

/**
 * @brief Saves a validated event to the selected or default EventKit calendar.
 * @param input Input supplied to the conversion or parser.
 * @return The created native event identifier or an EventKit error.
 */
Result<std::string> AppleAddEvent([[maybe_unused]] const CalendarEvent& input) {
#if TARGET_OS_WATCH
    return Unsupported();
#else
    @autoreleasepool {
        if (!EventKitAuthorized(ScheduleCapability::WRITE_CALENDAR) ||
            (input.calendar_id_ && !EventKitAuthorized(ScheduleCapability::READ_CALENDAR))) {
            return NotAuthorized();
        }
        NSString* title = AppleString(input.title_);
        NSString* notes = AppleString(input.notes_);
        if (!title || !notes) {
            return Error{ErrorCode::INVALID_ARGUMENT, "Calendar text must be UTF-8"};
        }
        std::lock_guard lock(calendar_mutex);
        EKEventStore*   store = EventStore();
        EKEvent*        event = [EKEvent eventWithEventStore:store];
        event.calendar        = input.calendar_id_
                                    ? [store calendarWithIdentifier:AppleString(*input.calendar_id_)]
                                    : store.defaultCalendarForNewEvents;
        if (!event.calendar || !event.calendar.allowsContentModifications) {
            return Unavailable("No writable calendar matches the request");
        }
        event.title     = title;
        event.notes     = notes;
        event.startDate = AppleDate(input.start_);
        event.endDate   = AppleDate(input.end_);
        if (input.alarm_before_) {
            [event addAlarm:[EKAlarm alarmWithRelativeOffset:-std::chrono::duration<double>(
                                                                  *input.alarm_before_)
                                                                  .count()]];
        }
        NSError* error = nil;
        if (![store saveEvent:event span:EKSpanThisEvent commit:YES error:&error]) {
            return AppleScheduleError(error, "EventKit could not save the calendar event");
        }
        return Text(event.eventIdentifier);
    }
#endif
}

/**
 * @brief Saves a reminder to the selected or default EventKit reminder list.
 * @param input Input supplied to the conversion or parser.
 * @return The created native reminder identifier or an EventKit error.
 */
Result<std::string> AppleAddReminder([[maybe_unused]] const SystemReminder& input) {
#if TARGET_OS_WATCH
    return Unsupported();
#else
    @autoreleasepool {
        if (!EventKitAuthorized(ScheduleCapability::SYSTEM_REMINDER)) {
            return NotAuthorized();
        }
        NSString* title = AppleString(input.title_);
        NSString* notes = AppleString(input.notes_);
        if (!title || !notes) {
            return Error{ErrorCode::INVALID_ARGUMENT, "Reminder text must be UTF-8"};
        }
        std::lock_guard lock(calendar_mutex);
        EKEventStore*   store    = EventStore();
        EKReminder*     reminder = [EKReminder reminderWithEventStore:store];
        reminder.calendar        = input.list_id_
                                       ? [store calendarWithIdentifier:AppleString(*input.list_id_)]
                                       : store.defaultCalendarForNewReminders;
        if (!reminder.calendar || !reminder.calendar.allowsContentModifications ||
            (reminder.calendar.allowedEntityTypes & EKEntityMaskReminder) == 0) {
            return Unavailable("No writable reminders list matches the request");
        }
        reminder.title = title;
        reminder.notes = notes;
        if (input.due_) {
            reminder.dueDateComponents = DateComponents(*input.due_);
            [reminder addAlarm:[EKAlarm alarmWithAbsoluteDate:AppleDate(*input.due_)]];
        }
        NSError* error = nil;
        if (![store saveReminder:reminder commit:YES error:&error]) {
            return AppleScheduleError(error, "EventKit could not save the reminder");
        }
        return Text(reminder.calendarItemIdentifier);
    }
#endif
}

/**
 * @brief Names the local-notification request within the host application.
 * @param id Application or provider identifier for the resource.
 * @return The application-local notification request identifier.
 */
NSString* ReminderId(std::string_view id) {
    return [@"nxr.platform." stringByAppendingString:AppleString(id)];
}

/**
 * @brief Submits a local notification after earlier operations for its ID complete.
 * @param input Input supplied to the conversion or parser.
 * @param completion Callback that receives the native operation outcome.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AppleLocalReminder(const LocalReminder& input, ScheduleCompletion completion) {
    @autoreleasepool {
        if (!HasNotificationHost()) {
            return Unavailable("Local notifications require an application bundle");
        }
        NSString* title = AppleString(input.title_);
        NSString* text  = AppleString(input.text_);
        if (!title || !text) {
            return Error{ErrorCode::INVALID_ARGUMENT, "Notification text must be UTF-8"};
        }
        UNMutableNotificationContent* content  = [UNMutableNotificationContent new];
        content.title                          = title;
        content.body                           = text;
        content.sound                          = UNNotificationSound.defaultSound;
        UNCalendarNotificationTrigger* trigger = [UNCalendarNotificationTrigger
            triggerWithDateMatchingComponents:DateComponents(input.time_)
                                      repeats:NO];
        if (!trigger.nextTriggerDate) {
            return Error{
                ErrorCode::INVALID_ARGUMENT, "The notification has no future delivery date"};
        }
        UNNotificationRequest* request =
            [UNNotificationRequest requestWithIdentifier:ReminderId(input.id_)
                                                 content:content
                                                 trigger:trigger];
        UNUserNotificationCenter* center = UNUserNotificationCenter.currentNotificationCenter;
        Notifications().Schedule(
            input.id_,
            [center, request, trigger](
                AppleNotificationQueue::IsCurrent current, ScheduleCompletion done) {
                [center getNotificationSettingsWithCompletionHandler:^(
                            UNNotificationSettings* settings) {
                  const auto availability = NotificationAvailability(settings);
                  notification_access.store(availability);
                  if (!current()) {
                      done(std::monostate{});
                      return;
                  }
                  if (availability != Availability::AVAILABLE) {
                      done(NotAuthorized());
                      return;
                  }
                  // Queue or permission delays can overrun the original due time.
                  if (!trigger.nextTriggerDate) {
                      done(Error{
                          ErrorCode::INVALID_ARGUMENT,
                          "The notification has no future delivery date"});
                      return;
                  }
                  [center addNotificationRequest:request
                           withCompletionHandler:^(NSError* error) {
                             done(
                                 error ? ActionResult(AppleScheduleError(
                                             error, "Could not schedule notification"))
                                       : ActionResult(std::monostate{}));
                           }];
                }];
            },
            std::move(completion));
        return std::monostate{};
    }
}

/**
 * @brief Invalidates pending submissions and removes the scheduled notification.
 * @param id Application or provider identifier for the resource.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AppleCancelReminder(std::string_view id) {
    @autoreleasepool {
        if (!HasNotificationHost()) {
            return Unavailable("Local notifications require an application bundle");
        }
        UNUserNotificationCenter* center     = UNUserNotificationCenter.currentNotificationCenter;
        NSString*                 identifier = ReminderId(id);
        Notifications().Cancel(std::string(id), [center, identifier] {
            [center removePendingNotificationRequestsWithIdentifiers:@[ identifier ]];
        });
        return std::monostate{};
    }
}

}  // namespace

/**
 * @brief Reads access to the calendar and reminders stores.
 * @return The current snapshot or an error describing the provider failure.
 */
Result<CalendarStatus> AppleCalendarStatus() {
    return CalendarStatus{
        AppleScheduleCapability(ScheduleCapability::READ_CALENDAR),
        AppleScheduleCapability(ScheduleCapability::SYSTEM_REMINDER)};
}

/**
 * @brief Observes EventKit store invalidation.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveAppleCalendar(SignalStatus signal) {
    @autoreleasepool {
        auto observation = std::make_shared<FoundationObservation>();
        observation->Add(
            EKEventStoreChangedNotification,
            EventStore(),
            std::move(signal),
            StatusSignal::INVALIDATED);
        return {ObservationSource::NATIVE_AND_SAMPLED, std::move(observation)};
    }
}

/**
 * @brief Returns the immutable set of scheduling operations implemented by this target.
 * @return Reference to the immutable schedule adapter for this target.
 */
const ScheduleAdapter& NativeScheduleAdapter() {
    static const ScheduleAdapter adapter{
        .query_        = AppleScheduleCapability,
        .access_       = AppleRequestAccess,
        .calendars_    = AppleCalendars,
        .events_       = AppleEvents,
        .add_event_    = AppleAddEvent,
        .add_reminder_ = AppleAddReminder,
        .schedule_     = AppleLocalReminder,
        .cancel_       = AppleCancelReminder};
    return adapter;
}

}  // namespace XOS::Platform::Internal
