/**
 * @file signal-value.h
 * @brief Payload shared by queued signals and notification requests.
 */

#ifndef MINIOS_USER_SIGNAL_VALUE_H
#define MINIOS_USER_SIGNAL_VALUE_H

/**
 * @brief POSIX value passed to a real-time signal recipient.
 */
union sigval {
    /**
     * @brief Integer form of the sender's value.
     */
    int sival_int;

    /**
     * @brief Pointer form of the sender's value.
     */
    void* sival_ptr;
};

#endif  // MINIOS_USER_SIGNAL_VALUE_H
