/**
 * @file spawn-attributes.h
 * @brief C-compatible POSIX spawn attributes copied from user memory.
 */

#ifndef MINIOS_ABI_SPAWN_ATTRIBUTES_H
#define MINIOS_ABI_SPAWN_ATTRIBUTES_H

#include <stdint.h>

#define MINIOS_SPAWN_RESET_IDS 0x01
#define MINIOS_SPAWN_SET_GROUP 0x02
#define MINIOS_SPAWN_SET_DEFAULT 0x04
#define MINIOS_SPAWN_SET_MASK 0x08
#define MINIOS_SPAWN_SET_SCHED_PARAM 0x10
#define MINIOS_SPAWN_SET_SCHED_POLICY 0x20
#define MINIOS_SPAWN_SET_SESSION 0x80

#define MINIOS_SPAWN_SCHED_FLAGS (MINIOS_SPAWN_SET_SCHED_PARAM | MINIOS_SPAWN_SET_SCHED_POLICY)
#define MINIOS_SPAWN_VALID_FLAGS                                                  \
    (MINIOS_SPAWN_RESET_IDS | MINIOS_SPAWN_SET_GROUP | MINIOS_SPAWN_SET_DEFAULT | \
     MINIOS_SPAWN_SET_MASK | MINIOS_SPAWN_SET_SESSION | MINIOS_SPAWN_SCHED_FLAGS)

/**
 * @brief Attributes applied before a spawned image can execute.
 */
struct MiniOSSpawnAttributes {
    /**
     * @brief Selected default signal dispositions and initial blocked signals.
     */
    uint64_t defaults_;

    /**
     * @brief Signal mask applied when requested by spawn flags.
     */
    uint64_t mask_;

    /**
     * @brief Requested process group, with zero meaning the child's own process ID.
     */
    int group_;

    /**
     * @brief Attribute fields to apply to the child.
     */
    unsigned flags_;

    /**
     * @brief Scheduling extension after the original spawn syscall record.
     */
    int sched_policy_;

    /**
     * @brief Requested scheduling priority for the child.
     */
    int sched_priority_;
};

#endif
