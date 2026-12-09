/**
 * @file rich-delta.h
 * @brief Shares the native Delta interchange and Skia presentation rules.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_DELTA_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_DELTA_H

#include "rich-text-run.h"
#include "common/types/value.h"

#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace skia::textlayout {
class TextStyle;
}

namespace XOS::UI::Detail {

/**
 * @brief Shared immutable attributes and resolved native presentation for a Delta span.
 */
class RichDeltaStyle final {
public:

    /**
     * @brief Resolve style and inline attachment properties from the original Delta data.
     * @param attributes Named formatting attributes, or null for defaults.
     * @param embed Embedded object, or null for text.
     */
    RichDeltaStyle(Common::Value attributes, Common::Value embed = {});

    /**
     * @brief Stable identity for shape caches that can outlive the formatting object.
     */
    const std::uint64_t identity_;

    /**
     * @brief Original Quill attributes retained for round-trip with other editors.
     */
    Common::Value attributes_;

    /**
     * @brief Original embed, occupying one UTF-16 object replacement unit.
     */
    Common::Value embed_;

    /**
     * @brief Resolved Skia appearance and locally decoded raster image.
     */
    RichTextRun run_;
};

/**
 * @brief Half-open styled range in a UTF-16 document. Gaps use default styling.
 */
struct RichDeltaSpan {
    /**
     * @brief Start in UTF-16 code units.
     */
    std::size_t first_;

    /**
     * @brief Exclusive end in UTF-16 code units.
     */
    std::size_t last_;

    /**
     * @brief Attributes and optional inline object, shared by splits and undo snapshots.
     */
    std::shared_ptr<const RichDeltaStyle> style_;
};

/**
 * @brief Decode a document Delta rather than a relative change Delta.
 * @param json Object with an ops array, or the operations array itself.
 * @param text UTF-16 document to replace on success.
 * @param spans Styled intervals to replace on success.
 * @return True when every insertion and attribute is representable in the document model.
 */
[[nodiscard]] bool
ParseRichDelta(std::string_view json, std::u16string& text, std::vector<RichDeltaSpan>& spans);

/**
 * @brief Write ordered text and embeds with their original formatting attributes.
 * @param text UTF-16 content with one object replacement unit per embed.
 * @param spans Ascending nonoverlapping styled intervals.
 * @param terminalNewline True for a complete document, false for a selection fragment.
 * @return JSON document Delta including its final newline.
 */
[[nodiscard]] std::string WriteRichDelta(
    std::u16string_view            text,
    std::span<const RichDeltaSpan> spans,
    bool                           terminalNewline = true);

/**
 * @brief Project the document into the read-only RichText's styled runs.
 * @param text UTF-16 document.
 * @param spans Styled and embedded intervals.
 * @return Ordered native runs, including alternate text for unsupported embeds.
 */
[[nodiscard]] std::vector<RichTextRun> MakeRichTextRuns(
    std::u16string_view            text,
    std::span<const RichDeltaSpan> spans);

/**
 * @brief Apply a rich text run's visible attributes to the inherited Skia style.
 * @param run Native run presentation.
 * @param defaults Borrowed paragraph defaults.
 * @return Independent Skia text style.
 */
[[nodiscard]] skia::textlayout::TextStyle MakeRichSpanStyle(
    const RichTextRun&                 run,
    const skia::textlayout::TextStyle& defaults);

}

#endif
