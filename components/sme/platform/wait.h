/**
 * @file wait.h
 * @brief Wait on a shared sequence using the target operating system.
 */

#ifndef XOS_SME_PLATFORM_WAIT_H
#define XOS_SME_PLATFORM_WAIT_H

#include "../types.h"

namespace XOS::Sme::Detail {

/**
 * @brief Let another runnable participant enter a short critical section.
 */
void Yield() noexcept;

}  // namespace XOS::Sme::Detail

#endif  // XOS_SME_PLATFORM_WAIT_H
