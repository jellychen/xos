/**
 * @file markdown-workspace.h
 * @brief Combines source editing and live Markdown preview in a single desktop component.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_WORKSPACE_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_WORKSPACE_H

#include "markdown-editor.h"
#include "markdown-view.h"
#include "attr/theme-package.h"
#include "view/base/element-group.h"
#include "view/container/scroll-view.h"

namespace XOS::UI {

/**
 * @brief Owns one source editor and one preview across all presentation modes.
 */
class MarkdownWorkspace final : public ElementGroup {
public:

    /**
     * @brief Choose which surfaces are visible in the workspace.
     */
    enum class Mode {
        /**
         * @brief Show only the editable source.
         */
        EDIT,

        /**
         * @brief Show only the formatted document.
         */
        READ_ONLY,

        /**
         * @brief Show editable source and formatted document together.
         */
        SPLIT,
    };

    /**
     * @brief Create a split workspace which starts updating after native attachment.
     */
    MarkdownWorkspace();

    /**
     * @brief Apply mode, source or a prefixed property of either child.
     * @param name XML property name. Use editor-* or preview-* for child styles.
     * @param value Property value.
     * @return True when recognized and accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Keep locally packaged appearance roles when the surrounding window theme changes.
     * @param name Inherited appearance property.
     * @param value Resolved theme value.
     * @return True for packaged roles or valid inherited properties.
     */
    bool ApplyThemeBinding(std::string_view name, std::string_view value) override;

    /**
     * @brief Change the visible surfaces while retaining source and history.
     * @param mode Requested presentation.
     */
    void SetMode(Mode mode);

    /**
     * @brief Query the currently selected presentation mode.
     * @return Current mode.
     */
    [[nodiscard]] Mode GetMode() const noexcept;

    /**
     * @brief Access the source editor for text, history commands or event bindings.
     * @return Borrowed editor, valid for the workspace's lifetime.
     */
    [[nodiscard]] MarkdownEditor& GetEditor() noexcept;

    /**
     * @brief Access the formatted document for link events and image resolution.
     * @return Borrowed preview, valid for the workspace's lifetime.
     */
    [[nodiscard]] MarkdownView& GetPreview() noexcept;

    /**
     * @brief Apply a local package variant without replacing either live pane.
     * @param package Shared loaded bundle.
     * @param variant Identifier, or empty to select the package default.
     * @param error Output diagnostic on failure.
     * @return True when the variant was accepted.
     */
    [[nodiscard]] bool SetThemePackage(
        std::shared_ptr<const ThemePackage> package,
        std::string_view                    variant,
        std::string&                        error);

    /**
     * @brief Select another variant of the currently loaded package.
     * @param variant Identifier, or empty to select the package default.
     * @param error Output diagnostic on failure.
     * @return True when the requested variant was applied.
     */
    [[nodiscard]] bool SetThemeVariant(std::string_view variant, std::string& error);

    /**
     * @brief Return the currently selected package.
     * @return Shared immutable bundle, or null when the workspace uses the parent UI theme.
     */
    [[nodiscard]] std::shared_ptr<const ThemePackage> GetThemePackage() const noexcept;

    /**
     * @brief Return the active package variant.
     * @return Borrowed variant identifier, empty before loading a package.
     */
    [[nodiscard]] std::string_view GetThemeVariant() const noexcept;

private:

    /**
     * @brief Source editor retained even in preview-only mode.
     */
    std::shared_ptr<MarkdownEditor> editor_;

    /**
     * @brief Scroll viewport for the formatted document.
     */
    std::shared_ptr<ScrollView> preview_pane_;

    /**
     * @brief Read-only native preview of the same source.
     */
    std::shared_ptr<MarkdownView> preview_;

    /**
     * @brief Layout currently exposing the editor, preview or both.
     */
    Mode mode_ = Mode::SPLIT;

    /**
     * @brief Bundle retained across runtime variant switches.
     */
    std::shared_ptr<const ThemePackage> theme_package_;

    /**
     * @brief Selected variant identifier, independent of the editor mode.
     */
    std::string theme_variant_;
};

}

#endif
