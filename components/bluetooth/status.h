/**
 * @file status.h
 * @brief Reports local Bluetooth adapter state.
 */

#ifndef XOS_IO_BLUETOOTH_STATUS_H
#define XOS_IO_BLUETOOTH_STATUS_H

namespace XOS::Bluetooth {

/**
 * @brief Indicates whether a local adapter is visible to the process.
 */
enum class Presence {
    /**
     * @brief The system has not supplied an answer.
     */
    UNKNOWN,
    /**
     * @brief A compatible adapter is visible.
     */
    PRESENT,
    /**
     * @brief The platform confirms that there is no compatible adapter.
     */
    ABSENT,
};

/**
 * @brief Indicates the observed power state of the adapter.
 */
enum class Power {
    /**
     * @brief The power state has not been reported.
     */
    UNKNOWN,
    /**
     * @brief The adapter is off.
     */
    OFF,
    /**
     * @brief The adapter is turning on.
     */
    TURNING_ON,
    /**
     * @brief The adapter is on.
     */
    ON,
    /**
     * @brief The adapter is turning off.
     */
    TURNING_OFF,
    /**
     * @brief Hardware or policy has disabled the adapter.
     */
    DISABLED,
};

/**
 * @brief Indicates the application's current Bluetooth authorization.
 */
enum class Access {
    /**
     * @brief Authorization is not known or has not yet been requested.
     */
    UNKNOWN,
    /**
     * @brief The OS currently permits Bluetooth access.
     */
    ALLOWED,
    /**
     * @brief The OS or user has denied Bluetooth access.
     */
    DENIED,
};

/**
 * @brief Reports local Bluetooth adapter state.
 */
struct AdapterStatus {
    /**
     * @brief Adapter availability as reported by the system.
     */
    Presence presence_ = Presence::UNKNOWN;
    /**
     * @brief Current adapter power state.
     */
    Power power_ = Power::UNKNOWN;
    /**
     * @brief Authorization visible to the current process.
     */
    Access access_ = Access::UNKNOWN;
};

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_STATUS_H
