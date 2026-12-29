/**
 * @file localization-manager.h
 * @brief Defines the shared source of translated UI text.
 */

#ifndef NXR_UI_INTL_LOCALIZATION_MANAGER_H
#define NXR_UI_INTL_LOCALIZATION_MANAGER_H

#include "string-catalog.h"

#include <shared_mutex>

namespace XOS::UI {

/**
 * @brief Owns the startup language for declarative and programmatic views.
 */
class LocalizationManager final {
public:

    /**
     * @brief Named replacement values for a localized template.
     */
    using Arguments = StringCatalog::Arguments;

    /**
     * @brief Access the process-wide text resolver.
     * @return Shared manager.
     */
    [[nodiscard]] static LocalizationManager& GetInstance() noexcept;

    /**
     * @brief Load and activate language files before creating the application's views.
     * @param files UTF-8 language resource files.
     * @param locale Preferred language tag, or empty to select the fallback.
     * @param fallback Default language tag.
     * @param error Output diagnostic when loading fails.
     * @return True if the resources and preferred language were installed together.
     */
    [[nodiscard]] bool LoadFiles(
        std::span<const std::filesystem::path> files,
        std::string_view                       locale,
        std::string_view                       fallback,
        std::string&                           error);

    /**
     * @brief Install previously parsed resources and their preferred language together.
     * @param catalog Owned resource catalog.
     * @param locale Preferred language, or empty to select the fallback.
     */
    void Configure(StringCatalog catalog, std::string locale);

    /**
     * @brief Resolve a text ID in the active language and expand its named arguments.
     * @param id Resource identifier without the @string/ prefix.
     * @param arguments Optional text or numeric replacement values.
     * @return Owned text or no value on missing resources or malformed substitutions.
     */
    [[nodiscard]] std::optional<std::string> Format(
        std::string_view id,
        const Arguments& arguments = {}) const;

    /**
     * @brief Read the active language's configured layout direction.
     * @return An owned ltr or rtl token, or no value if the catalog has no direction.
     */
    [[nodiscard]] std::optional<std::string> GetDirection() const;

    /**
     * @brief Copy the configured application language tag.
     * @return The current locale.
     */
    [[nodiscard]] std::string GetLocale() const;

private:

    /**
     * @brief Start with an empty catalog so literal views can be created without language files.
     */
    LocalizationManager() = default;

    /**
     * @brief Serializes startup configuration and allows concurrent text lookups.
     */
    mutable std::shared_mutex mutex_;

    /**
     * @brief Loaded translations and fallback configuration.
     */
    StringCatalog catalog_;

    /**
     * @brief Preferred language selected for the current application.
     */
    std::string locale_;
};

}

#endif
