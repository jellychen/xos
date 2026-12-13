/**
 * @file signal-stack.h
 * @brief Native POSIX signal alternate-stack type.
 */

#ifndef MINIOS_USER_SIGNAL_STACK_H
#define MINIOS_USER_SIGNAL_STACK_H

#include <stddef.h>

/**
 * @brief Writable user stack reserved for handlers with SA_ONSTACK.
 */
typedef struct minios_stack {
    /**
     * @brief Base address of the caller-provided alternate stack.
     */
    void* ss_sp;

    /**
     * @brief Configuration and current activation flags.
     */
    int ss_flags;

    /**
     * @brief Usable stack extent in bytes.
     */
    size_t ss_size;
} stack_t;

#endif
