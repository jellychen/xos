/**
 * @file locale-state.h
 * @brief Private locale selection and independent restartable states in native TLS.
 */

#ifndef MINIOS_USER_LOCALE_STATE_H
#define MINIOS_USER_LOCALE_STATE_H

#include "abi/syscall.h"
#include "user/include/errno.h"
#include "user/include/locale.h"
#include "user/include/mbstate.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Slots used only when a caller supplies no explicit conversion state.
 */
enum class ConversionSlot : unsigned {
    /**
     * @brief Single multibyte character.
     */
    CHARACTER,

    /**
     * @brief Length-only decoding.
     */
    LENGTH,

    /**
     * @brief Null-terminated byte string.
     */
    STRING,

    /**
     * @brief Bounded byte input.
     */
    BOUNDED,

    /**
     * @brief Decode one character into one or two UTF-16 units.
     */
    FROM_BYTES_16,

    /**
     * @brief Decode one character into a UTF-32 unit.
     */
    FROM_BYTES_32,

    /**
     * @brief Encode a possibly split UTF-16 pair.
     */
    TO_BYTES_16,

    /**
     * @brief Number of independent internal state machines.
     */
    COUNT
};

/**
 * @brief Zero-initialized state kept after the cleanup and thread-key pointers.
 */
struct LocaleState {
    /**
     * @brief Null follows the global locale. Explicit handles are borrowed.
     */
    locale_t selection_;

    /**
     * @brief Restorable mixed-category names for setlocale and getlocalename_l.
     */
    char names_[2][48];

    /**
     * @brief Per-function private states for calls with null state pointers.
     */
    mbstate_t states_[static_cast<unsigned>(ConversionSlot::COUNT)];
};

/**
 * @brief Accesses reserved stack-prefix storage without allocating a pthread key.
 * @return The caller's private locale data, initially all zeroes.
 */
[[nodiscard]] inline LocaleState& LocalLocale() noexcept {
    constexpr auto kOffset = Abi::kCleanupHeadOffset + 2 * sizeof(void*);
    static_assert(kOffset % alignof(LocaleState) == 0);
    static_assert(kOffset + sizeof(LocaleState) <= Abi::kThreadStorageOffset);
    return *reinterpret_cast<LocaleState*>(reinterpret_cast<uintptr_t>(MiniOSErrno()) + kOffset);
}

/**
 * @brief Tests the encoding of a locale object or the process default.
 * @param locale Explicit handle or LC_GLOBAL_LOCALE.
 * @return True only for the UTF-8 character category.
 */
[[nodiscard]] bool IsUtf8Locale(locale_t locale) noexcept;

/**
 * @brief Resolves the active encoding once per conversion.
 * @return True when a multibyte UTF-8 sequence can occur.
 */
[[nodiscard]] inline bool UsesUtf8() noexcept {
#if MINIOS_MODULE_utf8
    const auto locale = LocalLocale().selection_;
    return IsUtf8Locale(locale ? locale : LC_GLOBAL_LOCALE);
#else
    return false;
#endif
}

}  // namespace XOS::MiniOS::Detail

#endif
