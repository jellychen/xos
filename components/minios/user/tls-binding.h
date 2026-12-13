/**
 * @file tls-binding.h
 * @brief AArch64 TLSDESC argument storage kept by the importing library.
 */

#ifndef MINIOS_USER_TLS_BINDING_H
#define MINIOS_USER_TLS_BINDING_H

#include <stddef.h>

namespace XOS::MiniOS::Detail::Elf {

/**
 * @brief Relocation lifetime may be shorter than that of the defining module.
 */
template <typename Module>
struct TlsBinding {
    /**
     * @brief Next descriptor binding retained by the importer.
     */
    TlsBinding* next_;

    /**
     * @brief Module defining the thread-local symbol.
     */
    Module* owner_;

    /**
     * @brief Byte displacement within the module TLS block.
     */
    size_t offset_;
};

}  // namespace XOS::MiniOS::Detail::Elf

#endif
