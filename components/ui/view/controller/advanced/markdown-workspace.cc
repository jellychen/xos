/**
 * @file markdown-workspace.cc
 * @brief Arranges a Markdown editor and live preview with shared source and independent styling.
 */

#include "markdown-workspace.h"

#include "attr/attributes.h"
#include "attr/desktop-theme.h"
#include "builder/layout-builder.h"

#include <algorithm>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Convert a workspace mode to its declarative value.
 * @param mode Valid presentation mode.
 * @return Stable source for XML and events.
 */
std::string_view GetModeName(MarkdownWorkspace::Mode mode) noexcept {
    using Mode = MarkdownWorkspace::Mode;
    switch (mode) {
    case Mode::EDIT:      return "edit";
    case Mode::READ_ONLY: return "read-only";
    case Mode::SPLIT:     return "split";
    }
    return {};
}

/**
 * @brief Validate and extract preview typography and paint roles before touching either pane.
 * @param property Workspace theme property name.
 * @param value Resolved property value.
 * @param style Updated semantic preview appearance.
 * @return True for a recognized and valid preview role.
 */
bool ApplyPreviewRole(std::string_view property, std::string_view value, MarkdownStyle& style) {
    constexpr std::pair<std::string_view, SkColor MarkdownStyle::*> colors[]{
        {     "preview-markdown-link-color",      &MarkdownStyle::link_color_},
        {     "preview-markdown-code-color",      &MarkdownStyle::code_color_},
        {"preview-markdown-code-background", &MarkdownStyle::code_background_},
        {   "preview-markdown-marker-color",    &MarkdownStyle::marker_color_},
        {     "preview-markdown-rule-color",      &MarkdownStyle::rule_color_},
    };
    for (const auto& [name, field] : colors) {
        if (name == property) {
            if (const auto color = Detail::ParseColor(value)) {
                style.*field = *color;
                return true;
            }
            return false;
        }
    }
    if (property == "preview-text-color") {
        style.body_color_ = Detail::ParseColor(value);
        return style.body_color_.has_value();
    }
    if (property == "preview-font-size") {
        style.body_size_ = Detail::ParseNumber(value);
        return style.body_size_ && *style.body_size_ > 0 && *style.body_size_ <= 512;
    }
    if (property == "preview-font-family") {
        style.body_font_ = value;
        return true;
    }
    if (property == "preview-markdown-code-font") {
        style.code_font_ = value;
        return !value.empty();
    }
    if (property == "preview-markdown-paragraph-gap") {
        const auto gap = Detail::ParseNumber(value);
        if (gap && *gap >= 0 && *gap <= 128) {
            style.paragraph_gap_ = *gap;
            return true;
        }
    }
    return false;
}

/**
 * @brief Validate directly applied appearance properties without allowing document mutations.
 * @param name Workspace theme property name.
 * @param value Resolved attribute value.
 * @return True for a supported property and a safe appearance value.
 */
bool IsPaneAppearance(std::string_view name, std::string_view value) {
    constexpr std::string_view colors[]{
        "background",
        "editor-background",
        "editor-text-color",
        "editor-accent-color",
        "editor-border-color",
        "editor-outline-color",
        "editor-gutter-background",
        "editor-gutter-color",
        "editor-markdown-syntax-color",
        "editor-markdown-code-color",
        "editor-scrollbar-thumb-color",
        "editor-scrollbar-track-color",
        "preview-background",
        "preview-selection-color",
    };
    if (std::ranges::find(colors, name) != std::end(colors)) {
        return Detail::ParseColor(value).has_value();
    }
    if (name == "editor-font-family") {
        return !value.empty();
    }
    if (name == "editor-line-numbers") {
        return Detail::ParseBoolean(value).has_value();
    }
    const auto number = Detail::ParseNumber(value);
    if (!number) {
        return false;
    }
    if (name == "editor-font-size") {
        return *number > 0 && *number <= 512;
    }
    return (name == "gap" || name == "editor-corner-radius") && *number >= 0 && *number <= 128;
}

}

/**
 * @brief Retain both surfaces so mode changes preserve undo history, selection and scrolling.
 */
