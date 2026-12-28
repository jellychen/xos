/**
 * @file langinfo.cc
 * @brief Locale strings for the POSIX date, time, numeric and message categories.
 */

#include "user/include/langinfo.h"

#include "user/locale-state.h"

namespace {

/**
 * @brief Looks up a borrowed constant, keeping invalid selectors outside the arrays.
 * @param item Requested data item.
 * @param utf8 True for a UTF-8 character category.
 * @return Read-only text, empty for missing and unspecified values.
 */
[[nodiscard]] const char* Lookup(nl_item item, bool utf8) noexcept {
    constexpr static const char* kDays[] = {
        "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    constexpr static const char* kShortDays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    constexpr static const char* kMonths[]    = {
        "January",
        "February",
        "March",
        "April",
        "May",
        "June",
        "July",
        "August",
        "September",
        "October",
        "November",
        "December"};
    constexpr static const char* kShortMonths[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

    if (item >= DAY_1 && item <= DAY_7) {
        return kDays[item - DAY_1];
    }
    if (item >= ABDAY_1 && item <= ABDAY_7) {
        return kShortDays[item - ABDAY_1];
    }
    if (item >= MON_1 && item <= ALTMON_12) {
        return kMonths[item >= ALTMON_1 ? item - ALTMON_1 : item - MON_1];
    }
    if (item >= ABMON_1 && item <= ABALTMON_12) {
        return kShortMonths[item >= ABALTMON_1 ? item - ABALTMON_1 : item - ABMON_1];
    }

    switch (item) {
    case CODESET:    return utf8 ? "UTF-8" : "ISO-8859-1";
    case D_T_FMT:    return "%a %b %e %H:%M:%S %Y";
    case D_FMT:      return "%m/%d/%y";
    case T_FMT:      return "%H:%M:%S";
    case T_FMT_AMPM: return "%I:%M:%S %p";
    case AM_STR:     return "AM";
    case PM_STR:     return "PM";
    case RADIXCHAR:  return ".";
    case YESEXPR:    return "^[yY]";
    case NOEXPR:     return "^[nN]";
    default:         return "";
    }
}

}  // namespace

/**
 * @brief Looks up an item in the current thread locale.
 * @param item Locale information selector.
 * @return Borrowed text or an empty string for an unknown item.
 */
extern "C" char* nl_langinfo(nl_item item) noexcept {
    return const_cast<char*>(Lookup(item, XOS::MiniOS::Detail::UsesUtf8()));
}

/**
 * @brief Looks up an item in a locale object.
 * @param item Locale information selector.
 * @param locale Explicit locale, borrowed for this call.
 * @return Borrowed text or an empty string for an unknown item.
 */
extern "C" char* nl_langinfo_l(nl_item item, locale_t locale) noexcept {
    return const_cast<char*>(Lookup(item, XOS::MiniOS::Detail::IsUtf8Locale(locale)));
}
