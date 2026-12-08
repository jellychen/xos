/**
 * @file status-kind.h
 * @brief Names the supported system status topics, operations, and states.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_STATUS_KIND_H
#define NXR_PLATFORM_BACKEND_STATUS_STATUS_KIND_H

namespace XOS::Platform {

/**
 * @brief Selects an observable system state.
 */
enum class StatusTopic {
    /**
     * @brief Visible system trash.
     */
    TRASH,

    /**
     * @brief Battery, adapter and charge state.
     */
    POWER,

    /**
     * @brief Clock and time zone.
     */
    CLOCK,

    /**
     * @brief The local Bluetooth adapter.
     */
    BLUETOOTH,

    /**
     * @brief The default audio output.
     */
    AUDIO,

    /**
     * @brief The current Wi-Fi interface.
     */
    WIFI,

    /**
     * @brief The supported display brightness.
     */
    DISPLAY,

    /**
     * @brief Calendar and reminders store access.
     */
    CALENDAR,

    /**
     * @brief Global pointer location in the current desktop session.
     */
    POINTER,

    /**
     * @brief Revision of the system clipboard.
     */
    CLIPBOARD,

    /**
     * @brief List of USB devices visible in the current session.
     */
    USB,

    /**
     * @brief Headphone and microphone endpoints and their connection state.
     */
    AUDIO_DEVICES,

    /** @brief Cameras visible to the native capture provider. */
    CAMERAS,

    /** @brief Attached keyboards, mice, touchpads and game controllers. */
    INPUT_DEVICES,

    /**
     * @brief Local network interfaces and their currently assigned addresses.
     */
    NETWORK_INTERFACES,

    /**
     * @brief Selected keyboard input source or input method.
     */
    INPUT_METHOD,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Trash     = TRASH,
    Power     = POWER,
    Clock     = CLOCK,
    Bluetooth = BLUETOOTH,
    Audio     = AUDIO,
    Wifi      = WIFI,
    Display   = DISPLAY,
    /// @}
};

/**
 * @brief Distinguishes a snapshot from a subscription.
 */
enum class StatusOperation {
    /**
     * @brief Read the current snapshot.
     */
    READ,

    /**
     * @brief Observe changes after a snapshot.
     */
    SUBSCRIBE,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Read      = READ,
    Subscribe = SUBSCRIBE,
    /// @}
};

/**
 * @brief Indicates how a status subscription detects changes.
 */
enum class ObservationSource {
    /**
     * @brief Periodic snapshot reads.
     */
    SAMPLED,

    /**
     * @brief An operating-system notification.
     */
    NATIVE,

    /**
     * @brief Native notifications with periodic reads for incomplete event coverage.
     */
    NATIVE_AND_SAMPLED,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Sampled = SAMPLED,
    /// @}
};

/**
 * @brief Selects a supported state change.
 */
enum class SystemControl {
    /**
     * @brief Request Bluetooth power on.
     */
    ENABLE_BLUETOOTH,

    /**
     * @brief Request Bluetooth power off.
     */
    DISABLE_BLUETOOTH,

    /**
     * @brief Ask the operating system for Bluetooth access.
     */
    REQUEST_BLUETOOTH_ACCESS,

    /**
     * @brief Change output volume.
     */
    OUTPUT_VOLUME,

    /**
     * @brief Change output mute.
     */
    OUTPUT_MUTE,

    /**
     * @brief Change the supported display brightness.
     */
    BRIGHTNESS,

    /**
     * @brief Ask for native global pointer observation permission.
     */
    REQUEST_POINTER_ACCESS,

    /**
     * @brief Write plain text to the system clipboard.
     */
    CLIPBOARD_TEXT,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    EnableBluetooth        = ENABLE_BLUETOOTH,
    DisableBluetooth       = DISABLE_BLUETOOTH,
    RequestBluetoothAccess = REQUEST_BLUETOOTH_ACCESS,
    OutputVolume           = OUTPUT_VOLUME,
    OutputMute             = OUTPUT_MUTE,
    Brightness             = BRIGHTNESS,
    /// @}
};

