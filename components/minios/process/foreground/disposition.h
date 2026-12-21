/**
 * @file disposition.h
 * @brief Sparse per-process foreground signal dispositions.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_DISPOSITION_H
#define MINIOS_PROCESS_FOREGROUND_DISPOSITION_H

#include "abi/signal.h"

namespace XOS::MiniOS::Detail {

struct ForegroundBinding;

/**
 * @brief Owns only explicitly installed actions. Default dispositions require no allocation.
 */
struct ForegroundDisposition {
    /**
     * @brief First action in this process, accessed exclusively on the scheduler CPU.
     */
    ForegroundBinding* first_;

    /**
     * @brief Retrieves an independent copy that survives handler reset.
     * @param number Valid signal number.
     * @return Installed action or an all-zero default.
     */
    [[nodiscard]] Abi::SignalAction Get(unsigned number) const noexcept;

    /**
     * @brief Installs, replaces or removes an action.
     * @param number Valid signal number.
     * @param action Native disposition including the dispatcher address.
     * @return False on allocation failure with prior actions intact.
     */
    [[nodiscard]] bool Set(unsigned number, const Abi::SignalAction& action) noexcept;

    /**
     * @brief Copies inherited bindings into an unpublished child.
     * @param parent Source process.
     * @param clone True for fork, false for a new program that inherits only ignored signals.
     * @return True when all required entries were copied.
     */
    [[nodiscard]] bool Inherit(const ForegroundDisposition& parent, bool clone) noexcept;

    /**
     * @brief Releases old bindings, optionally retaining ignored signals after exec.
     * @param preserveIgnored Keep explicitly ignored signals except those in defaults.
     * @param defaults Signals explicitly reset by spawn attributes.
     */
    void Clear(bool preserveIgnored = false, uint64_t defaults = 0) noexcept;
};

}  // namespace XOS::MiniOS::Detail

#endif
