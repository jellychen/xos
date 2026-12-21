/**
 * @file format-arguments.h
 * @brief Variadic binary64 arguments for the freestanding PC soft-float ABI.
 */

#ifndef MINIOS_ARCH_X64_FORMAT_ARGUMENTS_H
#define MINIOS_ARCH_X64_FORMAT_ARGUMENTS_H

#include <stdarg.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Consumes a double in the integer argument class used without SSE and x87.
 * @details The compiler still expands va_arg(double) against a SIMD save area.
 * A word-sized fetch instead follows the caller from integer registers to stack slots.
 */
inline uint64_t ReadBinary64(va_list& arguments) noexcept {
    return va_arg(arguments, uint64_t);
}

}  // namespace XOS::MiniOS::Detail

#endif