/**
 * @brief Reports whether the observed trash scope contains items.
 */
enum class TrashState {
    /**
     * @brief The observed scope is empty.
     */
    EMPTY,

    /**
     * @brief At least one item is visible.
     */
    NON_EMPTY,

    /**
     * @brief Emptiness cannot be determined.
     */
    UNKNOWN,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Empty    = EMPTY,
    NonEmpty = NON_EMPTY,
    Unknown  = UNKNOWN,
    /// @}
};

/**
 * @brief Identifies the portion of the trash visible to the backend.
 */
enum class TrashScope {
    /**
     * @brief The current desktop user across supported volumes.
     */
    DESKTOP_USER,

    /**
     * @brief Only the current user’s home volume.
     */
    HOME_VOLUME,

    /**
     * @brief Only media visible to the app.
     */
    VISIBLE_MEDIA,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    DesktopUser  = DESKTOP_USER,
    HomeVolume   = HOME_VOLUME,
    VisibleMedia = VISIBLE_MEDIA,
    /// @}
};

/**
 * @brief Identifies the source of power reported by the operating system.
 */
enum class PowerSource {
    /**
     * @brief Source is unknown.
     */
    UNKNOWN,

    /**
     * @brief An internal battery.
     */
    BATTERY,

    /**
     * @brief An AC adapter.
     */
    AC,

    /**
     * @brief USB power.
     */
    USB,

    /**
     * @brief Wireless charging.
     */
    WIRELESS,

    /**
     * @brief An uninterruptible power supply.
     */
    UPS,

    /**
     * @brief Another identified source.
     */
    OTHER,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Unknown  = UNKNOWN,
    Battery  = BATTERY,
    Wireless = WIRELESS,
    Other    = OTHER,
    /// @}
};

/**
 * @brief Describes battery charging independently of external power.
 */
enum class ChargeState {
    /**
     * @brief Status is unknown.
     */
    UNKNOWN,

    /**
     * @brief The battery is charging.
     */
    CHARGING,

    /**
     * @brief The battery is discharging.
     */
    DISCHARGING,

    /**
     * @brief The battery is not charging.
     */
    NOT_CHARGING,

    /**
     * @brief The battery is fully charged.
     */
    FULL,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Unknown     = UNKNOWN,
    Charging    = CHARGING,
    Discharging = DISCHARGING,
    NotCharging = NOT_CHARGING,
    Full        = FULL,
    /// @}
};

/**
 * @brief Describes the local adapter transition state.
 */
enum class BluetoothState {
    /**
     * @brief State is unknown.
     */
    UNKNOWN,

    /**
     * @brief The adapter is unavailable.
     */
    UNAVAILABLE,

    /**
     * @brief The adapter is off.
     */
    OFF,

    /**
     * @brief The adapter is powering on.
     */
    TURNING_ON,

    /**
     * @brief The adapter is on.
     */
    ON,

    /**
     * @brief The adapter is powering off.
     */
    TURNING_OFF,
    /**
     * @brief The operating system reports that no suitable adapter is present.
     */
    NOT_PRESENT,
    /**
     * @brief Only Bluetooth Low Energy remains available while the main switch is off.
     */
    LOW_ENERGY_ONLY,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Unknown     = UNKNOWN,
    Unavailable = UNAVAILABLE,
    Off         = OFF,
    TurningOn   = TURNING_ON,
    On          = ON,
    TurningOff  = TURNING_OFF,
    /// @}
};

/**
 * @brief Explains why a subscription delivered an event.
 */
enum class StatusEventReason {
    /**
     * @brief The first observation.
     */
    INITIAL,

    /**
     * @brief The snapshot changed or the OS reported a clock adjustment.
     */
    CHANGED,

    /**
     * @brief The OS invalidated data without exposing its changed contents.
     */
    INVALIDATED,

    /**
     * @brief The subscription changed observation sources.
     */
    SOURCE_CHANGED
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_STATUS_KIND_H
