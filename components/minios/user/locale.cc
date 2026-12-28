/**
 * @file locale.cc
 * @brief Category snapshots for global and per-thread native locales.
 */

#include "user/include/locale.h"

#include "user/include/limits.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/locale-state.h"

/**
 * @brief Owned snapshot, mutable only when passed as newlocale's base.
 */
struct MiniOSLocale {
    /**
     * @brief One set bit for each category using C.UTF-8 instead of C.
     */
    unsigned mask_;

    /**
     * @brief Stable LC_ALL name valid until replacement or destruction.
     */
    char name_[48];
};

namespace {

using XOS::MiniOS::Detail::LocalLocale;

/*
 * Categories are committed together. Readers never need to acquire a lock
 * or allocate, including in a thread that has just returned from fork.
 */
constinit unsigned g_categories{};

/**
 * @brief Returns a snapshot for a validated locale descriptor.
 * @param locale Borrowed object or the process-wide selector.
 * @return Bitmask containing the selected UTF-8 categories.
 */
[[nodiscard]] unsigned Categories(locale_t locale) noexcept {
    return locale == LC_GLOBAL_LOCALE ? __atomic_load_n(&g_categories, __ATOMIC_ACQUIRE)
                                      : locale->mask_;
}

/**
 * @brief Maps one category to a stable canonical locale name.
 * @param mask Selected categories from one snapshot.
 * @param category Individual category from LC_COLLATE to LC_TIME.
 * @return Borrowed name of the selected category.
 */
[[nodiscard]] const char* Name(unsigned mask, int category) noexcept {
    return mask & (1U << category) ? "C.UTF-8" : "C";
}

/**
 * @brief Encodes a uniform name or a restorable six-part list in category order.
 * @param text Buffer large enough for all six names and their delimiters.
 * @param mask Selected UTF-8 categories.
 */
void Describe(char (&text)[48], unsigned mask) noexcept {
    if (mask == 0 || mask == LC_ALL_MASK) {
        strcpy(text, Name(mask, LC_CTYPE));
        return;
    }
    char* cursor = text;
    for (int category = LC_COLLATE; category <= LC_TIME; ++category) {
        if (category != LC_COLLATE) {
            *cursor++ = ';';
        }
        cursor = stpcpy(cursor, Name(mask, category));
    }
}

/**
 * @brief Reads an environment setting, ignoring empty values.
 * @param key Name of the variable.
 * @return Borrowed nonempty value, or null.
 */
[[nodiscard]] const char* Setting(const char* key) noexcept {
    const char* value = getenv(key);
    return value && *value ? value : nullptr;
}

/**
 * @brief Resolves a locale name without mutating any installed state.
 * @param name Category name or composite previously returned for LC_ALL.
 * @param selected Categories whose values are to be resolved.
 * @param mask Receives the UTF-8 bits of the selected part only.
 * @return True when all requested categories are available.
 */
[[nodiscard]] bool Resolve(const char* name, unsigned selected, unsigned& mask) noexcept {
    constexpr const char* kKeys[] = {
        "LC_COLLATE", "LC_CTYPE", "LC_MESSAGES", "LC_MONETARY", "LC_NUMERIC", "LC_TIME"};
    const bool  fromEnvironment = !*name;
    const char* all             = fromEnvironment ? Setting("LC_ALL") : name;
    const char* language        = all ? nullptr : Setting("LANG");
    const bool  composite       = all && strchr(all, ';');
    mask                        = 0;
    for (int category = LC_COLLATE; category <= LC_TIME; ++category) {
        /*
         * A composite names all six categories even for a partial selection.
         * An environment query consults only the requested category variables.
         */
        const unsigned bit   = 1U << category;
        const char*    value = all;
        char           part[8]{};
        if (composite) {
            const size_t count = strcspn(all, ";");
            if (!count || count >= sizeof(part) || (all[count] == ';') != (category < LC_TIME)) {
                return false;
            }
            memcpy(part, all, count);
            value = part;
            all += count + (category < LC_TIME);
        }
        if (!(selected & bit)) {
            continue;
        }
        if (!value) {
            value = Setting(kKeys[category - LC_COLLATE]);
            if (!value) {
                value = language ? language : "C";
            }
        }
        if (!strcmp(value, "C") || !strcmp(value, "POSIX")) {
            continue;
        }
#if MINIOS_MODULE_utf8
        if (!strcmp(value, "C.UTF-8") || !strcmp(value, "C.utf8")) {
            mask |= bit;
            continue;
        }
#endif
        return false;
    }
    return true;
}

/**
 * @brief Materializes a validated replacement without modifying the base on failure.
 * @param base Caller-owned handle or null for a new allocation.
 * @param mask Complete category mask.
 * @return Owned replacement, or null with ENOMEM.
 */
[[nodiscard]] locale_t Snapshot(locale_t base, unsigned mask) noexcept {
    if (!base) {
        base = static_cast<locale_t>(malloc(sizeof(MiniOSLocale)));
        if (!base) {
            return nullptr;
        }
    }
    base->mask_ = mask;
    Describe(base->name_, mask);
    return base;
}

}  // namespace

namespace XOS::MiniOS::Detail {

/**
 * @brief Tests the encoding of a locale object or the process default.
 * @param locale Explicit handle or LC_GLOBAL_LOCALE.
 * @return True when LC_CTYPE selects UTF-8.
 */
bool IsUtf8Locale(locale_t locale) noexcept {
    return (Categories(locale) & LC_CTYPE_MASK) != 0;
}

}  // namespace XOS::MiniOS::Detail

