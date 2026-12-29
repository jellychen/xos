/**
 * @file theme-package.h
 * @brief Provides an immutable collection of named UI themes loaded from one local package.
 */

#ifndef NXR_UI_VIEW_ATTR_THEME_PACKAGE_H
#define NXR_UI_VIEW_ATTR_THEME_PACKAGE_H

#include "theme.h"

#include <filesystem>
#include <memory>
#include <vector>

namespace XOS::UI {

/**
 * @brief A locally installed collection of reusable UI theme variants.
 */
class ThemePackage final {
public:

    /**
     * @brief Return the stable package identifier from its manifest.
     * @return Borrowed identifier, valid for the lifetime of the package.
     */
    [[nodiscard]] std::string_view GetId() const noexcept;

    /**
     * @brief Return the human-readable package name.
     * @return Borrowed display name.
     */
    [[nodiscard]] std::string_view GetName() const noexcept;

    /**
     * @brief Return the manifest's default variant.
     * @return Borrowed variant identifier.
     */
    [[nodiscard]] std::string_view GetDefaultVariant() const noexcept;

    /**
     * @brief List variant identifiers in manifest order.
     * @return Borrowed identifiers valid for the lifetime of the package.
     */
    [[nodiscard]] const std::vector<std::string>& GetVariants() const noexcept;

    /**
     * @brief Borrow a resolved UI theme.
     * @param variant Variant identifier, or empty to use the manifest default.
     * @return Borrowed theme or null for an unknown variant.
     */
    [[nodiscard]] const Theme* GetTheme(std::string_view variant = {}) const noexcept;

private:

    /**
     * @brief Allow the package loader to initialize the immutable theme variants.
     * @param path Local package path or asset URL.
     * @param error Receives the loading diagnostic on failure.
     * @return Shared package, or null if validation fails.
     */
    friend std::shared_ptr<const ThemePackage> LoadThemePackage(
        const std::filesystem::path& path,
        std::string&                 error);

    /**
     * @brief Stable package identity.
     */
    std::string id_;

    /**
     * @brief Human-readable name.
     */
    std::string name_;

    /**
     * @brief Variant selected when a caller omits its preference.
     */
    std::string default_;

    /**
     * @brief Variant order chosen by the package author.
     */
    std::vector<std::string> order_;

    /**
     * @brief Parsed themes retained independently of the package files.
     */
    std::map<std::string, Theme, std::less<>> variants_;
};

}

#endif
