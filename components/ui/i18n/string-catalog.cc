/**
 * @file string-catalog.cc
 * @brief Resolves layout strings independently of themes and platform font selection.
 */

#include "string-catalog.h"

#include "../builder/xml/xml-element.h"

#include "common/format/fmt/args.h"
#include "common/format/format.h"

#include <cmath>
#include <fstream>
#include <type_traits>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Normalize the case and separators used in a locale tag.
 * @param locale BCP 47-style tag supplied by the caller.
 * @return ASCII lowercase tag or an empty value for unsupported syntax.
 */
std::string Normalize(std::string_view locale) {
    std::string tag;
    tag.reserve(locale.size());
    for (auto character : locale) {
        if (character >= 'A' && character <= 'Z') {
            character += 'a' - 'A';
        }
        if (character == '_') {
            character = '-';
        }
        if (character == '-') {
            if (tag.empty() || tag.back() == '-') {
                return {};
            }
        } else if (
            !(character >= 'a' && character <= 'z') && !(character >= '0' && character <= '9')) {
            return {};
        }
        tag.push_back(character);
    }
    if (!tag.empty() && tag.back() == '-') {
        return {};
    }
    return tag;
}

/**
 * @brief Apply exact language, parent language and catalog fallback in order.
 * @param locale Preferred language tag.
 * @param fallback Default catalog language tag.
 * @param lookup Callback that resolves a resource for one normalized tag.
 * @return First resource found by the callback.
 */
template <class Lookup>
std::optional<std::string_view>
ResolveLocale(std::string_view locale, std::string_view fallback, Lookup&& lookup) {
    const auto visit = [&](std::string_view tag) -> std::optional<std::string_view> {
        while (!tag.empty()) {
            if (auto entry = lookup(tag)) {
                return entry;
            }
            const auto separator = tag.rfind('-');
            if (separator == std::string_view::npos) {
                break;
            }
            tag = tag.substr(0, separator);
        }
        return {};
    };
    const auto normalized = Normalize(locale);
    if (auto preferred = visit(normalized)) {
        return preferred;
    }
    return visit(fallback);
}

}

/**
 * @brief Read and validate a catalog with explicit string IDs and language tags.
 * @param xml Source document.
 * @param error Diagnostic including an approximate source location.
 * @return Parsed catalog if the document is valid.
 */
std::optional<StringCatalog> StringCatalog::Parse(std::string_view xml, std::string& error) {
    Detail::XmlElement root;
    if (!Detail::ParseXml(xml, root, error)) {
        return {};
    }
    auto fail = [&](const Detail::XmlElement& element,
                    std::string_view          message) -> std::optional<StringCatalog> {
        error = "Line " + std::to_string(element.line_) + ": " + std::string(message);
        return {};
    };
    if (root.name_ != "Strings") {
        return fail(root, "expected a Strings document");
    }

    StringCatalog catalog;
    if (const auto fallback = root.attributes_.find("fallback");
        fallback != root.attributes_.end()) {
        catalog.fallback_ = Normalize(fallback->second);
        if (catalog.fallback_.empty()) {
            return fail(root, "invalid fallback language tag");
        }
    }
    for (const auto& locale : root.children_) {
        const auto identifier = locale.attributes_.find("id");
        if (locale.name_ != "Locale" || identifier == locale.attributes_.end()) {
            return fail(locale, "expected Locale with id");
        }
        auto tag = Normalize(identifier->second);
        if (tag.empty() || catalog.languages_.contains(tag)) {
            return fail(locale, "invalid or duplicate locale id");
        }
        auto& language = catalog.languages_[std::move(tag)];
        if (const auto direction = locale.attributes_.find("direction");
            direction != locale.attributes_.end()) {
            if (direction->second != "ltr" && direction->second != "rtl") {
                return fail(locale, "expected ltr or rtl direction");
            }
            language.direction_ = direction->second;
        }
        for (const auto& string : locale.children_) {
            const auto id    = string.attributes_.find("id");
            const auto value = string.attributes_.find("value");
            if (string.name_ != "String" || !string.children_.empty() ||
                id == string.attributes_.end() || id->second.empty() ||
                value == string.attributes_.end() ||
                !language.strings_.try_emplace(id->second, value->second).second) {
                return fail(string, "expected String with unique id and value");
            }
        }
    }
    if (!catalog.fallback_.empty() && !catalog.languages_.contains(catalog.fallback_)) {
        return fail(root, "fallback language is not defined");
    }
    error.clear();
    return catalog;
}

