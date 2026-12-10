/**
 * @file backend.mm
 * @brief Implements macOS filesystem, process, settings, power and login operations.
 */

#include "../../apple-system.h"
#include "../../file-open-native.h"

#import <AppKit/AppKit.h>
#import <CoreServices/CoreServices.h>
#import <IOKit/pwr_mgt/IOPMLib.h>
#import <ServiceManagement/ServiceManagement.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <libproc.h>
#include <mach/mach.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include <algorithm>
#include <mutex>
#include <vector>

namespace XOS::Platform {
namespace {

using namespace Internal;

/**
 * @brief Selects the system settings deep link for the requested page.
 * @param page Native settings page requested by the caller.
 * @return The native settings URL, or no value when the destination is unsupported.
 */
NSString* SettingsUrl(SettingsPage page) {
    switch (page) {
    case SettingsPage::HOME: return @"x-apple.systempreferences:";
    case SettingsPage::ABOUT:
        return @"x-apple.systempreferences:com.apple.SystemProfiler.AboutExtension";
    case SettingsPage::DISPLAY:
        return @"x-apple.systempreferences:com.apple.Displays-Settings.extension";
    case SettingsPage::SOUND:
        return @"x-apple.systempreferences:com.apple.Sound-Settings.extension";
    case SettingsPage::STORAGE:   return @"x-apple.systempreferences:com.apple.settings.Storage";
    case SettingsPage::WIFI:      return @"x-apple.systempreferences:com.apple.wifi-settings-extension";
    case SettingsPage::BLUETOOTH: return @"x-apple.systempreferences:com.apple.BluetoothSettings";
    default:                      return nil;
    }
}

/**
 * @brief Maps supported power actions to loginwindow Apple event identifiers.
 * @param action System action requested by the caller.
 * @return The native Apple event identifier for the supported action.
 */
AEEventID PowerEvent(PowerAction action) {
    switch (action) {
    case PowerAction::SHUTDOWN: return kAEShowShutdownDialog;
    case PowerAction::RESTART:  return kAEShowRestartDialog;
    case PowerAction::LOG_OUT:  return kAELogOut;
    default:                    return 0;
    }
}

/**
 * @brief Uses a native Apple event to query or dispatch a loginwindow operation.
 * @param event Event data supplied by the backend or operating system.
 * @param send Whether to transmit the prepared Apple event.
 * @return OSStatus from building or dispatching the Apple event.
 */
OSStatus WithLoginWindow(AEEventID event, bool send) {
    AEAddressDesc  target{typeNull, nullptr};
    constexpr char identifier[] = "com.apple.loginwindow";
    OSStatus       status =
        AECreateDesc(typeApplicationBundleID, identifier, sizeof(identifier) - 1, &target);
    if (status != noErr) {
        return status;
    }
    if (send) {
        AppleEvent request{typeNull, nullptr};
        status = AECreateAppleEvent(
            kCoreEventClass, event, &target, kAutoGenerateReturnID, kAnyTransactionID, &request);
        if (status == noErr) {
            status = AESendMessage(&request, nullptr, kAENoReply, kAEDefaultTimeout);
            AEDisposeDesc(&request);
        }
    } else if (@available(macOS 10.14, *)) {
        status = AEDeterminePermissionToAutomateTarget(&target, kCoreEventClass, event, false);
    }
    AEDisposeDesc(&target);
    return status;
}

/**
 * @brief Checks whether the active macOS system session exposes sleep.
 * @return Current service availability, including permission or support limits.
 */
Availability SleepAvailability() {
    if (!IOPMSleepEnabled()) {
        return Availability::UNAVAILABLE;
    }
    if (geteuid() == 0) {
        return Availability::AVAILABLE;
    }
    struct stat console{};
    if (stat("/dev/console", &console) != 0) {
        return Availability::UNAVAILABLE;
    }
    return console.st_uid == geteuid() ? Availability::AVAILABLE
                                       : Availability::AUTHORIZATION_REQUIRED;
}

/**
 * @brief Submits the system sleep request through IOKit.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult RequestSleep() {
    const auto availability = SleepAvailability();
    if (availability == Availability::AUTHORIZATION_REQUIRED) {
        return Error{ErrorCode::PERMISSION_DENIED, "Only the macOS console user can request sleep"};
    }
    if (availability != Availability::AVAILABLE) {
        return Unavailable("Sleep is unavailable on this Mac");
    }
    const auto power = IOPMFindPowerManagement(MACH_PORT_NULL);
    if (power == IO_OBJECT_NULL) {
        return Unavailable("The macOS power manager is unavailable");
    }
    const auto result = IOPMSleepSystem(power);
    IOServiceClose(power);
    if (result != kIOReturnSuccess) {
        return Error{
            result == kIOReturnNotPrivileged ? ErrorCode::PERMISSION_DENIED
                                             : ErrorCode::SYSTEM_ERROR,
            "The macOS power manager rejected sleep"};
    }
    return std::monostate{};
}

/**
 * @brief Checks for the bundle identity required by ServiceManagement.
 * @return True when the current process has an application bundle identifier.
 */
bool IsApplicationBundle() {
    NSBundle* bundle = NSBundle.mainBundle;
    return bundle.bundleIdentifier != nil &&
           [bundle.bundleURL.pathExtension caseInsensitiveCompare:@"app"] == NSOrderedSame;
}

std::mutex startup_mutex;

class MacBackend final : public Backend {
public:

