/**
 * @file foreground-delivery.h
 * @brief User-visible callback arguments for the foreground architectures.
 */

#ifndef MINIOS_ABI_FOREGROUND_DELIVERY_H
#define MINIOS_ABI_FOREGROUND_DELIVERY_H

#include "user/include/signal-info.h"

namespace XOS::MiniOS::Abi {

/**
 * @brief The callback may inspect the context following this header but cannot modify kernel state.
 */
struct ForegroundDelivery {
    /**
     * @brief Original native callback address, including instruction-set selection bits.
     */
    uintptr_t handler_;

    /**
     * @brief Action flags that select the callback signature.
     */
    uintptr_t flags_;

    /**
     * @brief Source, cause and value of this occurrence.
     */
    siginfo_t info_;
};

}  // namespace XOS::MiniOS::Abi

#endif
