/**
 * @file string-catalog.h
 * @brief Provides localized string IDs and writing direction for declarative layouts.
 */

#ifndef NXR_UI_I18N_STRING_CATALOG_H
#define NXR_UI_I18N_STRING_CATALOG_H

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace XOS::UI {

/**
 * @brief Stores UTF-8 resources by language tag with a project-defined fallback.
 */
class StringCatalog final {
public:

    /**
     * @brief Template value supplied as text, a signed integer, or a finite decimal.
     */
    using Argument = std::variant<std::string, std::int64_t, double>;

    /**
     * @brief Named values matched against {name} placeholders.
     */
    using Arguments = std::map<std::string, Argument, std::less<>>;

    /**
     * @brief Parse a Strings document containing Locale and String declarations.
     * @param xml UTF-8 catalog.
     * @param error Diagnostic from parsing or validation.
     * @return Parsed catalog or no value on error.
     */
    [[nodiscard]] static std::optional<StringCatalog> Parse(
        std::string_view xml,
        std::string&     error);

    /**
     * @brief Load per-language XML files as one startup catalog.
     * @param files Catalog files with unique language tags.
     * @param fallback Default language selected when the preferred translation is missing.
     * @param error Diagnostic when a file, locale or fallback is invalid.
     * @return Combined catalog or no value on failure.
     */
    [[nodiscard]] static std::optional<StringCatalog> Load(
        std::span<const std::filesystem::path> files,
        std::string_view                       fallback,
        std::string&                           error);

    /**
     * @brief Look up one localized string by ID and locale fallback chain.
     * @param locale BCP 47-style language tag, or an empty tag to use the catalog default.
     * @param id Resource identifier without the @string/ prefix.
     * @return Borrowed text, or no value if every candidate lacks the key.
     */
    [[nodiscard]] std::optional<std::string_view> Resolve(
        std::string_view locale,
        std::string_view id) const;

    /**
     * @brief Fill a translated template, using doubled braces for literal braces.
     * @param locale Preferred language tag.
     * @param id Translation key.
     * @param arguments Named values. Use text for already formatted currencies.
     * @return Expanded text, or no value for missing or malformed placeholders.
     */
    [[nodiscard]] std::optional<std::string>
    Format(std::string_view locale, std::string_view id, const Arguments& arguments = {}) const;

    /**
     * @brief Read the locale's layout direction, using the same locale fallback order.
     * @param locale Preferred locale tag.
     * @return ltr or rtl when the catalog defines a matching direction.
     */
    [[nodiscard]] std::optional<std::string_view> GetDirection(std::string_view locale) const;

private:

    /**
     * @brief Resource declarations for one locale.
     */
    struct Language {
        /**
         * @brief Localized UTF-8 strings by layout resource identifier.
         */
        std::map<std::string, std::string, std::less<>> strings_;

        /**
         * @brief Reading direction declared for this locale, or empty to use fallback.
         */
        std::string direction_;
    };

    /**
     * @brief Catalog entries keyed by normalized language tag.
     */
    std::map<std::string, Language, std::less<>> languages_;

    /**
     * @brief Language tag used after fallback from the user's preferred locale.
     */
    std::string fallback_;
};

}

#endif
