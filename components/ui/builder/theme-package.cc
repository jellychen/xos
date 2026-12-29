/**
 * @file theme-package.cc
 * @brief Loads bounded theme packages from native paths or mounted assets.
 */

#include "layout-builder.h"

#include "../assets/assets.h"

#include "../view/attr/theme-package.h"
#include "xml/xml-element.h"

#include <algorithm>

namespace XOS::UI {
namespace {

using Detail::XmlElement;

/**
 * @brief Borrow one XML attribute for manifest validation.
 * @param element Parsed element.
 * @param key Attribute name.
 * @return Borrowed value or empty when absent.
 */
std::string_view ReadAttribute(const XmlElement& element, std::string_view key) noexcept {
    const auto found = element.attributes_.find(key);
    return found == element.attributes_.end() ? std::string_view{} : found->second;
}

/**
 * @brief Validate a stable, portable manifest identifier.
 * @param value Candidate package or variant identifier.
 * @return True for a nonempty ASCII identifier.
 */
bool IsIdentifier(std::string_view value) noexcept {
    return !value.empty() && value.size() <= 80 && std::ranges::all_of(value, [](char unit) {
        return (unit >= 'a' && unit <= 'z') || (unit >= 'A' && unit <= 'Z') ||
               (unit >= '0' && unit <= '9') || unit == '-' || unit == '_' || unit == '.';
    });
}

/**
 * @brief Include a local file in errors from package validation.
 * @param file Source path.
 * @param message Specific error.
 * @return Diagnostic for application logs and load failures.
 */
std::string FileError(const std::filesystem::path& file, std::string_view message) {
    const auto path = file.u8string();
    return std::string(path.begin(), path.end()).append(": ").append(message);
}

/**
 * @brief Resolve a variant source within its package directory, including symlink resolution.
 * @param root Canonical package directory.
 * @param value Manifest file attribute.
 * @return Canonical file when it remains inside the directory, or an empty path.
 */
std::filesystem::path ResolveVariantFile(
    const std::filesystem::path& root,
    std::string_view             value) {
    if (value.empty()) {
        return {};
    }
    const std::filesystem::path relative(
        std::u8string_view(reinterpret_cast<const char8_t*>(value.data()), value.size()));
    if (relative.has_root_path() ||
        std::ranges::find(relative, std::filesystem::path("..")) != relative.end()) {
        return {};
    }
    if (Assets::IsAsset(root)) {
        if (value.find(':') != value.npos || value.find('\\') != value.npos) {
            return {};
        }
        return Assets::Resolve(root, relative);
    }
    std::error_code error;
    auto            path = std::filesystem::canonical(root / relative, error);
    if (error || path == root || std::ranges::mismatch(root, path).in1 != root.end()) {
        return {};
    }
    return path;
}

}

/**
 * @brief Load the manifest and every variant before returning a usable package.
 * @param path Local package directory or path to its manifest.
 * @param error Receives a file-aware diagnostic on failure.
 * @return Shared immutable package or null.
 */
std::shared_ptr<const ThemePackage> LoadThemePackage(
    const std::filesystem::path& path,
    std::string&                 error) {
    constexpr std::size_t kManifestBytes = 128 * 1024;
    constexpr std::size_t kThemeBytes    = 1024 * 1024;
    constexpr std::size_t kVariantLimit  = 32;
    error.clear();
    std::error_code fileError;
    const auto file = Assets::IsDirectory(path) ? Assets::Resolve(path, "theme-package.xml") : path;
    const auto manifest =
        Assets::IsAsset(file) ? file : std::filesystem::canonical(file, fileError);
    if (fileError) {
        error = FileError(file, "could not locate the theme package manifest");
        return {};
    }
    const auto bytes = Assets::ReadFile(manifest, kManifestBytes);
    if (!bytes) {
        error = FileError(manifest, "could not read the theme package manifest");
        return {};
    }
    const auto& payload = bytes.GetValue();
    XmlElement  document;
    if (!Detail::ParseXml(std::string(payload.begin(), payload.end()), document, error)) {
        error = FileError(manifest, error);
        return {};
    }
    const auto id             = ReadAttribute(document, "id");
    const auto name           = ReadAttribute(document, "name");
    const auto defaultVariant = ReadAttribute(document, "default");
    if (document.name_ != "ThemePackage" || document.attributes_.size() != 4 ||
        ReadAttribute(document, "version") != "1" || !IsIdentifier(id) || name.empty() ||
        !IsIdentifier(defaultVariant) || document.children_.empty() ||
        document.children_.size() > kVariantLimit) {
        error = FileError(
            manifest, "expected a version 1 ThemePackage with id, name, default and variants");
        return {};
    }

    auto package         = std::make_shared<ThemePackage>();
    package->id_         = id;
    package->name_       = name;
    package->default_    = defaultVariant;
    const auto directory = Assets::Parent(manifest);
    for (const auto& entry : document.children_) {
        const auto variant = ReadAttribute(entry, "name");
        const auto source  = ReadAttribute(entry, "file");
        if (entry.name_ != "Variant" || entry.attributes_.size() != 2 || !entry.children_.empty() ||
            !IsIdentifier(variant) || source.empty() || package->variants_.contains(variant)) {
            error = FileError(
                manifest, "invalid or duplicate Variant on line " + std::to_string(entry.line_));
            return {};
        }
        const auto resolved = ResolveVariantFile(directory, source);
        if (resolved.empty()) {
            error = FileError(
                manifest,
                "variant file must exist inside the theme package: " + std::string(source));
            return {};
        }
        const auto contents = Assets::ReadFile(resolved, kThemeBytes);
        if (!contents) {
            error = FileError(resolved, "could not read the variant theme");
            return {};
        }
        const auto& themeXml = contents.GetValue();
        auto        theme    = LoadThemeXml(std::string(themeXml.begin(), themeXml.end()), error);
        if (!theme) {
            error = FileError(resolved, error);
            return {};
        }
        package->order_.emplace_back(variant);
        package->variants_.emplace(variant, std::move(*theme));
    }
    if (!package->GetTheme()) {
        error = FileError(manifest, "default variant is not declared");
        return {};
    }
    return package;
}

}
