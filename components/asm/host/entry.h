/**
 * @file entry.h
 * @brief Allocates per-invocation storage for extended typed entries.
 */

#ifndef XOS_ASM_HOST_ENTRY_H
#define XOS_ASM_HOST_ENTRY_H

#include "value.h"

namespace XOS::ASM::Detail {

/**
 * @brief Adapts an extended native entry to a typed C++ return value.
 */
template <typename R>
struct Entry {
    /**
     * @brief Fixed signature selected once for the required temporary space.
     */
    using Runner = R (*)(NativeFunction*, Word*) noexcept;

    /**
     * @brief Supplies independent stack storage for recursive and concurrent calls.
     * @param entry Borrowed executable function.
     * @param inputs Private writable argument words for this invocation.
     * @return Decoded value copied before the workspace expires.
     */
    template <std::size_t Size>
    static R Run(NativeFunction* entry, Word* inputs) noexcept {
        /*
         * Lowering writes every live argument and result before use. Unused bytes
         * need no initialization, even when the workspace is rounded up.
         */
        Word       workspace[Size];
        const auto result =
            entry(reinterpret_cast<Word>(inputs), reinterpret_cast<Word>(workspace), 0, 0);
        if constexpr (!std::is_void_v<R>) {
            return FromWord<R>(result);
        }
    }

    /**
     * @brief Chooses the smallest power-of-two stack frame at compilation time.
     * @param words Maximum simultaneously live word count.
     * @return Typed runner, or null for an unrepresentable request.
     */
    template <std::size_t Size = 1>
    [[nodiscard]] static constexpr Runner Select(std::size_t words) noexcept {
        if (words <= Size) {
            return &Run<Size>;
        }
        if constexpr (Size < kWorkspaceLimit) {
            return Select<Size * 2>(words);
        }
        return nullptr;
    }
};

}

#endif