    /**
     * @brief Stores the bundle and executable configuration for macOS operations.
     * @param options Configuration stored by the backend.
     */
    explicit MacBackend(BackendOptions options) : options_(std::move(options)) {
    }

    /**
     * @brief Identifies this implementation’s operating-system target.
     * @return Operating-system identifier for the selected adapter.
     */
    OperatingSystem System() const noexcept override {
        return OperatingSystem::MACOS;
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param capability Operation or permission to query.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(Capability capability) const override {
        switch (capability) {
        case Capability::SYSTEM_INFO:
        case Capability::MEMORY_INFO:
        case Capability::OPEN_WEB_PAGE:
        case Capability::OPEN_PATH:
        case Capability::REVEAL_PATH:   return Availability::AVAILABLE;
        case Capability::LOGIN_STARTUP: {
            const auto startup = GetLoginStartup();
            if (const auto* error = std::get_if<Error>(&startup)) {
                return ErrorAvailability(*error);
            }
            return std::get<StartupState>(startup) == StartupState::AWAITING_APPROVAL
                       ? Availability::AUTHORIZATION_REQUIRED
                       : Availability::AVAILABLE;
        }
        default: return Backend::Query(capability);
        }
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param page Native settings page requested by the caller.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(SettingsPage page) const override {
        @autoreleasepool {
            if (!SettingsUrl(page)) {
                return Availability::UNSUPPORTED;
            }
            if (page != SettingsPage::HOME) {
                if (@available(macOS 13.0, *)) {
                    return Availability::AVAILABLE;
                }
                return Availability::UNSUPPORTED;
            }
            return Availability::AVAILABLE;
        }
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param action System action requested by the caller.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(PowerAction action) const override {
        if (action == PowerAction::SLEEP) {
            return SleepAvailability();
        }
        const auto event = PowerEvent(action);
        if (!event) {
            return Availability::UNSUPPORTED;
        }
        const auto status = WithLoginWindow(event, false);
        if (status == noErr) {
            return Availability::AVAILABLE;
        }
        if (status == errAEEventWouldRequireUserConsent || status == errAEEventNotPermitted) {
            return Availability::AUTHORIZATION_REQUIRED;
        }
        return Availability::UNAVAILABLE;
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param match Strategy used to compare process identifiers.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(ProcessMatch match) const override {
        switch (match) {
        case ProcessMatch::APPLICATION_ID:
        case ProcessMatch::EXECUTABLE_PATH:
        case ProcessMatch::PROCESS_NAME:    return Availability::AVAILABLE;
        }
        return Availability::UNSUPPORTED;
    }

    /**
     * @brief Resolves the requested directory using the target’s filesystem conventions.
     * @param directory Directory kind or location to inspect.
     * @return The resolved absolute filesystem path or an error.
     */
    Result<std::filesystem::path> GetDirectory(Directory directory) const override {
        switch (directory) {
        case Directory::HOME:
        case Directory::TEMPORARY:
        case Directory::DOCUMENTS:
        case Directory::LOCAL_APP_DATA: return AppleAppDirectory(directory);
        case Directory::DOWNLOADS:      return AppleSearchDirectory(NSDownloadsDirectory);
        case Directory::DESKTOP:        return AppleSearchDirectory(NSDesktopDirectory);
        case Directory::PICTURES:       return AppleSearchDirectory(NSPicturesDirectory);
        case Directory::MUSIC:          return AppleSearchDirectory(NSMusicDirectory);
        case Directory::VIDEOS:         return AppleSearchDirectory(NSMoviesDirectory);
        case Directory::PUBLIC_SHARE:   return AppleSearchDirectory(NSSharedPublicDirectory);
        case Directory::SHARED_APP_DATA:
            return AppleSearchDirectory(NSApplicationSupportDirectory, NSLocalDomainMask);
        case Directory::CACHE:
        case Directory::CONFIGURATION:
        case Directory::DATA:          break;
        default:                       return Unsupported();
        }
        @autoreleasepool {
            std::string id = options_.application_id_;
            if (id.empty()) {
                NSString* bundle_id = NSBundle.mainBundle.bundleIdentifier;
                if (bundle_id) {
                    id = bundle_id.UTF8String;
                }
            }
            if (!ValidApplicationId(id)) {
                return Unavailable("A valid application ID or application bundle is required");
            }
            const auto location =
                directory == Directory::CACHE ? NSCachesDirectory : NSApplicationSupportDirectory;
            auto root = AppleSearchDirectory(location);
            if (auto* path = std::get_if<std::filesystem::path>(&root)) {
                *path /= id;
                if (directory == Directory::CONFIGURATION) {
                    *path /= "Config";
                }
            }
            return root;
        }
    }

    /**
     * @brief Reads the operating-system and processor snapshot from the target.
     * @return System information or an error obtaining it.
     */
    Result<SystemInfo> GetSystemInfo() const override {
        @autoreleasepool {
            auto        result = AppleSystemInfo("macOS");
            char        model[256]{};
            std::size_t size = sizeof(model);
            if (auto* info = std::get_if<SystemInfo>(&result);
                info && sysctlbyname("machdep.cpu.brand_string", model, &size, nullptr, 0) == 0 &&
                size > 1 && size <= sizeof(model)) {
                info->cpu_model_ = std::string(model, size - 1);
            }
            return result;
        }
    }

    /**
     * @brief Reports the physical memory information available on this target.
     * @return Physical memory information or an error obtaining it.
     */
    Result<MemoryInfo> GetMemoryInfo() const override {
        @autoreleasepool {
            auto                   memory = AppleMemoryCapacity();
            const auto             total  = memory.total_bytes_;
            const auto             host   = mach_host_self();
            vm_statistics64_data_t vm{};
            mach_msg_type_number_t count     = HOST_VM_INFO64_COUNT;
            vm_size_t              page_size = 0;
            if (host_page_size(host, &page_size) == KERN_SUCCESS &&
                host_statistics64(
                    host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vm), &count) ==
                    KERN_SUCCESS) {
                const auto pages        = std::uint64_t{vm.free_count} + vm.inactive_count;
                memory.available_bytes_ = std::min<std::uint64_t>(total, pages * page_size);
                memory.used_bytes_      = total - *memory.available_bytes_;
                memory.free_bytes_      = static_cast<std::uint64_t>(vm.free_count) * page_size;
                memory.active_bytes_    = static_cast<std::uint64_t>(vm.active_count) * page_size;
                memory.inactive_bytes_  = static_cast<std::uint64_t>(vm.inactive_count) * page_size;
                memory.wired_bytes_     = static_cast<std::uint64_t>(vm.wire_count) * page_size;
                memory.cached_bytes_ =
                    static_cast<std::uint64_t>(vm.external_page_count) * page_size;
                memory.compressed_bytes_ =
                    static_cast<std::uint64_t>(vm.compressor_page_count) * page_size;
            }
            mach_port_deallocate(mach_task_self(), host);

            struct xsw_usage swap{};
            std::size_t      size = sizeof(swap);
            if (sysctlbyname("vm.swapusage", &swap, &size, nullptr, 0) == 0 &&
                size == sizeof(swap)) {
                memory.swap_total_bytes_ = swap.xsu_total;
                memory.swap_free_bytes_  = swap.xsu_avail;
            }
            return memory;
        }
    }

    /**
     * @brief Dispatches a supported settings destination through the native desktop or app.
     * @param page Native settings page requested by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenSettings(SettingsPage page) const override {
        @autoreleasepool {
            if (Query(page) == Availability::UNSUPPORTED) {
                return Unsupported();
            }
            return OpenUrl([NSURL URLWithString:SettingsUrl(page)]);
        }
    }

    /**
     * @brief Dispatches the validated power action through the native session.
     * @param action System action requested by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult RequestPowerAction(PowerAction action) const override {
        if (action == PowerAction::SLEEP) {
            return RequestSleep();
        }
        const auto event = PowerEvent(action);
        if (!event) {
            return Unsupported();
        }
        const auto status = WithLoginWindow(event, true);
        if (status == noErr) {
            return std::monostate{};
        }
        return Error{
            status == errAEEventNotPermitted ? ErrorCode::PERMISSION_DENIED
                                             : ErrorCode::UNAVAILABLE,
            "loginwindow rejected the Apple event (" + std::to_string(status) + ")"};
    }

    /**
     * @brief Inspects the application’s current-user login registration.
     * @return Current registration state or an error reading it.
     */
    Result<StartupState> GetLoginStartup() const override {
        if (@available(macOS 13.0, *)) {
            @autoreleasepool {
                if (!IsApplicationBundle()) {
                    return Unavailable("Login items require a macOS application bundle");
                }
                SMAppService* service = SMAppService.mainAppService;
                if (!service) {
                    return Unavailable("The macOS login item service is unavailable");
                }
                switch (service.status) {
                // A fresh main-app bundle can have no service record until its first registration.
                case SMAppServiceStatusNotFound:
                case SMAppServiceStatusNotRegistered:    return StartupState::DISABLED;
                case SMAppServiceStatusEnabled:          return StartupState::ENABLED;
                case SMAppServiceStatusRequiresApproval: return StartupState::AWAITING_APPROVAL;
                }
                return Unavailable("The login item is unavailable");
            }
        }
        return Unsupported();
    }

    /**
     * @brief Updates or removes the application’s current-user login registration.
     * @param enabled Whether the requested setting should be enabled.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult SetLoginStartup(bool enabled) const override {
        if (@available(macOS 13.0, *)) {
            @autoreleasepool {
                std::lock_guard lock(startup_mutex);
                const auto      current = GetLoginStartup();
                if (const auto* error = std::get_if<Error>(&current)) {
                    return *error;
                }
                if (enabled == (std::get<StartupState>(current) != StartupState::DISABLED)) {
                    return std::monostate{};
                }
                NSError*      error   = nil;
                SMAppService* service = SMAppService.mainAppService;
                const bool    success = enabled ? [service registerAndReturnError:&error]
                                                : [service unregisterAndReturnError:&error];
                if (!success) {
                    const char* description = error.localizedDescription.UTF8String;
                    return Error{
                        ErrorCode::SYSTEM_ERROR,
                        description ? description : "Login item update failed"};
                }
                return std::monostate{};
            }
        }
        return Unsupported();
    }

private:

    /**
     * @brief Asks NSWorkspace to open an already validated URL in the system handler.
     * @param url Validated destination URL supplied by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    static ActionResult OpenUrl(NSURL* url) {
        if (!url) {
            return Error{ErrorCode::INVALID_ARGUMENT, "Invalid URL"};
        }
        if (![NSWorkspace.sharedWorkspace openURL:url]) {
            return Unavailable("macOS could not open the URL");
        }
        return std::monostate{};
    }

    /**
     * @brief Submits a validated URL through the target’s native open mechanism.
     * @param url Validated destination URL supplied by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenWebPageImpl(std::string_view url) const override {
        @autoreleasepool {
            NSString* address = AppleString(url);
            if (!address) {
                return Error{ErrorCode::INVALID_ARGUMENT, "Invalid UTF-8 URL"};
            }
            return OpenUrl([NSURL URLWithString:address]);
        }
    }

    /**
     * @brief Opens or reveals the validated path through the system file handler.
     * @param path Local filesystem path for this operation.
     * @param reveal Whether to select the path in the file manager.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenPathImpl(const std::filesystem::path& path, bool reveal) const override {
        @autoreleasepool {
            NSURL* url = [NSURL fileURLWithFileSystemRepresentation:path.c_str()
                                                        isDirectory:NO
                                                      relativeToURL:nil];
            if (!url) {
                return Error{ErrorCode::INVALID_ARGUMENT, "Invalid file path"};
            }
            if (reveal) {
                [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[ url ]];
                return std::monostate{};
            }
            return OpenUrl(url);
        }
    }

    /**
     * @brief Enumerates native process records and compares the requested exact identifier.
     * @param match Strategy used to compare process identifiers.
     * @return The reported process state or an error querying it.
     * @param value Validated exact identifier, absolute path, or process name.
     */
    Result<RunningState> FindProcessImpl(ProcessMatch match, std::string_view value)
        const override {
        if (match == ProcessMatch::APPLICATION_ID) {
            @autoreleasepool {
                NSString* identifier = AppleString(value);
                if (!identifier) {
                    return Error{ErrorCode::INVALID_ARGUMENT, "Invalid application identifier"};
                }
                NSArray* apps =
                    [NSRunningApplication runningApplicationsWithBundleIdentifier:identifier];
                return apps.count ? RunningState::RUNNING : RunningState::NOT_RUNNING;
            }
        }
        if (match != ProcessMatch::EXECUTABLE_PATH && match != ProcessMatch::PROCESS_NAME) {
            return Unsupported();
        }
        const bool by_path = match == ProcessMatch::EXECUTABLE_PATH;
        if (by_path && !std::filesystem::path(value).is_absolute()) {
            return Error{ErrorCode::INVALID_ARGUMENT, "An absolute executable path is required"};
        }
        const int required = proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
        if (required <= 0) {
            return RunningState::UNKNOWN;
        }
        std::vector<pid_t> pids(required / sizeof(pid_t) + 128);
        const auto         capacity = static_cast<int>(pids.size() * sizeof(pid_t));
        const int          count    = proc_listpids(PROC_ALL_PIDS, 0, pids.data(), capacity);
        if (count <= 0) {
            return RunningState::UNKNOWN;
        }
        bool            incomplete = count == capacity;
        std::error_code ignored;
        const auto      canonical =
            by_path ? std::filesystem::weakly_canonical(value, ignored) : std::filesystem::path();
        for (std::size_t i = 0; i < count / sizeof(pid_t); ++i) {
            const auto pid = pids[i];
            if (pid <= 0) {
                continue;
            }
            char name[PROC_PIDPATHINFO_MAXSIZE]{};
            errno            = 0;
            const int length = by_path ? proc_pidpath(pid, name, sizeof(name))
                                       : proc_name(pid, name, sizeof(name));
            if (length <= 0) {
                incomplete |= errno == EPERM || errno == EACCES;
                continue;
            }
            if (value == name || (!canonical.empty() && canonical == name)) {
                return RunningState::RUNNING;
            }
        }
        return incomplete ? RunningState::UNKNOWN : RunningState::NOT_RUNNING;
    }

    BackendOptions options_;
};

}  // namespace

/**
 * @brief Checks the supported Launch Services and AppKit file selection modes.
 * @param mode Explicit application or system chooser mode.
 * @return Availability of application lookup or the native application picker.
 */
Availability Internal::QueryNativeFileOpen(FileOpenMode mode) {
    if (mode == FileOpenMode::CHOOSE_APPLICATION) {
        if (@available(macOS 11.0, *)) {
            return NSThread.isMainThread && NSApp ? Availability::AVAILABLE
                                                  : Availability::UNAVAILABLE;
        }
    } else if (@available(macOS 10.15, *)) {
        return Availability::AVAILABLE;
    }
    return Availability::UNSUPPORTED;
}

/**
 * @brief Opens a file in an application resolved by bundle ID or selected in AppKit.
 * @param path Validated absolute path to a regular file.
 * @param options Handler selection and bundle identifier.
 * @return Submission acceptance, cancellation, or a portable launch error.
 */
ActionResult Internal::OpenNativeFile(
    const std::filesystem::path& path,
    const FileOpenOptions&       options) {
    @autoreleasepool {
        if (@available(macOS 10.15, *)) {
            NSWorkspace* workspace   = NSWorkspace.sharedWorkspace;
            NSURL*       application = nil;
            if (options.mode_ == FileOpenMode::CHOOSE_APPLICATION) {
                if (@available(macOS 11.0, *)) {
                    if (!NSThread.isMainThread || !NSApp) {
                        return Unavailable(
                            "The application picker requires the AppKit main thread");
                    }
                    NSOpenPanel* picker                    = NSOpenPanel.openPanel;
                    picker.allowedContentTypes             = @[ UTTypeApplicationBundle ];
                    picker.treatsFilePackagesAsDirectories = NO;
                    picker.directoryURL = [NSURL fileURLWithPath:@"/Applications" isDirectory:YES];
                    if ([picker runModal] != NSModalResponseOK) {
                        return Error{ErrorCode::CANCELLED, "Application selection was cancelled"};
                    }
                    application = picker.URL;
                } else {
                    return Unsupported();
                }
            } else {
                application = [workspace
                    URLForApplicationWithBundleIdentifier:AppleString(options.application_id_)];
            }
            if (!application) {
                return Unavailable("The requested macOS application is not installed");
            }
            NSURL* document = [NSURL fileURLWithFileSystemRepresentation:path.c_str()
                                                             isDirectory:NO
                                                           relativeToURL:nil];
            // NSWorkspace completes on a concurrent queue. Keep command-line callers alive until
            // Launch Services accepts the document or the bounded wait expires.
            dispatch_semaphore_t completed = dispatch_semaphore_create(0);
            __block NSError*     failure   = nil;
            __block bool         launched  = false;
            [workspace openURLs:@[ document ]
                withApplicationAtURL:application
                       configuration:NSWorkspaceOpenConfiguration.configuration
                   completionHandler:^(NSRunningApplication* app, NSError* error) {
                     failure  = error;
                     launched = app != nil;
                     dispatch_semaphore_signal(completed);
                   }];
            if (dispatch_semaphore_wait(
                    completed, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) != 0) {
                return Unavailable("Launch Services did not respond in time");
            }
            if (launched && !failure) {
                return std::monostate{};
            }
            if ([failure.domain isEqualToString:NSCocoaErrorDomain]) {
                if (failure.code == NSUserCancelledError) {
                    return Error{ErrorCode::CANCELLED, "Opening the file was cancelled"};
                }
                if (failure.code == NSFileReadNoPermissionError) {
                    return Error{ErrorCode::PERMISSION_DENIED, "macOS denied access to the file"};
                }
            }
            return Unavailable(
                "Launch Services could not open the document in the requested application");
        }
        return Unsupported();
    }
}

/**
 * @brief Creates an independent adapter for the current operating system.
 * @param options Application identity and startup configuration.
 * @return The caller-owned backend.
 */
std::unique_ptr<Backend> CreateBackend(BackendOptions options) {
    return std::make_unique<MacBackend>(std::move(options));
}

}  // namespace XOS::Platform