/**
 * @brief Changes or queries the process-wide locale.
 * @param category One LC category or LC_ALL.
 * @param name Locale name, empty for environment selection or null to query.
 * @return Borrowed restorable name, or null without changing the global state.
 */
extern "C" char* setlocale(int category, const char* name) noexcept {
    if (category < LC_ALL || category > LC_TIME) {
        errno = EINVAL;
        return nullptr;
    }

    unsigned mask = Categories(LC_GLOBAL_LOCALE);
    if (name) {
        const unsigned selected = category == LC_ALL ? LC_ALL_MASK : 1U << category;
        unsigned       replacement;
        if (!Resolve(name, selected, replacement)) {
            errno = ENOENT;
            return nullptr;
        }

        /*
         * Reapply a partial update on contention, preserving other categories
         * set after the original snapshot was taken.
         */
        unsigned desired;
        do {
            desired = (mask & ~selected) | replacement;
        } while (!__atomic_compare_exchange_n(
            &g_categories, &mask, desired, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
        mask = desired;
    }
    if (category != LC_ALL) {
        return const_cast<char*>(Name(mask, category));
    }
    auto& result = LocalLocale().names_[0];
    Describe(result, mask);
    return result;
}

/**
 * @brief Returns the conventions of the calling thread.
 * @return Borrowed numeric and monetary conventions.
 */
extern "C" struct lconv* localeconv(void) noexcept {
    /*
     * Both supported encodings use the same numeric and monetary conventions.
     * Returned storage is borrowed and must not be modified by applications.
     */
    static char            point[] = ".";
    static char            empty[] = "";
    static constinit lconv conventions{
        .decimal_point      = point,
        .thousands_sep      = empty,
        .grouping           = empty,
        .int_curr_symbol    = empty,
        .currency_symbol    = empty,
        .mon_decimal_point  = empty,
        .mon_thousands_sep  = empty,
        .mon_grouping       = empty,
        .positive_sign      = empty,
        .negative_sign      = empty,
        .int_frac_digits    = CHAR_MAX,
        .frac_digits        = CHAR_MAX,
        .p_cs_precedes      = CHAR_MAX,
        .p_sep_by_space     = CHAR_MAX,
        .p_sign_posn        = CHAR_MAX,
        .n_cs_precedes      = CHAR_MAX,
        .n_sep_by_space     = CHAR_MAX,
        .n_sign_posn        = CHAR_MAX,
        .int_p_cs_precedes  = CHAR_MAX,
        .int_p_sep_by_space = CHAR_MAX,
        .int_p_sign_posn    = CHAR_MAX,
        .int_n_cs_precedes  = CHAR_MAX,
        .int_n_sep_by_space = CHAR_MAX,
        .int_n_sign_posn    = CHAR_MAX};
    return &conventions;
}

/**
 * @brief Creates or replaces selected locale categories.
 * @param mask Bitwise union of category masks.
 * @param name Locale name or empty for environment selection.
 * @param base Null to create, or a handle consumed only on success.
 * @return Owned handle, or null with errno set and base unchanged.
 */
extern "C" locale_t newlocale(int mask, const char* name, locale_t base) noexcept {
    if (!name || (mask & ~LC_ALL_MASK) || base == LC_GLOBAL_LOCALE) {
        errno = EINVAL;
        return nullptr;
    }

    unsigned replacement;
    if (!Resolve(name, mask, replacement)) {
        errno = ENOENT;
        return nullptr;
    }
    const unsigned original = base ? base->mask_ : 0;
    return Snapshot(base, (original & ~static_cast<unsigned>(mask)) | replacement);
}

/**
 * @brief Takes an independent snapshot of a locale.
 * @param locale Borrowed locale handle or LC_GLOBAL_LOCALE.
 * @return Owned handle, or null with errno set.
 */
extern "C" locale_t duplocale(locale_t locale) noexcept {
    if (!locale) {
        errno = EINVAL;
        return nullptr;
    }
    return Snapshot(nullptr, Categories(locale));
}

/**
 * @brief Releases an owned handle after its final use.
 * @param locale Locale no longer selected by any thread.
 */
extern "C" void freelocale(locale_t locale) noexcept {
    free(locale);
}

/**
 * @brief Changes or queries only the calling thread's selection.
 * @param locale Borrowed handle, LC_GLOBAL_LOCALE to follow the process or null to query.
 * @return The previous selection, or LC_GLOBAL_LOCALE when following the process.
 */
extern "C" locale_t uselocale(locale_t locale) noexcept {
    auto&      selected = LocalLocale().selection_;
    const auto previous = selected ? selected : LC_GLOBAL_LOCALE;
    if (locale) {
        selected = locale == LC_GLOBAL_LOCALE ? nullptr : locale;
    }
    return previous;
}

/**
 * @brief Queries a locale without changing the current selection.
 * @param category One LC category or LC_ALL.
 * @param locale Borrowed locale handle or LC_GLOBAL_LOCALE.
 * @return Borrowed restorable name or null on an invalid category.
 */
extern "C" const char* getlocalename_l(int category, locale_t locale) noexcept {
    if (category < LC_ALL || category > LC_TIME || !locale) {
        errno = EINVAL;
        return nullptr;
    }
    if (category != LC_ALL) {
        return Name(Categories(locale), category);
    }
    if (locale != LC_GLOBAL_LOCALE) {
        return locale->name_;
    }
    auto& result = LocalLocale().names_[1];
    Describe(result, Categories(locale));
    return result;
}
