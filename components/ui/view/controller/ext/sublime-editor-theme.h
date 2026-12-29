/**
 * @file sublime-editor-theme.h
 * @brief Loads standalone color palettes for the source editor.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_SUBLIME_EDITOR_THEME_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_SUBLIME_EDITOR_THEME_H

#include "../../attr/theme.h"

#include <filesystem>
#include <optional>

namespace XOS::UI {

class SublimeEditor;

/**
 * @brief Validated JSON palette variants reusable across source editors.
 */
class SublimeEditorTheme final {
public:

    /**
     * @brief Load and validate a local JSON theme file.
     * @param file Path to the theme.
     * @param error Receives a diagnostic if loading or validation fails.
     * @return A complete theme or no value on failure.
     */
    [[nodiscard]] static std::optional<SublimeEditorTheme> Load(
        const std::filesystem::path& file,
        std::string&                 error);

    /**
     * @brief Parse a JSON theme already in memory.
     * @param json Complete UTF-8 theme document.
     * @param error Receives a diagnostic when the document is invalid.
     * @return A complete theme or no value on failure.
     */
    [[nodiscard]] static std::optional<SublimeEditorTheme> Parse(
        std::string_view json,
        std::string&     error);

    /**
     * @brief Apply a color variant to an existing editor on the UI thread.
     * @param editor Source editor to recolor.
     * @param variant Named variant, or empty to use the default.
     * @return True when the selected palette exists and was applied.
     */
    [[nodiscard]] bool Apply(SublimeEditor& editor, std::string_view variant = {}) const;

private:

    friend class SublimeEditor;

    /**
     * @brief Install the built-in source editor palette.
     * @param editor Source editor being initialized.
     */
    static void ApplyDefaults(SublimeEditor& editor);

    /**
     * @brief Variant selected when no name is supplied.
     */
    std::string default_variant_;

    /**
     * @brief Complete, validated color attributes for each variant.
     */
    std::map<std::string, Theme::Attributes, std::less<>> variants_;
};

}

#endif
