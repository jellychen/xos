/**
 * @file backend-kind.h
 * @brief Names the operating-system capabilities and actions.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_BACKEND_KIND_H
#define NXR_PLATFORM_BACKEND_SYSTEM_BACKEND_KIND_H

namespace XOS::Platform {

// Android's CMake toolchain defines ANDROID. Keep the old enumerator usable without that macro.
#pragma push_macro("ANDROID")
#undef ANDROID

/**
 * @brief Identifies the native operating system selected by the backend.
 */
enum class OperatingSystem {
    /**
     * @brief Target could not be identified.
     */
    UNKNOWN,
    /**
     * @brief Microsoft Windows.
     */
    WINDOWS,
    /**
     * @brief Apple macOS.
     */
    MACOS,
    /**
     * @brief Linux desktop or server.
     */
    LINUX,
    /**
     * @brief Android.
     */
    ANDROID_OS,
    /**
     * @brief Apple iOS and iPadOS, which share the iOS backend.
     */
    IOS,
    /**
     * @brief HarmonyOS native target.
     */
    HARMONYOS,
    /**
     * @brief Apple watchOS.
     */
    WATCHOS,
    /**
     * @brief Wear OS or an Android runtime declaring the watch hardware feature.
     */
    WEAR_OS,
    /**
     * @brief HarmonyOS on a wearable exposing the native application runtime.
     */
    HARMONYOS_WEARABLE,
    /**
     * @brief Apple visionOS.
     */
    VISIONOS,
    /**
     * @brief Apple tvOS.
     */
    TVOS,
    /**
     * @brief FreeBSD.
     */
    FREEBSD,
    /**
     * @brief OpenBSD.
     */
    OPENBSD,
    /**
     * @brief NetBSD.
     */
    NETBSD,
    /**
     * @brief DragonFly BSD.
     */
    DRAGONFLY_BSD,
    /**
     * @brief Solaris or illumos reporting the SunOS kernel.
     */
    SUNOS,
    /**
     * @brief IBM AIX.
     */
    AIX,
    /**
     * @brief Haiku.
     */
    HAIKU,
    /**
     * @brief QNX Neutrino.
     */
    QNX,
    /**
     * @brief Emscripten JavaScript or WebAssembly runtime.
     */
    EMSCRIPTEN_RUNTIME,
    /**
     * @brief WebAssembly System Interface runtime.
     */
    WASI,
    /**
     * @brief Cygwin's POSIX runtime on Windows.
     */
    CYGWIN_OS,
    /**
     * @brief BSD without a more specific kernel identifier. BSD itself can be a system macro.
     */
    BSD_OS,
    /**
     * @brief Portable C++ backend with no recognized native operating system.
     */
    GENERIC,

    /**
     * @name Product names sharing a runtime and the same capability contract
     */
    /// @{
    IPADOS      = IOS,
    OPENHARMONY = HARMONYOS,
    SOLARIS     = SUNOS,
    /// @}

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Unknown   = UNKNOWN,
    Windows   = WINDOWS,
    MacOS     = MACOS,
    Linux     = LINUX,
    ANDROID   = ANDROID_OS,
    Android   = ANDROID_OS,
    HarmonyOS = HARMONYOS,
#if !defined(EMSCRIPTEN)
    EMSCRIPTEN = EMSCRIPTEN_RUNTIME,
#endif
    /// @}
};

#pragma pop_macro("ANDROID")

/**
 * @brief Selects a portable system operation for capability queries.
 */
