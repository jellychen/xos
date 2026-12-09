/**
 * @file theme-package.cc
 * @brief Exposes the named themes retained in an immutable local package.
 */

#include "theme-package.h"

namespace XOS::UI {

/**
 * @brief Return the package identifier.
 * @return Stable manifest identifier.
 */
std::string_view ThemePackage::GetId() const noexcept {
    return id_;
}

/**
 * @brief Return the package display name.
 * @return Borrowed UTF-8 name.
 */
std::string_view ThemePackage::GetName() const noexcept {
    return name_;
}

/**
 * @brief Return the manifest's default variant.
 * @return Borrowed variant identifier.
 */
std::string_view ThemePackage::GetDefaultVariant() const noexcept {
    return default_;
}

/**
 * @brief Enumerate variants in manifest order.
 * @return Borrowed variant identifiers.
 */
const std::vector<std::string>& ThemePackage::GetVariants() const noexcept {
    return order_;
}

/**
 * @brief Select a named or default theme.
 * @param variant Requested identifier, or empty to select the default.
 * @return Borrowed theme, or null if the identifier is unavailable.
 */
const Theme* ThemePackage::GetTheme(std::string_view variant) const noexcept {
    const auto found = variants_.find(variant.empty() ? default_ : variant);
    return found == variants_.end() ? nullptr : &found->second;
}

}
