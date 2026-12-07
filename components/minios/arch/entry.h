/**
 * @file entry.h
 * @brief C ABI shared with the architecture startup and interrupt shims.
 */

#ifndef MINIOS_ARCH_ENTRY_H
#define MINIOS_ARCH_ENTRY_H

extern "C" {

/**
 * @brief Enters the shared kernel with a valid stack, zeroed BSS, and CPU IRQs masked.
 */
[[noreturn]] void MiniOSMain() noexcept;

/**
 * @brief Reports an unexpected CPU exception and halts with interrupts masked.
 */
[[noreturn]] void MiniOSFault() noexcept;

/**
 * @brief Disarms the UART receive interrupt and acknowledges it at the controller.
 */
void MiniOSConsoleInterrupt() noexcept;

/**
 * @brief Sleeps until an interrupt with CPU IRQs masked on entry and return.
 * @details External IRQs are delivered only inside this call. The handler may clobber
 * caller-saved registers, so the wait path must preserve only its own return address.
 */
void MiniOSWaitForInterrupt() noexcept;
}

#endif
