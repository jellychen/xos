/**
 * @file tls-block.h
 * @brief Lazy dynamic TLS storage owned by a loaded module.
 */

#ifndef MINIOS_USER_TLS_BLOCK_H
#define MINIOS_USER_TLS_BLOCK_H

namespace XOS::MiniOS::Detail::Elf {

/**
 * @brief One aligned instance of a module's template for a live thread.
 */
struct TlsBlock {
    /**
     * @brief Next thread instance owned by this module.
     */
    TlsBlock* next_;

    /**
     * @brief Thread identity selecting this instance.
     */
    int* thread_pointer_;

    /**
     * @brief Aligned bytes initialized from the TLS template.
     */
    unsigned char* data_;
};

}  // namespace XOS::MiniOS::Detail::Elf

#endif
