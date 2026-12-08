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
    void*  ss_sp;
    int    ss_flags;
    size_t ss_size;
} stack_t;

#endif
