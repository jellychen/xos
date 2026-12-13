/**
 * @file foreground-smp.h
 * @brief ARMv7 secondary translation setup.
 */

#ifndef MINIOS_ARCH_ARM_COMMON_FOREGROUND_SMP_H
#define MINIOS_ARCH_ARM_COMMON_FOREGROUND_SMP_H

#include "arch/foreground-smp.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Activate this CPU's identity and user mappings.
 */
void ActivateForegroundTables() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
