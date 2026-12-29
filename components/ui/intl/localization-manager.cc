/**
 * @file localization-manager.cc
 * @brief Installs and resolves the process-wide UI language resources.
 */

#include "localization-manager.h"

#include <mutex>
#include <utility>

namespace XOS::UI {

/**
 * @brief Access the process-wide text resolver.
 * @return Shared manager.
 */
LocalizationManager& LocalizationManager::GetInstance() noexcept {
    static LocalizationManager manager;
    return manager;
}

/**
 * @brief Load all supplied language files before changing the active resources.
 * @param files UTF-8 language resource files.
 * @param locale Preferred language tag.
 * @param fallback Default language tag.
 * @param error Diagnostic from catalog loading.
 * @return True after successful activation.
 */
bool LocalizationManager::LoadFiles(
    std::span<const std::filesystem::path> files,
    std::string_view                       locale,
    std::string_view                       fallback,
    std::string&                           error) {
    auto catalog = StringCatalog::Load(files, fallback, error);
    if (!catalog) {
        return false;
    }
    Configure(std::move(*catalog), std::string(locale));
    return true;
}

/**
 * @brief Publish a catalog and language under the same write lock.
 * @param catalog Owned resource catalog.
 * @param locale Preferred language tag.
 */
void LocalizationManager::Configure(StringCatalog catalog, std::string locale) {
    const std::unique_lock lock(mutex_);
    catalog_ = std::move(catalog);
    locale_  = std::move(locale);
}

/**
 * @brief Resolve and format text using the current startup language.
 * @param id Resource identifier without the @string/ prefix.
 * @param arguments Named template replacements.
 * @return Owned text or no value if resolution failed.
 */
std::optional<std::string> LocalizationManager::Format(
    std::string_view id,
    const Arguments& arguments) const {
    const std::shared_lock lock(mutex_);
    return catalog_.Format(locale_, id, arguments);
}

/**
 * @brief Read a copy of the locale's layout direction.
 * @return Owned direction or no value when none was configured.
 */
std::optional<std::string> LocalizationManager::GetDirection() const {
    const std::shared_lock lock(mutex_);
    const auto             direction = catalog_.GetDirection(locale_);
    return direction ? std::optional<std::string>(*direction) : std::nullopt;
}

/**
 * @brief Copy the configured application language tag.
 * @return The current locale.
 */
std::string LocalizationManager::GetLocale() const {
    const std::shared_lock lock(mutex_);
    return locale_;
}

}