enum class Capability {
    /**
     * @brief Read operating-system and processor information.
     */
    SYSTEM_INFO,
    /**
     * @brief Read physical memory information.
     */
    MEMORY_INFO,
    /**
     * @brief Read volume storage capacity.
     */
    STORAGE_INFO,
    /**
     * @brief Open an HTTP or HTTPS address with the system handler.
     */
    OPEN_WEB_PAGE,
    /**
     * @brief Open a local filesystem path.
     */
    OPEN_PATH,
    /**
     * @brief Reveal a local path with the system file manager.
     */
    REVEAL_PATH,
    /**
     * @brief Read or change startup registration.
     */
    LOGIN_STARTUP,
    /**
     * @brief Register a specific system-wide keyboard shortcut.
     */
    GLOBAL_SHORTCUT,
    /**
     * @brief Publish an item in the operating system tray or menu bar.
     */
    SYSTEM_TRAY,
    /**
     * @brief Observe filesystem changes in a readable local directory.
     */
    FILE_WATCH,

    /**
     * @brief Enumerate processes and inspect individual process metadata.
     */
    PROCESS_LIST,

    /**
     * @brief Acquire an exclusive lock for the current application data directory.
     */
    SINGLE_INSTANCE,

    /**
     * @brief Read variables from the current process environment.
     */
    ENVIRONMENT_VARIABLES,

    /**
     * @brief Observe keyboard and mouse events in the active desktop session.
     */
    GLOBAL_INPUT,

    /**
     * @brief Enumerate filesystem volumes and their mount points.
     */
    STORAGE_VOLUMES,

    /**
     * @brief Create a launch shortcut on the desktop or home screen.
     */
    DESKTOP_SHORTCUT,
    /**
     * @brief Check whether a named desktop or home screen shortcut exists.
     */
    DESKTOP_SHORTCUT_QUERY,
    /**
     * @brief Open a regular local file in a named, registered application.
     */
    OPEN_FILE_WITH_APPLICATION,
    /**
     * @brief Display the system application chooser for a regular local file.
     */
    CHOOSE_FILE_APPLICATION,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    SystemInfo   = SYSTEM_INFO,
    MemoryInfo   = MEMORY_INFO,
    StorageInfo  = STORAGE_INFO,
    OpenWebPage  = OPEN_WEB_PAGE,
    OpenPath     = OPEN_PATH,
    RevealPath   = REVEAL_PATH,
    LoginStartup = LOGIN_STARTUP,
    /// @}
};
/**
 * @brief Selects a system-defined user directory or an application storage location.
 */
enum class Directory {
    /**
     * @brief Temporary directory.
     */
    TEMPORARY,
    /**
     * @brief Application cache directory.
     */
    CACHE,
    /**
     * @brief Application configuration directory.
     */
    CONFIGURATION,
    /**
     * @brief Application data directory.
     */
    DATA,
    /**
     * @brief Current user's home or the current application's home on sandboxed systems.
     */
    HOME,
    /**
     * @brief The user's downloads folder.
     */
    DOWNLOADS,
    /**
     * @brief The user's desktop folder.
     */
    DESKTOP,
    /**
     * @brief The user's or sandboxed application's documents folder.
     */
    DOCUMENTS,
    /**
     * @brief The user's pictures folder.
     */
    PICTURES,
    /**
     * @brief The user's music folder.
     */
    MUSIC,
    /**
     * @brief The user's videos or movies folder.
     */
    VIDEOS,
    /**
     * @brief The public sharing folder exposed by the system.
     */
    PUBLIC_SHARE,
    /**
     * @brief The user's document templates folder.
     */
    TEMPLATES,
    /**
     * @brief The user or sandbox base for local application data.
     */
    LOCAL_APP_DATA,
    /**
     * @brief The user's roaming application data base, where the system provides one.
     */
    ROAMING_APP_DATA,
    /**
     * @brief The system application data base shared by users, subject to permissions.
     */
    SHARED_APP_DATA,
    /**
     * @brief Per-application persistent state directory on systems with a state convention.
     */
    STATE,
    /**
     * @brief The current user's session-scoped runtime directory.
     */
    RUNTIME,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Temporary     = TEMPORARY,
    Cache         = CACHE,
    Configuration = CONFIGURATION,
    Data          = DATA,
    /// @}
};
/**
 * @brief Identifies a settings destination when the platform exposes one.
 */
