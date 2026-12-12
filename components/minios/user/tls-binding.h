/**
 * @file tls-binding.h
 * @brief AArch64 TLSDESC argument storage kept by the importing library.
 */
#ifndef MINIOS_USER_TLS_BINDING_H
#define MINIOS_USER_TLS_BINDING_H

#include <stddef.h>

namespace XOS::MiniOS::Detail::Elf {

/** @brief Relocation lifetime may be shorter than that of the defining module. */
template <typename Module>
struct TlsBinding {
    TlsBinding* next_;
    Module*     owner_;
    size_t      offset_;
};

}  // namespace XOS::MiniOS::Detail::Elf
#endif
