/**
 * @file language.h
 * @brief Chooses Chinese or English for the current Windows user.
 */

#ifndef XOS_SETUPMAN_WINDOWS_LANGUAGE_H
#define XOS_SETUPMAN_WINDOWS_LANGUAGE_H

#include <windows.h>

namespace XOS::SetupMan::Detail {

/**
 * @brief Match Chinese display languages, falling back to English for other locales.
 * @return True for any Windows Chinese sublanguage.
 */
[[nodiscard]] inline bool IsChinese() noexcept {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
}

/**
 * @brief Select a localized diagnostic for the user running the installer.
 * @param chinese Chinese string literal.
 * @param english English string literal.
 * @return Borrowed literal in the user's language.
 */
template <typename Char>
[[nodiscard]] const Char* Localize(const Char* chinese, const Char* english) noexcept {
    return IsChinese() ? chinese : english;
}

}

#endif