enum class SettingsPage {
    /**
     * @brief Settings home.
     */
    HOME,
    /**
     * @brief System information.
     */
    ABOUT,
    /**
     * @brief Display settings.
     */
    DISPLAY,
    /**
     * @brief Sound settings.
     */
    SOUND,
    /**
     * @brief Storage settings.
     */
    STORAGE,
    /**
     * @brief Wi-Fi settings.
     */
    WIFI,
    /**
     * @brief Bluetooth settings.
     */
    BLUETOOTH,
    /**
     * @brief Installed application settings.
     */
    APPS,
    /**
     * @brief Settings for this application.
     */
    THIS_APP,
    /**
     * @brief Date and time settings.
     */
    DATE_TIME,
    /**
     * @brief Battery and power settings.
     */
    BATTERY,
    /**
     * @brief Authorization for modifying system settings.
     */
    WRITE_SYSTEM_SETTINGS,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Home                = HOME,
    About               = ABOUT,
    Display             = DISPLAY,
    Sound               = SOUND,
    Storage             = STORAGE,
    WiFi                = WIFI,
    Bluetooth           = BLUETOOTH,
    Apps                = APPS,
    ThisApp             = THIS_APP,
    DateTime            = DATE_TIME,
    Battery             = BATTERY,
    WriteSystemSettings = WRITE_SYSTEM_SETTINGS,
    /// @}
};
/**
 * @brief Selects a system or session action.
 */
enum class PowerAction {
    /**
     * @brief Power off the operating system.
     */
    SHUTDOWN,
    /**
     * @brief Restart the operating system.
     */
    RESTART,
    /**
     * @brief Suspend the system.
     */
    SLEEP,
    /**
     * @brief Lock the current session.
     */
    LOCK,
    /**
     * @brief Log out of the current session.
     */
    LOG_OUT,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Shutdown = SHUTDOWN,
    Restart  = RESTART,
    Sleep    = SLEEP,
    Lock     = LOCK,
    LogOut   = LOG_OUT,
    /// @}
};
/**
 * @brief Selects how a running process is identified.
 */
enum class ProcessMatch {
    /**
     * @brief Exact native application identifier.
     */
    APPLICATION_ID,
    /**
     * @brief Exact absolute executable path.
     */
    EXECUTABLE_PATH,
    /**
     * @brief Exact process name.
     */
    PROCESS_NAME,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    ApplicationId  = APPLICATION_ID,
    ExecutablePath = EXECUTABLE_PATH,
    ProcessName    = PROCESS_NAME,
    /// @}
};
/**
 * @brief Reports what a process query established.
 */
enum class RunningState {
    /**
     * @brief A matching process was found.
     */
    RUNNING,
    /**
     * @brief No matching process was found.
     */
    NOT_RUNNING,
    /**
     * @brief The backend could not establish whether a process matched.
     */
    UNKNOWN,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Running    = RUNNING,
    NotRunning = NOT_RUNNING,
    Unknown    = UNKNOWN,
    /// @}
};

// WinNet exposes REGISTERED as a macro. Preserve it for callers of the Windows SDK.
#pragma push_macro("REGISTERED")
#undef REGISTERED

/**
 * @brief Describes the current application's registration for user login startup.
 */
enum class StartupState {
    /**
     * @brief Startup registration is disabled.
     */
    DISABLED,
    /**
     * @brief The operating system reports startup as enabled.
     */
    ENABLED,
    /**
     * @brief A startup entry exists; final launch may depend on the host.
     */
    REGISTERED,
    /**
     * @brief The registration is waiting for operating-system approval.
     */
    AWAITING_APPROVAL,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Disabled         = DISABLED,
    Enabled          = ENABLED,
    Registered       = REGISTERED,
    AwaitingApproval = AWAITING_APPROVAL,
    /// @}
};

#pragma pop_macro("REGISTERED")

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_BACKEND_KIND_H
