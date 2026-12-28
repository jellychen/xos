/**
 * @file languages.h
 * @brief Keep the language menu and its command indices in the same catalog order.
 */

#ifndef APP_SR3D_COMPONENTS_RES_LANGUAGES_H
#define APP_SR3D_COMPONENTS_RES_LANGUAGES_H

#include <array>
#include <string_view>

namespace XOS::Sr3d::Detail {

/**
 * @brief Describe one installed translation and its menu artwork.
 */
struct Language {
    /**
     * @brief Locale tag matching the XML catalog stem.
     */
    std::string_view locale_;

    /**
     * @brief Native language name shown in every locale.
     */
    std::string_view name_;

    /**
     * @brief Full-color SVG stem shared by locales using the same flag.
     */
    std::string_view flag_;
};

/**
 * @brief Menu order also determines the argument of the LANGUAGE command.
 */
inline constexpr std::array kLanguages = {
    Language{     "zh", "简体中文", "flag-cn"},
    Language{"zh-Hant", "繁體中文", "flag-cn"},
    Language{     "en",  "English", "flag-us"},
    Language{     "ja",   "日本語", "flag-jp"},
    Language{     "de",  "Deutsch", "flag-de"},
    Language{     "fr", "Français", "flag-fr"},
    Language{     "es",  "Español", "flag-es"},
    Language{     "ko",   "한국어", "flag-kr"},
    Language{     "it", "Italiano", "flag-it"}
};

/**
 * @brief Resolve a platform language tag without overriding later system preferences.
 * @param tag BCP 47 language tag or POSIX locale with optional codeset.
 * @return Installed catalog ID, or an empty view if unsupported.
 */
[[nodiscard]] constexpr std::string_view CatalogFor(std::string_view tag) noexcept {
    const auto language = tag.substr(0, tag.find_first_of("-_.@"));
    if (language == "zh") {
        while (tag.find_first_of("-_") != std::string_view::npos) {
            tag.remove_prefix(tag.find_first_of("-_") + 1);
            const auto part = tag.substr(0, tag.find_first_of("-_.@"));
            if (part == "Hans") {
                return "zh";
            }
            if (part == "Hant" || part == "TW" || part == "HK" || part == "MO") {
                return "zh-Hant";
            }
        }
    }
    for (const auto& catalog : kLanguages) {
        if (catalog.locale_ == language) {
            return catalog.locale_;
        }
    }
    return {};
}

}

#endif
