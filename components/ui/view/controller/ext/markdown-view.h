/**
 * @file markdown-view.h
 * @brief Declares a selectable, native Skia Markdown document.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_VIEW_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_VIEW_H

#include "markdown-style.h"
#include "rich-text.h"

#include <filesystem>

namespace XOS::UI {

namespace Detail {
struct MarkdownPreviewJob;
}

/**
 * @brief Displays CommonMark and GFM in the same selection space as RichText.
 * @details Use a ScrollView parent for a document taller than the viewport.
 *          Subscribe to link-activated to decide how to open a destination.
 */
class MarkdownView final : public RichText {
public:

    /**
     * @brief Apply a Markdown source, appearance role or inherited rich text property.
     * @param name XML property name.
     * @param value Source, path or style value.
     * @return True when applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Parse and replace the displayed document.
     * @param markdown UTF-8 Markdown source.
     * @return True when the source was accepted.
     */
    [[nodiscard]] bool SetMarkdown(std::string_view markdown);

    /**
     * @brief Borrow the original Markdown source, including formatting markers.
     * @return Source valid until the next replacement.
     */
    [[nodiscard]] std::string_view GetMarkdown() const noexcept;

    /**
     * @brief Read and display a local UTF-8 Markdown file.
     * @param path File chosen by the application.
     * @return True when the document was read and displayed.
     */
    [[nodiscard]] bool LoadFile(const std::filesystem::path& path);

    /**
     * @brief Change the document's Markdown-specific rendering roles.
     * @param style New owned appearance snapshot.
     * @return True when accepted.
     */
    [[nodiscard]] bool SetMarkdownStyle(MarkdownStyle style);

    /**
     * @brief Set the application callback allowed to supply Markdown image assets.
     * @param resolver Returns a decoded or lazily decoded Skia image for a destination.
     * @return True when the document was rebuilt with the new resolver.
     */
    [[nodiscard]] bool SetImageResolver(MarkdownImageResolver resolver);

private:

    friend class MarkdownEditor;

    /**
     * @brief Share the current viewport width with the active worker after layout.
     */
    void OnLayout() override;

    /**
     * @brief Snapshot the active typography so pending theme variants cannot reflow old runs.
     * @return Layout request for the document currently on screen.
     */
    [[nodiscard]] Detail::RichTextLayoutRequest GetLayoutRequest() const override;

    /**
     * @brief Snapshot the requested typography for background preview preparation.
     * @return Layout request for the next display update.
     */
    [[nodiscard]] Detail::RichTextLayoutRequest GetPreviewLayoutRequest() const;

    /**
     * @brief Check whether the requested source and style are already displayed.
     * @param source Candidate Markdown source.
     * @param style Appearance being prepared.
     * @return True when the existing preview can be kept.
     */
    [[nodiscard]] bool IsPreviewCurrent(std::string_view source, const MarkdownStyle& style) const;

    /**
     * @brief Prepare the new source and appearance before publishing the document.
     * @param source Owned Markdown source.
     * @param style Owned rendering roles.
     * @param images Resolver valid during preparation and subsequent theme changes.
     * @param directory Base for resolving images in a mounted Markdown document.
     * @param prepared Native runs already translated on the preview worker, if available.
     * @param layout Matching worker shaping for the current preview width and font.
     * @return True when the document was installed.
     */
    [[nodiscard]] bool Update(
        std::string                             source,
        MarkdownStyle                           style,
        MarkdownImageResolver                   images,
        std::filesystem::path                   directory = {},
        std::optional<std::vector<RichTextRun>> prepared  = {},
        std::unique_ptr<Detail::RichTextLayout> layout    = {});

    /**
     * @brief Original source of the currently published document.
     */
    std::string markdown_;

    /**
     * @brief Owning mount directory of a file-backed preview.
     */
    std::filesystem::path asset_directory_;

    /**
     * @brief Theme snapshot used to create native runs.
     */
    MarkdownStyle style_;

    /**
     * @brief Appearance of the published document while another variant is being prepared.
     */
    MarkdownStyle rendered_style_;

    /**
     * @brief Application-controlled source of image assets.
     */
    MarkdownImageResolver images_;

    /**
     * @brief Current worker snapshot, weakly held so layout can offer a newer wrap width.
     */
    std::weak_ptr<Detail::MarkdownPreviewJob> preview_job_;

    /**
     * @brief Prevents a resolver or selection listener from interleaving document installation.
     */
    bool updating_ = false;
};

}

#endif
