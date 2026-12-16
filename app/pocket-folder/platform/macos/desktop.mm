/**
 * @file desktop.mm
 * @brief Uses AppKit title bars, native profile directories and workspace actions.
 */

#include "../runtime.h"
#include <AppKit/AppKit.h>
#include <ServiceManagement/ServiceManagement.h>

namespace XOS::PocketFolder::Platform {

/**
 * @brief Query installed physical memory for the per-disk automatic cache policy.
 * @return Bytes of physical memory or zero when unavailable.
 */
std::uint64_t PhysicalMemory() noexcept {
    return NSProcessInfo.processInfo.physicalMemory;
}

/**
 * @brief Only offer login registration from the installed application bundle.
 * @return Actual service state, independent of the profile or open disk.
 */
LoginState LoginStatus() {
    if (@available(macOS 13.0, *)) {
        if (![NSBundle.mainBundle.bundleIdentifier isEqualToString:@"com.xos.pocketfolder"]) {
            return LoginState::UNAVAILABLE;
        }
        switch (SMAppService.mainAppService.status) {
        case SMAppServiceStatusEnabled:          return LoginState::ENABLED;
        case SMAppServiceStatusNotRegistered:    return LoginState::DISABLED;
        case SMAppServiceStatusRequiresApproval: return LoginState::APPROVAL;
        case SMAppServiceStatusNotFound:         return LoginState::UNAVAILABLE;
        }
    }
    return LoginState::UNAVAILABLE;
}

/**
 * @brief Keep changes in System Settings authoritative.
 * @param enabled Requested startup behavior.
 * @return True when macOS has accepted the request.
 */
bool SetLoginEnabled(bool enabled) {
    if (@available(macOS 13.0, *)) {
        const auto current = LoginStatus();
        if (current == LoginState::UNAVAILABLE || current == LoginState::APPROVAL) {
            return false;
        }
        if ((current == LoginState::ENABLED) == enabled) {
            return true;
        }
        SMAppService* service = SMAppService.mainAppService;
        return enabled ? [service registerAndReturnError:nil]
                       : [service unregisterAndReturnError:nil];
    }
    return false;
}

/**
 * @brief Let the user review an outstanding approval in System Settings.
 */
void ReviewLogin() {
    if (@available(macOS 13.0, *)) {
        if (LoginStatus() == LoginState::APPROVAL) {
            [SMAppService openSystemSettingsLoginItems];
        }
    }
}

/**
 * @brief Locate assets relative to the installed executable.
 * @return Directory containing the deployed assets.
 */
std::filesystem::path Assets() {
    if ([NSBundle.mainBundle.bundleIdentifier isEqualToString:@"com.xos.pocketfolder"]) {
        return std::filesystem::path(NSBundle.mainBundle.resourcePath.fileSystemRepresentation) /
               "assets";
    }
    return std::filesystem::path(NSBundle.mainBundle.executablePath.fileSystemRepresentation)
               .parent_path() /
           "assets";
}

/**
 * @brief Locate the per-user settings folder.
 * @return Absolute profile path, empty if unavailable.
 */
std::filesystem::path Profile() {
    return std::filesystem::path(NSHomeDirectory().fileSystemRepresentation) /
           "Library/Application Support/PocketFolder";
}

/**
 * @brief Locate the system desktop for one-click workspace access.
 * @return Desktop path or empty if unavailable.
 */
std::filesystem::path DesktopDirectory() {
    NSURL* url = [NSFileManager.defaultManager URLsForDirectory:NSDesktopDirectory
                                                      inDomains:NSUserDomainMask]
                     .firstObject;
    return url ? std::filesystem::path(url.fileSystemRepresentation) : std::filesystem::path{};
}

/**
 * @brief Select an initial supported language for a fresh profile.
 * @return Language identifier.
 */
std::string Language() {
    return [NSLocale.preferredLanguages.firstObject hasPrefix:@"zh"] ? "zh" : "en";
}

/**
 * @brief Configure platform decorations before opening a main window.
 * @param options Client size and native window flags.
 */
void Configure(UI::WindowOptions& options) {
    options.borderless_                   = false;
    options.extend_content_into_titlebar_ = true;
    options.titlebar_button_center_       = 23;
    NSApp.appearance                      = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    const auto path                       = Assets() / "images/pocket-folder.png";
    NSImage*   icon =
        [[NSImage alloc] initWithContentsOfFile:[NSString stringWithUTF8String:path.c_str()]];
    if (icon) {
        NSApp.applicationIconImage = icon;
    }
}

/**
 * @brief Raise a live owner or its current modal child.
 * @param window Target native window.
 */
void Raise(UI::Window& window) {
    [NSApp unhide:nil];
    for (NSWindow* item in NSApp.windows) {
        if (item.miniaturized) {
            [item deminiaturize:nil];
        }
    }
    (void)window.BringToTop();
    // Match the UI backend's initial foreground request for an explicit user launch.
    [NSApp activateIgnoringOtherApps:YES];
}

/**
 * @brief Hide the application while retaining the active tray menu.
 * @param window Main window.
 * @return True if the application remains accessible in the tray.
 */
bool HideToTray(UI::Window& window) {
    (void)window;
    [NSApp hide:nil];
    // AppKit can publish isHidden on a later event. Closing here would retire the
    // only window before the status item can bring it back.
    return true;
}

/**
 * @brief Show a mounted folder in the host file manager.
 * @param path UTF-8 directory path.
 * @return True when accepted by the shell.
 */
bool ShowFolder(const std::string& path) {
    NSString* folder = [NSString stringWithUTF8String:path.c_str()];
    return folder && [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:folder
                                                                     isDirectory:YES]];
}

}  // namespace XOS::PocketFolder::Platform
