/**
 * @file linger.h
 * @brief Public close-time socket option layout.
 */

#ifndef MINIOS_USER_SYS_LINGER_H
#define MINIOS_USER_SYS_LINGER_H

/**
 * @brief Policy and timeout for waiting on outstanding sends during close.
 */
struct linger {
    /**
     * @brief Nonzero requests a bounded wait.
     */
    int l_onoff;

    /**
     * @brief Requested wait in seconds.
     */
    int l_linger;
};

#endif