MarkdownWorkspace::MarkdownWorkspace()
    : editor_(std::make_shared<MarkdownEditor>()),
      preview_pane_(std::make_shared<ScrollView>()),
      preview_(std::make_shared<MarkdownView>()) {
    EditLayout([](YGNodeRef node) { YGNodeStyleSetFlexDirection(node, YGFlexDirectionRow); });
    for (auto* child :
         {static_cast<Element*>(editor_.get()), static_cast<Element*>(preview_pane_.get())}) {
        child->EditLayout([](YGNodeRef node) {
            YGNodeStyleSetFlexBasis(node, 0);
            YGNodeStyleSetFlexGrow(node, 1);
            YGNodeStyleSetMinWidth(node, 0);
        });
    }
    preview_->EditLayout([](YGNodeRef node) { YGNodeStyleSetPadding(node, YGEdgeAll, 16); });
    static_cast<void>(preview_pane_->AddChild(preview_));
    static_cast<void>(AddChild(editor_));
    static_cast<void>(AddChild(preview_pane_));
    editor_->SetLivePreview(preview_);
}

/**
 * @brief Forward source and configuration to the corresponding native surface.
 * @param name Declarative property.
 * @param value UTF-8 property value.
 * @return True when applied.
 */
bool MarkdownWorkspace::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "theme-package") {
        std::string                 error;
        const std::filesystem::path path(
            std::u8string_view(reinterpret_cast<const char8_t*>(value.data()), value.size()));
        return SetThemePackage(LoadThemePackage(path, error), {}, error);
    }
    if (name == "theme-variant") {
        std::string error;
        return SetThemeVariant(value, error);
    }
    if (name == "mode") {
        for (auto mode : {Mode::EDIT, Mode::READ_ONLY, Mode::SPLIT}) {
            if (value == GetModeName(mode)) {
                SetMode(mode);
                return true;
            }
        }
        return false;
    }
    if (name == "src" || name == "markdown" || name == "text") {
        if (!editor_->SetAttribute(name, value)) {
            return false;
        }
        // Seed a detached XML build so the first visible frame already has the preview.
        return mode_ == Mode::EDIT || GetApplication() || editor_->RefreshPreview(*preview_);
    }
    if (name.starts_with("editor-")) {
        return editor_->SetAttribute(name.substr(7), value);
    }
    if (name == "preview-background") {
        return preview_pane_->SetAttribute("background", value);
    }
    if (name.starts_with("preview-")) {
        return preview_->SetAttribute(name.substr(8), value);
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Keep package roles authoritative while applying unrelated live theme bindings.
 * @param name Inherited appearance property.
 * @param value Value supplied by the surrounding theme.
 * @return True when the binding was accepted by the view.
 */
bool MarkdownWorkspace::ApplyThemeBinding(std::string_view name, std::string_view value) {
    if (theme_package_) {
        MarkdownStyle role;
        if (IsPaneAppearance(name, value) || ApplyPreviewRole(name, value, role)) {
            return true;
        }
    }
    return ElementGroup::ApplyThemeBinding(name, value);
}

/**
 * @brief Change layout participation without removing or reconstructing either surface.
 * @param mode New presentation mode.
 */
void MarkdownWorkspace::SetMode(Mode mode) {
    if (mode != mode_ && !GetModeName(mode).empty()) {
        const auto keepAlive = weak_from_this().lock();
        mode_                = mode;
        editor_->SetVisible(mode != Mode::READ_ONLY);
        if (mode_ != mode) {
            return;
        }
        preview_pane_->SetVisible(mode != Mode::EDIT);
        if (mode_ == mode) {
            editor_->SetLivePreview(mode == Mode::EDIT ? nullptr : preview_);
            if (mode != Mode::EDIT && !GetApplication()) {
                static_cast<void>(editor_->RefreshPreview(*preview_));
            }
            static_cast<void>(EmitEvent("markdown-mode-changed", std::string(GetModeName(mode))));
        }
    }
}

/**
 * @brief Return the workspace's current presentation mode.
 * @return Current mode.
 */
MarkdownWorkspace::Mode MarkdownWorkspace::GetMode() const noexcept {
    return mode_;
}

/**
 * @brief Access the retained editable source surface.
 * @return Borrowed source editor.
 */
MarkdownEditor& MarkdownWorkspace::GetEditor() noexcept {
    return *editor_;
}

/**
 * @brief Access the retained display document.
 * @return Borrowed native preview.
 */
MarkdownView& MarkdownWorkspace::GetPreview() noexcept {
    return *preview_;
}

/**
 * @brief Validate the selected theme before restyling the existing editor and preview.
 * @param package Shared immutable local bundle.
 * @param variant Variant identifier or empty for the package default.
 * @param error Receives an actionable diagnostic if the package cannot be applied.
 * @return True when the variant was installed or queued for the live preview.
 */
bool MarkdownWorkspace::SetThemePackage(
    std::shared_ptr<const ThemePackage> package,
    std::string_view                    variant,
    std::string&                        error) {
    error.clear();
    const auto* theme = package ? package->GetTheme(variant) : nullptr;
    if (!theme) {
        error = package ? "unknown Markdown theme variant: " + std::string(variant)
                        : "a Markdown theme package is required";
        return false;
    }
    auto selected = std::string(variant.empty() ? package->GetDefaultVariant() : variant);
    if (theme_package_ == package && theme_variant_ == selected) {
        return true;
    }
    const auto overrides = theme->GetAttributes("MarkdownWorkspace");
    if (!overrides || overrides->empty()) {
        error = "theme variant '" + selected + "' must define a MarkdownWorkspace style";
        return false;
    }

    Theme fallback;
    InstallDesktopTheme(fallback, GetWindowAppearance());
    auto defaultStyles = fallback.GetAttributes("MarkdownWorkspace");
    if (!defaultStyles) {
        error = "could not resolve default Markdown appearance";
        return false;
    }
    MarkdownStyle previewStyle;
    defaultStyles->try_emplace("editor-font-family", previewStyle.code_font_);
    defaultStyles->try_emplace("editor-font-size", "13");
    defaultStyles->try_emplace("editor-line-numbers", "true");
    defaultStyles->try_emplace("editor-outline-color", "@color/field-line");
    defaultStyles->try_emplace("editor-scrollbar-track-color", "transparent");
    defaultStyles->try_emplace("preview-selection-color", "#66398DC0");
    defaultStyles->try_emplace("background", "transparent");
    Theme::Attributes paneStyles;
    const auto        collect =
        [&](const Theme::Attributes& properties, const Theme& owner, bool defaults) {
            for (const auto& [name, value] : properties) {
                if (defaults && overrides->contains(name)) {
                    continue;
                }
                const auto resolved = owner.Resolve(value);
                if (resolved && ApplyPreviewRole(name, *resolved, previewStyle)) {
                    continue;
                }
                if (!resolved || !IsPaneAppearance(name, *resolved)) {
                    error = "invalid Markdown theme property '" + name + "' in variant '" +
                            selected + "'";
                    return false;
                }
                paneStyles.emplace(name, *resolved);
            }
            return true;
        };
    if (!collect(*defaultStyles, fallback, true) || !collect(*overrides, *theme, false)) {
        return false;
    }

    const auto keepAlive = weak_from_this().lock();
    if (GetApplication()) {
        preview_->style_ = std::move(previewStyle);
        editor_->RefreshLivePreview();
    } else if (!preview_->SetMarkdownStyle(std::move(previewStyle))) {
        error = "could not prepare Markdown preview for variant '" + selected + "'";
        return false;
    }
    for (const auto& [name, value] : paneStyles) {
        static_cast<void>(SetAttribute(name, value));
    }
    theme_package_ = std::move(package);
    theme_variant_ = std::move(selected);
    static_cast<void>(EmitEvent("markdown-theme-changed", theme_variant_));
    return true;
}

/**
 * @brief Apply a different variant of the current local package.
 * @param variant Identifier, or empty for the default.
 * @param error Receives a diagnostic when unavailable.
 * @return True when selected.
 */
bool MarkdownWorkspace::SetThemeVariant(std::string_view variant, std::string& error) {
    return SetThemePackage(theme_package_, variant, error);
}

/**
 * @brief Read the package that supplied the current appearance.
 * @return Shared bundle, or null.
 */
std::shared_ptr<const ThemePackage> MarkdownWorkspace::GetThemePackage() const noexcept {
    return theme_package_;
}

/**
 * @brief Identify the selected variant.
 * @return Borrowed variant identifier.
 */
std::string_view MarkdownWorkspace::GetThemeVariant() const noexcept {
    return theme_variant_;
}

}
