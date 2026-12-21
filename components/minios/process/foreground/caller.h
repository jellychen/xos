/**
 * @file caller.h
 * @brief Borrowed process state for shared device operations.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_CALLER_H
#define MINIOS_PROCESS_FOREGROUND_CALLER_H

#include "process/descriptor-table.h"
#include "process/foreground/address-space.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Borrowed process view used only while the foreground trap owner runs.
 */
struct Process {
    /**
     * @brief Active table, including inherited and duplicated descriptions.
     */
    DescriptorTable& descriptors_;

    /**
     * @brief Access to the currently installed user image.
     */
    AddressSpace space_{};

    /**
     * @brief Process identifier for controlling terminal acquisition.
     */
    unsigned id_ = 0;

    /**
     * @brief Session associated with the active descriptor table.
     */
    unsigned session_ = 0;

    /**
     * @brief Process group used for terminal access checks.
     */
    unsigned group_ = 0;
};

}  // namespace XOS::MiniOS::Detail

#endif