/**
 * @brief Combine language files while keeping resource keys unique per locale.
 * @param files Startup catalog files.
 * @param fallback Default locale for the combined catalog.
 * @param error Diagnostic on failure.
 * @return Loaded catalog or no value when configuration cannot be used.
 */
std::optional<StringCatalog> StringCatalog::Load(
    std::span<const std::filesystem::path> files,
    std::string_view                       fallback,
    std::string&                           error) {
    constexpr std::uintmax_t kMaxBytes = 8 * 1024 * 1024;
    StringCatalog            combined;
    for (const auto& file : files) {
        std::error_code failure;
        const auto      size = std::filesystem::file_size(file, failure);
        std::ifstream   input(file, std::ios::binary);
        if (failure || size > kMaxBytes || !input) {
            error = "Could not read locale catalog: " + file.string();
            return {};
        }
        std::string xml(static_cast<std::size_t>(size), '\0');
        if (!input.read(xml.data(), static_cast<std::streamsize>(xml.size()))) {
            error = "Incomplete locale catalog: " + file.string();
            return {};
        }
        auto catalog = Parse(xml, error);
        if (!catalog) {
            error = file.string() + ": " + error;
            return {};
        }
        if (combined.fallback_.empty()) {
            combined.fallback_ = catalog->fallback_;
        }
        combined.languages_.merge(catalog->languages_);
        if (!catalog->languages_.empty()) {
            error = "Duplicate locale in " + file.string();
            return {};
        }
    }
    if (!fallback.empty()) {
        combined.fallback_ = Normalize(fallback);
        if (combined.fallback_.empty() || !combined.languages_.contains(combined.fallback_)) {
            error = "Fallback locale is not present in the loaded catalog";
            return {};
        }
    }
    error.clear();
    return combined;
}

/**
 * @brief Resolve a string in progressively more general locales and the default language.
 * @param locale Preferred language tag.
 * @param id Resource identifier.
 * @return Borrowed UTF-8 text, or no value on a lookup miss.
 */
std::optional<std::string_view> StringCatalog::Resolve(std::string_view locale, std::string_view id)
    const {
    return ResolveLocale(
        locale, fallback_, [&](std::string_view tag) -> std::optional<std::string_view> {
            if (const auto language = languages_.find(tag); language != languages_.end()) {
                const auto& strings = language->second.strings_;
                if (const auto found = strings.find(id); found != strings.end()) {
                    return found->second;
                }
            }
            return {};
        });
}

/**
 * @brief Resolve the reading direction for the selected locale.
 * @param locale Preferred language tag.
 * @return Borrowed configured direction, or no value if unspecified.
 */
std::optional<std::string_view> StringCatalog::GetDirection(std::string_view locale) const {
    return ResolveLocale(
        locale, fallback_, [&](std::string_view tag) -> std::optional<std::string_view> {
            const auto language = languages_.find(tag);
            if (language != languages_.end() && !language->second.direction_.empty()) {
                return language->second.direction_;
            }
            return {};
        });
}

/**
 * @brief Replace each named token in a translated string exactly once.
 * @param locale Preferred language tag.
 * @param id Translation key.
 * @param arguments Literal replacement values.
 * @return Expanded text or no value on a missing key, malformed token or missing argument.
 */
std::optional<std::string> StringCatalog::Format(
    std::string_view locale,
    std::string_view id,
    const Arguments& arguments) const {
    const auto text = Resolve(locale, id);
    if (!text) {
        return {};
    }
    if (arguments.empty() && text->find_first_of("{}") == std::string_view::npos) {
        return std::string(*text);
    }
    Common::Fmt::dynamic_format_arg_store<Common::Fmt::format_context> values;
    values.reserve(arguments.size(), arguments.size());
    for (const auto& [name, argument] : arguments) {
        if (const auto* real = std::get_if<double>(&argument); real && !std::isfinite(*real)) {
            return {};
        }
        std::visit(
            [&](const auto& value) {
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(value)>, std::string>) {
                    // The argument map remains alive through the synchronous format call.
                    values.push_back(Common::Fmt::arg(name.c_str(), std::string_view(value)));
                } else {
                    values.push_back(Common::Fmt::arg(name.c_str(), value));
                }
            },
            argument);
    }
    try {
        return Common::vformat(*text, values);
    } catch (const Common::Fmt::format_error&) {
        return {};
    }
}

}
