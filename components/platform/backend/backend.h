/**
 * @file backend.h
 * @brief Provides the platform-independent operating system interface.
 */

#ifndef NXR_PLATFORM_BACKEND_H
#define NXR_PLATFORM_BACKEND_H

#include "api.h"
#include "desktop/desktop-shortcut-options.h"
#include "desktop/desktop-shortcut-presence-callback.h"
#include "desktop/desktop-shortcut-result.h"
#include "desktop/file-open-options.h"
#include "desktop/global-input-subscription.h"
#include "desktop/global-shortcut.h"
#include "desktop/global-shortcut-subscription.h"
#include "desktop/tray-item.h"
#include "desktop/tray-item-options.h"
#include "files/file-event.h"
#include "files/file-watch-options.h"
#include "files/file-watch-subscription.h"
#include "schedule.h"
#include "status.h"
#include "status/usb-event.h"
#include "system/backend-kind.h"
#include "system/backend-options.h"
#include "system/environment-variable.h"
#include "system/memory-info.h"
#include "system/process-info.h"
#include "system/single-instance-lock.h"
#include "system/storage-info.h"
#include "system/storage-volume-info.h"
#include "system/system-info.h"

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Platform {

/**
 * @brief Provides operating-system queries and actions through the selected platform.
 */
class NXR_PLATFORM_API Backend {
public:

    /**
     * @brief Releases the platform backend instance.
     */
    virtual ~Backend() = default;

    /**
     * @brief Identifies the operating system of this adapter.
     * @return The selected operating system.
     */
    [[nodiscard]] virtual OperatingSystem System() const noexcept;
    /**
     * @brief Checks a general system operation in the current session.
     * @param capability Operation to check.
     * @return Current availability of the operation.
     */
    [[nodiscard]] virtual Availability Query(Capability capability) const;
    /**
     * @brief Checks whether the requested system directory is accessible.
     * @param directory Directory kind to check.
     * @return Current directory availability.
     */
    [[nodiscard]] virtual Availability Query(Directory directory) const;
    /**
     * @brief Checks whether the system exposes a settings destination.
     * @param page Settings page to check.
     * @return Current settings page availability.
     */
    [[nodiscard]] virtual Availability Query(SettingsPage page) const;
    /**
     * @brief Checks whether a system or session action can be requested.
     * @param action Action to check.
     * @return Current power action availability.
     */
    [[nodiscard]] virtual Availability Query(PowerAction action) const;
    /**
     * @brief Checks whether the platform supports a process match strategy.
     * @param match Process identification strategy.
     * @return Current process query availability.
     */
    [[nodiscard]] virtual Availability Query(ProcessMatch match) const;

    /**
     * @brief Resolves a system or application directory.
     * @param directory Directory kind to resolve.
     * @return Absolute path or an error if the location cannot be resolved.
     * @details Path discovery does not guarantee that the path exists or that the app may write
     * to it. A directory the target does not expose returns ErrorCode::UNSUPPORTED.
     */
    [[nodiscard]] virtual Result<std::filesystem::path> GetDirectory(Directory directory) const;
    /**
     * @brief Reads information about the operating system and processor.
     * @return The system snapshot or an error if the provider is unavailable.
     */
    [[nodiscard]] virtual Result<SystemInfo> GetSystemInfo() const;
    /**
     * @brief Reads system-wide physical memory information.
     * @return The memory snapshot or an error if the provider is unavailable.
     */
    [[nodiscard]] virtual Result<MemoryInfo> GetMemoryInfo() const;
    /**
     * @brief Reads the space information for the volume containing a path.
     * @param path Existing path on the volume to inspect.
     * @return The volume capacity and available space, or a filesystem error.
     */
    [[nodiscard]] virtual Result<StorageInfo> GetStorageInfo(
        const std::filesystem::path& path) const;
    /**
     * @brief Enumerates visible volumes with filesystem and mount-point metadata.
     * @return The volume inventory or a platform support or availability error.
     * @details Use GetStorageInfo() with an accessible mount path to read capacity on demand.
     */
    [[nodiscard]] Result<std::vector<StorageVolumeInfo>> GetStorageVolumes() const;

    /**
     * @brief Reads one variable from the current process environment.
     * @param name Variable name without NUL bytes or equal signs. Windows accepts UTF-8 and
     *             uses case-insensitive lookup. POSIX accepts native bytes and matches exactly.
     * @return Owned value, an empty optional when absent, or a platform error. A present empty
     *         value is returned as an empty string.
     * @details On POSIX, synchronize any process environment changes with readers.
     */
    [[nodiscard]] Result<std::optional<std::string>> GetEnvironmentValue(
        std::string_view name) const;
    /**
     * @brief Copies the current process environment, in unspecified order.
     * @return Owned variables, or a platform error. The result may contain credentials.
     * @details On POSIX, synchronize any process environment changes with readers.
     */
    [[nodiscard]] Result<std::vector<EnvironmentVariable>> ListEnvironmentVariables() const;

    /**
     * @brief Queries status access and the anticipated source of subscription updates.
     * @param topic System state to inspect.
     * @param operation Reading or subscribing.
     * @return Current availability and, for a supported subscription, the anticipated source.
     * @see StatusEvent::source_
     */
    [[nodiscard]] StatusCapability Query(StatusTopic topic, StatusOperation operation) const;

    /**
     * @brief Checks permission and availability of a status control.
     * @param control Control to check.
     * @return Current control availability.
     */
    [[nodiscard]] Availability Query(SystemControl control) const;
    /**
     * @brief Reads the visible system trash state.
     * @return The trash scope and contents status, or a platform error.
     */
    [[nodiscard]] Result<TrashStatus> GetTrashStatus() const;
    /**
     * @brief Reads battery, charging and external power state.
     * @return The current power snapshot or a platform error.
     */
    [[nodiscard]] Result<PowerStatus> GetPowerStatus() const;
    /**
     * @brief Reads system time and any reported local time-zone information.
     * @return The current wall time and optional time zone and UTC offset.
     */
    [[nodiscard]] ClockStatus GetClockStatus() const;
    /**
     * @brief Reads the local Bluetooth radio state.
     * @return The adapter snapshot or a permission or platform error.
     */
    [[nodiscard]] Result<BluetoothStatus> GetBluetoothStatus() const;
    /**
     * @brief Checks whether the operating system reports a Bluetooth adapter.
     * @return True for a present adapter even when off, false for confirmed absence, or an error.
     */
    [[nodiscard]] Result<bool> HasBluetooth() const;
    /**
     * @brief Checks whether the local Bluetooth switch is on.
     * @return True for on, false for off or low-energy-only operation, or an error when the
     * switch state is not known or no adapter is available.
     */
    [[nodiscard]] Result<bool> IsBluetoothEnabled() const;
    /**
     * @brief Reads output volume, mute and device state.
     * @return Values reported by the current audio provider or a platform error.
     */
    [[nodiscard]] Result<AudioStatus> GetAudioStatus() const;
    /**
     * @brief Reads the current default output volume.
     * @return Percentage from 0 to 100, an empty value when unreported, or a platform error.
     */
    [[nodiscard]] Result<std::optional<int>> GetOutputVolume() const;
    /**
     * @brief Reads the reported headphones and microphones independently of volume.
     * @return The audio endpoint inventory or a support or access error.
     */
    [[nodiscard]] Result<AudioDevicesStatus> GetAudioDevices() const;
    /**
     * @brief Checks whether the provider reports a connected endpoint of the requested type.
     * @param kind Headphone output or microphone input to check.
     * @return A connected flag, unknown when coverage is incomplete, or a platform error.
     */
    [[nodiscard]] Result<std::optional<bool>> HasConnectedAudioDevice(AudioDeviceKind kind) const;
    /**
     * @brief Checks whether the audio inventory confirms a connected microphone.
     * @return Presence, unknown when the provider cannot decide, or a platform error.
     */
    [[nodiscard]] Result<std::optional<bool>> HasMicrophone() const;
    /**
     * @brief Checks whether the audio inventory confirms a connected speaker.
     * @return Presence, unknown when the provider cannot decide, or a platform error.
     */
    [[nodiscard]] Result<std::optional<bool>> HasSpeaker() const;
    /**
     * @brief Enumerates the cameras visible to the platform provider.
     * @return Camera inventory or an access or support error.
     */
    [[nodiscard]] Result<CameraStatus> GetCameras() const;
    /**
     * @brief Counts the distinct visible cameras.
     * @return Camera count, including zero for an empty inventory, or a platform error.
     */
    [[nodiscard]] Result<std::size_t> GetCameraCount() const;
    /**
     * @brief Checks whether the platform can enumerate at least one camera.
     * @return Device presence or a platform error.
     */
    [[nodiscard]] Result<bool> HasCamera() const;
    /**
     * @brief Enumerates the input devices attached to the visible system session.
     * @return Device details and covered roles or a platform error.
     */
    [[nodiscard]] Result<InputDevicesStatus> GetInputDevices() const;
    /**
     * @brief Checks whether an input device of the selected kind is attached.
     * @param kind Device role to check.
     * @return Device presence or a platform error, including an unsupported role.
     */
    [[nodiscard]] Result<bool> HasInputDevice(InputDeviceKind kind) const;
    /**
     * @brief Reads the active keyboard input source exposed by the operating system.
     * @return A selected source or an error describing availability or support.
     */
    [[nodiscard]] Result<InputMethodStatus> GetInputMethod() const;
    /**
     * @brief Reads the local Wi-Fi link state.
     * @return The reported network interface status or a platform error.
     */
    [[nodiscard]] Result<WifiStatus> GetWifiStatus() const;
    /**
     * @brief Reads locally assigned IP addresses and visible interface MAC addresses.
     * @return Local interface inventory or a provider error.
     */
    [[nodiscard]] Result<NetworkInterfacesStatus> GetNetworkInterfaces() const;
    /**
     * @brief Reads display brightness and the associated display state.
     * @return The display snapshot or a platform error.
     */
    [[nodiscard]] Result<DisplayStatus> GetDisplayStatus() const;
    /**
     * @brief Reads the pointer location in the current desktop session.
     * @return Global coordinates or a platform error when the session cannot expose them.
     */
    [[nodiscard]] Result<PointerPosition> GetPointerPosition() const;

    /**
     * @brief Explicitly reads UTF-8 plain text from the system clipboard.
     * @return Text, an empty optional when no plain text is available, or an access error.
     * @details The system may require a foreground application or display a paste permission
     * prompt.
     */
    [[nodiscard]] Result<std::optional<std::string>> GetClipboardText() const;

    /**
     * @brief Replaces the system clipboard with UTF-8 plain text.
     * @param text Up to 64 KiB of UTF-8 without embedded null bytes. Empty text is allowed.
     * @return Success after publication or an error from the current session.
     */
    [[nodiscard]] ActionResult SetClipboardText(std::string_view text) const;

    /**
     * @brief Reads the USB devices visible to the current session.
     * @return The current USB inventory or a support or access error.
     */
    [[nodiscard]] Result<UsbStatus> GetUsbDevices() const;

    /**
     * @brief Requests operating system permission for native pointer movement notifications.
     * @return Success when access is granted or a permission or support error.
     * @details Request from the app's main thread in response to a user action.
     */
    [[nodiscard]] ActionResult RequestPointerAccess() const;

    /**
     * @brief Reads the current value or access state for a status topic.
     * @param topic System state to read.
     * @return A typed snapshot or an error describing the current access failure.
     */
    [[nodiscard]] Result<StatusValue> GetStatus(StatusTopic topic) const;

    /**
     * @brief Delivers an initial snapshot and subsequent changes serially on a worker.
     * @param topic System state to observe.
     * @param callback Callable invoked with a borrowed event valid until the call returns.
     * @param options Sampling interval and fallback clock jump threshold.
     * @return A move-only handle that cancels the subscription on destruction, or a setup error.
     * A capability known to be unsupported by the current system returns `ErrorCode::UNSUPPORTED`
     * before a worker is started.
     * @details Keep the handle alive to receive changes. Native notifications can wake a worker
     * before the sampling interval elapses. Cancel the handle before releasing callback captures
     * that are borrowed. Registration requires no focused window. The operating system can limit
     * what a background process may observe and when it may execute.
     * @see StatusSubscription::Cancel
     */
    [[nodiscard]] Result<StatusSubscription>
    Subscribe(StatusTopic topic, StatusCallback callback, SubscribeOptions options = {}) const;

    /**
     * @brief Observes clipboard revisions without passing clipboard text to the callback.
     * @param callback Receives initial metadata, revision changes and observation errors.
     * @param options Controls sampling where native notifications are unavailable.
     * @return A cancellable subscription or a capability error.
     */
    [[nodiscard]] Result<StatusSubscription> SubscribeClipboard(
        StatusCallback   callback,
        SubscribeOptions options = {.interval_ = std::chrono::milliseconds(500)}) const;

    /**
     * @brief Reports USB attachments and removals after establishing the initial inventory.
     * @param callback Receives one batch of changes or an observation error on the worker.
     * @param options Controls sampling when USB notifications are incomplete or unavailable.
     * @return A cancellable subscription or a capability error.
     * @details Devices present at registration form the baseline. A burst can be coalesced.
     */
    [[nodiscard]] Result<StatusSubscription> SubscribeUsbDevices(
        UsbCallback      callback,
        SubscribeOptions options = {}) const;

    /**
     * @brief Watches headphone and microphone connection and route snapshots.
     * @param callback Receives an initial inventory, subsequent changes and observation errors.
     * @param options Controls sampling when native device notifications are incomplete.
     * @return A cancellable subscription or a capability error.
     */
    [[nodiscard]] Result<StatusSubscription> SubscribeAudioDevices(
        StatusCallback   callback,
        SubscribeOptions options = {}) const;
    /**
     * @brief Watches the camera inventory for additions and removals.
     * @param callback Receives the initial inventory and subsequent changes or failures.
     * @param options Controls fallback sampling.
     * @return Owning subscription or a support error.
     */
    [[nodiscard]] Result<StatusSubscription> SubscribeCameras(
        StatusCallback callback, SubscribeOptions options = {}) const;
    /**
     * @brief Watches the attached input device inventory.
     * @param callback Receives the initial inventory and subsequent changes or failures.
     * @param options Controls fallback sampling.
     * @return Owning subscription or a support error.
     */
    [[nodiscard]] Result<StatusSubscription> SubscribeInputDevices(
        StatusCallback callback, SubscribeOptions options = {}) const;
    /**
     * @brief Watches the selected input source and native mode for changes.
     * @param callback Receives the initial snapshot, changes and errors on the status worker.
     * @param options Controls periodic reads when the native source is unavailable or incomplete.
     * @return Owning subscription or a support error.
     * @details Rapid changes may be coalesced. A localized name change alone is not a switch.
     */
    [[nodiscard]] Result<StatusSubscription> SubscribeInputMethod(
        StatusCallback callback, SubscribeOptions options = {}) const;
    /**
     * @brief Delivers the local interface snapshot and subsequent changes.
     * @param callback Receives interface inventories and observation errors.
     * @param options Controls fallback sampling.
     * @return Owning subscription or a capability error.
     */
    [[nodiscard]] Result<StatusSubscription> SubscribeNetworkInterfaces(
        StatusCallback callback, SubscribeOptions options = {}) const;

    /**
     * @brief Watches the local Bluetooth adapter from the current application's session.
     * @param callback Receives the initial snapshot, subsequent state changes and errors.
     * @param options Controls fallback sampling when native events are unavailable.
     * @return Owning subscription or a capability error.
     */
    [[nodiscard]] Result<StatusSubscription> SubscribeBluetoothStatus(
        StatusCallback   callback,
        SubscribeOptions options = {}) const;

    /**
     * @brief Watches default output volume, mute, and output changes.
     * @param callback Receives the initial audio snapshot, changes and observation errors.
     * @param options Controls fallback sampling for the current platform.
     * @return A cancellable subscription or a capability error.
     */
    [[nodiscard]] Result<StatusSubscription> SubscribeAudioStatus(
        StatusCallback   callback,
        SubscribeOptions options = {}) const;

    /**
     * @brief Observes the global pointer using native events when available.
     * @param callback Receives the initial position and subsequent observed movement.
     * @param options Controls fallback sampling, which defaults to approximately 30 reads per
     * second.
     * @return An owning subscription or an error if the target has no pointer reader.
     * @details A burst of native events may be coalesced into one current desktop position.
     */
    [[nodiscard]] Result<StatusSubscription> SubscribePointerPosition(
        StatusCallback   callback,
        SubscribeOptions options = {.interval_ = std::chrono::milliseconds(33)}) const;

    /**
     * @brief Registers a specific key combination for system-wide activation.
     * @param shortcut Key and modifiers to register.
     * @param callback Callable delivered serially on a backend worker when the shortcut fires.
     * @return A move-only registration or an error, including conflicts with existing shortcuts.
     * @details On macOS the application's main event loop must be running to deliver Carbon events.
     */
    [[nodiscard]] Result<GlobalShortcutSubscription> SubscribeGlobalShortcut(
        GlobalShortcut   shortcut,
        ShortcutCallback callback) const;

    /**
     * @brief Observes input events in the current desktop session without intercepting them.
     * @param device Selects keyboard, mouse or both.
     * @param callback Receives events serially on a backend worker. `EVENTS_DROPPED` marks a
     * gap in delivery and invalidates any tracked key, modifier or button state. `SOURCE_LOST`
     * terminates delivery and requires a new subscription.
     * @return An owning subscription or a support, permission or registration error.
     */
    [[nodiscard]] Result<GlobalInputSubscription> SubscribeGlobalInput(
        GlobalInputDevice   device,
        GlobalInputCallback callback) const;

    /**
     * @brief Requests permission to observe global input through the system authorization flow.
     * @return Success when access is available, or the platform's access or support error.
     * @details Invoke from the app's main thread in response to a user action on macOS.
     */
    [[nodiscard]] ActionResult RequestGlobalInputAccess() const;

    /**
     * @brief Publishes an item in the system tray or desktop menu bar.
     * @param options Local icon path, tooltip and menu actions copied on insertion.
     * @param callback Callable delivered serially on a backend worker.
     * @return A move-only item handle or a platform error.
     * @details Add items on the main thread of a macOS app with an active application run loop.
     */
    [[nodiscard]] Result<TrayItem> AddTrayItem(
        const TrayItemOptions& options,
        TrayCallback           callback) const;

    /**
     * @brief Requests a change to the Bluetooth radio power state.
     * @param enabled Whether to enable the radio.
     * @return Success if the request was accepted, or a platform error.
     */
    [[nodiscard]] ActionResult SetBluetoothEnabled(bool enabled) const;
    /**
     * @brief Requests Bluetooth access using the system authorization flow.
     * @return Success if the flow was started, or a platform error.
     */
    [[nodiscard]] ActionResult RequestBluetoothAccess() const;
    /**
     * @brief Sets the output audio level.
     * @param percent Output level in the inclusive range 0 through 100.
     * @return Success if the provider accepted the level, or an error.
     */
    [[nodiscard]] ActionResult SetOutputVolume(int percent) const;
    /**
     * @brief Sets the output mute state.
     * @param muted Whether to mute the output.
     * @return Success if the provider accepted the state, or an error.
     */
    [[nodiscard]] ActionResult SetOutputMuted(bool muted) const;
    /**
     * @brief Sets brightness on the supported display.
     * @param percent Display brightness in the inclusive range 0 through 100.
     * @return Success if the display accepted the level, or an error.
     */
    [[nodiscard]] ActionResult SetBrightness(int percent) const;

    /**
     * @brief Checks access to a calendar, reminder or notification service.
     * @param capability Scheduling operation to check.
     * @return Current authorization and availability for the service.
     */
    [[nodiscard]] Availability Query(ScheduleCapability capability) const;
    /**
     * @brief Starts the platform’s scheduling permission flow.
     * @param capability Service requiring authorization.
     * @param completion Receives the permission outcome after submission. It may run inline or on a
     * system-owned thread.
     * @return Success if the flow was accepted, or an immediate error if it could not be started.
     */
    [[nodiscard]] ActionResult RequestScheduleAccess(
        ScheduleCapability capability,
        ScheduleCompletion completion) const;
    /**
     * @brief Reads calendars visible to the application.
     * @return Calendar identifiers and write-access flags, or an authorization or platform error.
     */
    [[nodiscard]] Result<std::vector<CalendarInfo>> ListCalendars() const;
    /**
     * @brief Queries visible calendar events in an absolute time interval.
     * @param start First instant of the requested time window.
     * @param end Final boundary of the window, strictly later than start.
     * @return Events matched by the system calendar provider or an error.
     */
    [[nodiscard]] Result<std::vector<CalendarEvent>> GetCalendarEvents(
        ScheduleTime start,
        ScheduleTime end) const;
    /**
     * @brief Writes an event to a writable system calendar.
     * @param event Event data with a title, a valid interval and any requested calendar and alarm.
     * @return The event’s native identifier or an error.
     */
    [[nodiscard]] Result<std::string> AddCalendarEvent(const CalendarEvent& event) const;
    /**
     * @brief Writes a reminder to the system reminders store.
     * @param reminder Reminder data, with a required title and optional due time and list.
     * @return The reminder’s native identifier or an error.
     */
    [[nodiscard]] Result<std::string> AddSystemReminder(const SystemReminder& reminder) const;
    /**
     * @brief Schedules an application notification for a future instant.
     * @param reminder Notification identifier, title and time. An existing pending request with the
     * same identifier can be replaced.
     * @param completion Receives the scheduling outcome. It may run inline or on a system-owned
     * thread.
     * @return Success if submission was accepted, or an immediate error if it could not be started.
     */
    [[nodiscard]] ActionResult ScheduleLocalReminder(
        const LocalReminder& reminder,
        ScheduleCompletion   completion) const;
    /**
     * @brief Cancels a pending application notification.
     * @param id Application-defined identifier used to schedule the reminder.
     * @return Success if cancellation was accepted, or a platform error.
     */
    [[nodiscard]] ActionResult CancelLocalReminder(std::string_view id) const;

    /**
     * @brief Opens an HTTP or HTTPS page through the operating system.
     * @param url HTTP or HTTPS URL to submit to the default handler.
     * @return Success if the launch request was accepted, or an error.
     */
    [[nodiscard]] ActionResult OpenWebPage(std::string_view url) const;
    /**
     * @brief Opens a local path using the system handler.
     * @param path Existing absolute path.
     * @return Success if the launch request was accepted, or an error.
     */
    [[nodiscard]] ActionResult OpenPath(const std::filesystem::path& path) const;
    /**
     * @brief Opens a regular local file with the requested application selection mode.
     * @param path Existing regular file. Relative paths use the process working directory.
     * @param options Per-request handler selection. Default mode uses the current association.
     * @return Success if the system accepted the request, or a portable failure.
     * @details Use OPEN_PATH, OPEN_FILE_WITH_APPLICATION or CHOOSE_FILE_APPLICATION to query the
     * corresponding operation. The chooser requires an interactive session and may block until
     * it closes on desktop targets. Acceptance can precede application startup or selection.
     */
    [[nodiscard]] ActionResult OpenFile(
        const std::filesystem::path& path,
        const FileOpenOptions&       options = {}) const;
    /**
     * @brief Reveals a path in the system file manager.
     * @param path Existing absolute path.
     * @return Success if the file manager accepted the request, or an error.
     */
    [[nodiscard]] ActionResult RevealPath(const std::filesystem::path& path) const;
    /**
     * @brief Opens the system settings destination for a capability.
     * @param page System settings page to open.
     * @return Success if the request was accepted, or an error.
     */
    [[nodiscard]] virtual ActionResult OpenSettings(SettingsPage page) const;

    /**
     * @brief Creates a launch shortcut on the user's desktop or requests a home screen shortcut.
     * @param options Display name and optional absolute local target.
     * @return Created file, accepted launcher request, or a portable error.
     * @details Existing desktop entries are preserved. A launcher request can require user
     * confirmation. Query Capability::DESKTOP_SHORTCUT to check runtime support.
     */
    [[nodiscard]] Result<DesktopShortcutResult> CreateDesktopShortcut(
        const DesktopShortcutOptions& options) const;

    /**
     * @brief Checks for a named shortcut in the desktop directory or on the app's launcher.
     * @param name Same UTF-8 name that is passed to CreateDesktopShortcut.
     * @param completion Receives the stored shortcut's presence or a query error.
     * @return Success when the query was accepted, or an error with no callback.
     * @details Completion may run before return or on the host thread. A pending pin request
     * does not count as an existing shortcut. Use Capability::DESKTOP_SHORTCUT_QUERY to
     * probe read support independently of creation support.
     */
    [[nodiscard]] ActionResult HasDesktopShortcut(
        std::string_view                name,
        DesktopShortcutPresenceCallback completion) const;

    /**
     * @brief Submits a system power or session action.
     * @param action Action to request from the operating system.
     * @return Success if the operating system accepted the request, or an error.
     */
    [[nodiscard]] virtual ActionResult RequestPowerAction(PowerAction action) const;

    /**
     * @brief Matches a running process by an exact identifier, path or name.
     * @param match Matching strategy.
     * @param value Valid UTF-8 identifier, path or name for that strategy.
     * @return The reported running state or a platform error.
     */
    [[nodiscard]] Result<RunningState> FindProcess(ProcessMatch match, std::string_view value)
        const;
    /**
     * @brief Enumerates the processes visible to the current session in PID order.
     * @return Process records with optional metadata, or an enumeration error.
     * @details A process can exit while its details are being collected. Protected fields may
     * be absent. The snapshot includes the caller and other visible applications and services.
     */
    [[nodiscard]] Result<std::vector<ProcessInfo>> GetProcesses() const;
    /**
     * @brief Reads the process currently associated with a PID.
     * @param pid Positive native process identifier.
     * @return Accessible metadata or an error when the process cannot be inspected.
     */
    [[nodiscard]] Result<ProcessInfo> GetProcessInfo(std::uint32_t pid) const;
    /**
     * @brief Acquires the single-instance lock for the configured application data directory.
     * @param dataDirectory Optional absolute application-owned directory. Empty uses
     * Directory::DATA.
     * @return Move-only lock, CONFLICT when another instance owns it, or an access error.
     * @details Call before initializing application services and retain the returned lock for
     * the desired lifetime. Every entry point must use the same application ID and data path.
     */
    [[nodiscard]] Result<SingleInstanceLock> AcquireSingleInstance(
        const std::filesystem::path& dataDirectory = {}) const;
    /**
     * @brief Reads startup registration for the current application and user.
     * @return Registration state or a platform error.
     */
    [[nodiscard]] virtual Result<StartupState> GetLoginStartup() const;
    /**
     * @brief Adds or removes the application’s current-user login registration.
     * @param enabled Whether the application should be registered to start at login.
     * @return Success if the settings change was submitted, or an error.
     */
    [[nodiscard]] virtual ActionResult SetLoginStartup(bool enabled) const;

    /**
     * @brief Observes creation, modification and deletion of a file or directory's entries.
     * @param path Existing path or a missing path whose parent is an accessible directory.
     * @param callback Receives changes serially on the backend worker.
     * @param options Directory recursion and fallback sampling interval.
     * @return Owning subscription, a path or startup error, or UNSUPPORTED outside Windows,
     * Linux, and macOS.
     * @details Existing entries form the baseline. Closely spaced changes can be combined.
     */
    [[nodiscard]] Result<FileWatchSubscription> WatchFiles(
        const std::filesystem::path& path,
        FileWatchCallback            callback,
        FileWatchOptions             options = {}) const;

    /**
     * @brief Watches files with a limit on the number of entries in each retained snapshot.
     * @param path Existing path or a missing path whose parent is an accessible directory.
     * @param callback Receives changes and scan errors serially on the backend worker.
     * @param options Directory recursion and fallback sampling interval.
     * @param maxSnapshotEntries Maximum entries per snapshot, including the root. Zero is
     * unlimited.
     * @return Owning subscription or the startup error, including RESOURCE_EXHAUSTED when the
     * initial snapshot exceeds its limit.
     * @details If a later scan exceeds the limit, the subscriber receives an ERROR event and
     * continues observing against the last complete snapshot when it can scan the scope again.
     */
    [[nodiscard]] Result<FileWatchSubscription> WatchFilesWithLimit(
        const std::filesystem::path& path,
        FileWatchCallback            callback,
        FileWatchOptions             options,
        std::size_t                  maxSnapshotEntries) const;

protected:

    /**
     * @brief Constructs the base of a platform backend implementation.
     */
    Backend() = default;

    /**
     * @brief Submits a validated URL to the platform handler.
     * @param url Validated HTTP or HTTPS URL.
     * @return Success if dispatch was accepted, or an error.
     */
    [[nodiscard]] virtual ActionResult OpenWebPageImpl(std::string_view url) const;
    /**
     * @brief Submits a validated local path to the native handler.
     * @param path Validated existing absolute path.
     * @param reveal Whether to select the path in the file manager.
     * @return Success if dispatch was accepted, or an error.
     */
    [[nodiscard]] virtual ActionResult OpenPathImpl(const std::filesystem::path& path, bool reveal)
        const;
    /**
     * @brief Runs the platform’s native process query with validated input.
     * @param match Matching strategy.
     * @param value Validated process query text.
     * @return The native running state or an error.
     */
    [[nodiscard]] virtual Result<RunningState> FindProcessImpl(
        ProcessMatch     match,
        std::string_view value) const;

private:

    /**
     * @brief Validates a local path and submits the requested operation.
     * @param path Path requested by the caller.
     * @param reveal Whether to reveal instead of opening.
     * @param regularOnly Whether to restrict the request to regular files.
     * @return Success if dispatch was accepted, or an error.
     */
    [[nodiscard]] ActionResult DispatchPath(
        const std::filesystem::path& path,
        bool                         reveal,
        bool                         regularOnly = false) const;
};

/**
 * @brief Creates an independent adapter for the current operating system.
 * @param options Application identity and startup configuration.
 * @return The caller-owned backend.
 */
[[nodiscard]] NXR_PLATFORM_API std::unique_ptr<Backend> CreateBackend(BackendOptions options = {});

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_H
