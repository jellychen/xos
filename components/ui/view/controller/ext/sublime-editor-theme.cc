/**
 * @file sublime-editor-theme.cc
 * @brief Validates JSON themes before applying source editor colors.
 */

#include "sublime-editor-theme.h"

#include "../../../assets/assets.h"

#include "sublime-editor.h"
#include "../../attr/attributes.h"
#include "../../../backend/unicode.h"
#include "common/json/codec.h"

#include <algorithm>

namespace XOS::UI {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kDiagnosticSeparator[] = ": ";
constexpr char kJsonErrorPrefix[]     = "JSON byte ";
constexpr char kVersion[]             = "version";
constexpr char kVariants[]            = "variants";
constexpr char kInvalidThemeManifest[] =
    "expected version 1, a default name and its entry in variants";
constexpr char kInvalidNamedVariant[]           = "expected a named variant object";
constexpr char kKeywordColors[]                 = "keywordColors";
constexpr char kInvalidSectionDiagnostic[]      = "invalid section '";
constexpr char kInVariantDiagnostic[]           = "' in variant '";
constexpr char kSingleQuote[]                   = "'";
constexpr char kInherit[]                       = "inherit";
constexpr char kInvalidColorDiagnostic[]        = "invalid color '";
constexpr char kInvalidKeywordColorDiagnostic[] = "invalid keyword color '";
constexpr char kEqualsSign[]                    = "=";
constexpr char kSpace[]                         = " ";
constexpr char kKeywordColorsText[]             = "keyword-colors";

/**
 * @brief Default values and palette entries.
 */
constexpr char kDefault[] = "default";
constexpr char kColors[]  = "colors";

/**
 * @brief Supported color roles and their built-in values.
 */
constexpr std::pair<std::string_view, std::string_view> kDefaultColors[]{
    {           "background", "#272822"},
    {           "text-color", "#F8F8F2"},
    {    "gutter-background", "#272822"},
    {         "gutter-color", "#90908A"},
    {        "keyword-color", "#F92672"},
    {           "type-color", "#66D9EF"},
    {       "function-color", "#A6E22E"},
    {        "comment-color", "#88846F"},
    {         "string-color", "#E6DB74"},
    {         "number-color", "#AE81FF"},
    {        "literal-color", "#A6E22E"},
    {         "accent-color", "#B8B687"},
    {        "outline-color", "#3B3E35"},
    {          "caret-color", "inherit"},
    {      "selection-color", "inherit"},
    {"scrollbar-track-color", "#272822"},
    {"scrollbar-thumb-color", "#77786C"},
};

}

/**
 * @brief Read and validate a bounded JSON theme file.
 * @param file Path to a JSON source editor theme.
 * @param error Receives a path and diagnostic if loading fails.
 * @return A validated theme or no value.
 */
std::optional<SublimeEditorTheme> SublimeEditorTheme::Load(
    const std::filesystem::path& file,
    std::string&                 error) {
    constexpr std::size_t kThemeBytes = 1024 * 1024;
    const auto            contents    = Assets::ReadFile(file, kThemeBytes);
    if (contents) {
        const auto& bytes = contents.GetValue();
        if (auto theme = Parse(std::string(bytes.begin(), bytes.end()), error)) {
            return theme;
        }
    } else {
        error = contents.GetError().message();
    }
    const auto path = file.u8string();
    error.insert(0, std::string(path.begin(), path.end()) + kDiagnosticSeparator);
    return {};
}

/**
 * @brief Resolve every palette to complete attributes before publishing the theme.
 * @param json Complete version 1 JSON document.
 * @param error Receives a diagnostic if syntax or schema validation fails.
 * @return A validated theme or no value.
 */
std::optional<SublimeEditorTheme> SublimeEditorTheme::Parse(
    std::string_view json,
    std::string&     error) {
    error.clear();
    const auto parsed = Common::ParseJson(json);
    if (!parsed) {
        const auto& failure = parsed.GetError();
        error = kJsonErrorPrefix + std::to_string(failure.offset_) + kDiagnosticSeparator +
                std::string(failure.message_);
        return {};
    }
    const auto& root        = parsed.GetValue();
    const auto* version     = root.Find(kVersion);
    const auto* number      = version ? version->GetScalar<std::int64_t>() : nullptr;
    const auto* initial     = root.Find(kDefault);
    const auto* defaultName = initial ? initial->GetScalar<std::string>() : nullptr;
    const auto* variants    = root.Find(kVariants);
    const auto* catalog     = variants ? variants->GetObject() : nullptr;
    if (!number || *number != 1 || !defaultName || defaultName->empty() || !catalog ||
        root.GetObject()->entries_.size() != 3 || !catalog->entries_.contains(*defaultName)) {
        error = kInvalidThemeManifest;
        return {};
    }
    SublimeEditorTheme theme;
    theme.default_variant_ = *defaultName;
    for (const auto& [name, definition] : catalog->entries_) {
        const auto* fields = definition.GetObject();
        if (name.empty() || !fields) {
            error = kInvalidNamedVariant;
            return {};
        }
        Theme::Attributes palette(kDefaultColors, std::end(kDefaultColors));
        std::string       keywordColors;
        for (const auto& [section, value] : fields->entries_) {
            const auto* entries = value.GetObject();
            if (!entries || (section != kColors && section != kKeywordColors)) {
                error = kInvalidSectionDiagnostic + section + kInVariantDiagnostic + name +
                        kSingleQuote;
                return {};
            }
            for (const auto& [key, node] : entries->entries_) {
                const auto* color = node.GetScalar<std::string>();
                if (section == kColors) {
                    const auto role = palette.find(key);
                    if (!color || role == palette.end() ||
                        (!Detail::ParseColor(*color) &&
                         !(*color == kInherit && role->second == kInherit))) {
                        error = kInvalidColorDiagnostic + key + kInVariantDiagnostic + name +
                                kSingleQuote;
                        return {};
                    }
                    role->second = *color;
                } else {
                    if (!color || !Detail::ParseColor(*color) ||
                        !SublimeEditor::IsSyntaxKeyword(Detail::ToUtf16(key))) {
                        error = kInvalidKeywordColorDiagnostic + key + kInVariantDiagnostic + name +
                                kSingleQuote;
                        return {};
                    }
                    keywordColors.append(key).append(kEqualsSign).append(*color).append(kSpace);
                }
            }
        }
        palette.emplace(kKeywordColorsText, std::move(keywordColors));
        theme.variants_.emplace(name, std::move(palette));
    }
    return theme;
}

/**
 * @brief Apply one validated variant without changing editor content or layout properties.
 * @param editor Existing editor on its UI thread.
 * @param variant Explicit variant name or empty for the theme default.
 * @return True when the variant exists and was applied.
 */
bool SublimeEditorTheme::Apply(SublimeEditor& editor, std::string_view variant) const {
    const auto palette =
        variants_.find(variant.empty() ? std::string_view(default_variant_) : variant);
    if (palette == variants_.end()) {
        return false;
    }
    for (const auto& [name, value] : palette->second) {
        if (!editor.SublimeEditor::SetAttribute(name, value)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Apply the built-in palette shared by new editors and omitted theme roles.
 * @param editor Source editor being initialized.
 */
void SublimeEditorTheme::ApplyDefaults(SublimeEditor& editor) {
    for (const auto& [name, value] : kDefaultColors) {
        static_cast<void>(editor.SublimeEditor::SetAttribute(name, value));
    }
}

}
