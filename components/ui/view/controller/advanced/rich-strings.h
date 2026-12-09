/**
 * @file rich-strings.h
 * @brief Defines rich document format identifiers and the XML and Delta vocabulary.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_STRINGS_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_STRINGS_H

#include <array>
#include <cstddef>
#include <string_view>

namespace XOS::UI {

/**
 * @brief Editable attributes mapped to the corresponding Delta keys.
 */
enum class RichFormat {
    /**
     * @brief Delta attribute for background formatting.
     */
    BACKGROUND,

    /**
     * @brief Delta attribute for bold formatting.
     */
    BOLD,

    /**
     * @brief Delta attribute for code formatting.
     */
    CODE,

    /**
     * @brief Delta attribute for color formatting.
     */
    COLOR,

    /**
     * @brief Delta attribute for font formatting.
     */
    FONT,

    /**
     * @brief Delta attribute for italic formatting.
     */
    ITALIC,

    /**
     * @brief Delta attribute for link formatting.
     */
    LINK,

    /**
     * @brief Delta attribute for script formatting.
     */
    SCRIPT,

    /**
     * @brief Delta attribute for size formatting.
     */
    SIZE,

    /**
     * @brief Delta attribute for strike formatting.
     */
    STRIKE,

    /**
     * @brief Delta attribute for underline formatting.
     */
    UNDERLINE,

    /**
     * @brief Delta attribute for align formatting.
     */
    ALIGN,

    /**
     * @brief Delta attribute for blockquote formatting.
     */
    BLOCKQUOTE,

    /**
     * @brief Delta attribute for code-block formatting.
     */
    CODE_BLOCK,

    /**
     * @brief Delta attribute for direction formatting.
     */
    DIRECTION,

    /**
     * @brief Delta attribute for header formatting.
     */
    HEADER,

    /**
     * @brief Delta attribute for indent formatting.
     */
    INDENT,

    /**
     * @brief Delta attribute for list formatting.
     */
    LIST,

    /**
     * @brief Delta attribute for width formatting.
     */
    WIDTH,

    /**
     * @brief Delta attribute for height formatting.
     */
    HEIGHT,
};

/**
 * @brief Shared names for rich document interchange, markup, localization and events.
 */
namespace RichStrings {

/**
 * @brief Rich document vocabulary for background.
 */
inline constexpr char kBackground[] = "background";

/**
 * @brief Rich document vocabulary for bold.
 */
inline constexpr char kBold[] = "bold";

/**
 * @brief Rich document vocabulary for code.
 */
inline constexpr char kCode[] = "code";

/**
 * @brief Rich document vocabulary for color.
 */
inline constexpr char kColor[] = "color";

/**
 * @brief Rich document vocabulary for font.
 */
inline constexpr char kFont[] = "font";

/**
 * @brief Rich document vocabulary for italic.
 */
inline constexpr char kItalic[] = "italic";

/**
 * @brief Rich document vocabulary for link.
 */
inline constexpr char kLink[] = "link";

/**
 * @brief Rich document vocabulary for script.
 */
inline constexpr char kScript[] = "script";

/**
 * @brief Rich document vocabulary for size.
 */
inline constexpr char kSize[] = "size";

/**
 * @brief Rich document vocabulary for strike.
 */
inline constexpr char kStrike[] = "strike";

/**
 * @brief Rich document vocabulary for underline.
 */
inline constexpr char kUnderline[] = "underline";

/**
 * @brief Rich document vocabulary for align.
 */
inline constexpr char kAlign[] = "align";

/**
 * @brief Rich document vocabulary for blockquote.
 */
inline constexpr char kBlockquote[] = "blockquote";

/**
 * @brief Rich document vocabulary for codeBlock.
 */
inline constexpr char kCodeBlock[] = "code-block";

/**
 * @brief Rich document vocabulary for direction.
 */
inline constexpr char kDirection[] = "direction";

/**
 * @brief Rich document vocabulary for header.
 */
inline constexpr char kHeader[] = "header";

/**
 * @brief Rich document vocabulary for indent.
 */
inline constexpr char kIndent[] = "indent";

/**
 * @brief Rich document vocabulary for list.
 */
inline constexpr char kList[] = "list";

/**
 * @brief Rich document vocabulary for width.
 */
inline constexpr char kWidth[] = "width";

/**
 * @brief Rich document vocabulary for height.
 */
inline constexpr char kHeight[] = "height";

/**
 * @brief Rich document vocabulary for delta.
 */
inline constexpr char kDelta[] = "delta";

/**
 * @brief Rich document vocabulary for readOnly.
 */
inline constexpr char kReadOnly[] = "read-only";

/**
 * @brief Rich document vocabulary for multiline.
 */
inline constexpr char kMultiline[] = "multiline";

/**
 * @brief Rich document vocabulary for formatChanged.
 */
inline constexpr char kFormatChanged[] = "format-changed";

/**
 * @brief Rich document vocabulary for selectionChanged.
 */
inline constexpr char kSelectionChanged[] = "selection-changed";

/**
 * @brief Rich document vocabulary for text.
 */
inline constexpr char kText[] = "text";

/**
 * @brief Rich document vocabulary for selectable.
 */
inline constexpr char kSelectable[] = "selectable";

/**
 * @brief Rich document vocabulary for textAlign.
 */
inline constexpr char kTextAlign[] = "text-align";

/**
 * @brief Rich document vocabulary for start.
 */
inline constexpr char kStart[] = "start";

/**
 * @brief Rich document vocabulary for end.
 */
inline constexpr char kEnd[] = "end";

/**
 * @brief Rich document vocabulary for left.
 */
inline constexpr char kLeft[] = "left";

/**
 * @brief Rich document vocabulary for right.
 */
inline constexpr char kRight[] = "right";

/**
 * @brief Rich document vocabulary for center.
 */
inline constexpr char kCenter[] = "center";

/**
 * @brief Rich document vocabulary for justify.
 */
inline constexpr char kJustify[] = "justify";

/**
 * @brief Rich document vocabulary for fontFamily.
 */
inline constexpr char kFontFamily[] = "font-family";

/**
 * @brief Rich document vocabulary for fontSize.
 */
inline constexpr char kFontSize[] = "font-size";

/**
 * @brief Rich document vocabulary for selectionColor.
 */
inline constexpr char kSelectionColor[] = "selection-color";

/**
 * @brief Rich document vocabulary for textColor.
 */
inline constexpr char kTextColor[] = "text-color";

/**
 * @brief Rich document vocabulary for copyId.
 */
inline constexpr char kCopyId[] = "ui.edit.copy";

/**
 * @brief Rich document vocabulary for copyLabel.
 */
inline constexpr char kCopyLabel[] = "Copy";

/**
 * @brief Rich document vocabulary for selectAllId.
 */
inline constexpr char kSelectAllId[] = "ui.edit.select-all";

/**
 * @brief Rich document vocabulary for selectAllLabel.
 */
inline constexpr char kSelectAllLabel[] = "Select All";

/**
 * @brief Rich document vocabulary for ops.
 */
inline constexpr char kOps[] = "ops";

/**
 * @brief Rich document vocabulary for insert.
 */
inline constexpr char kInsert[] = "insert";

/**
 * @brief Rich document vocabulary for attributes.
 */
inline constexpr char kAttributes[] = "attributes";

/**
 * @brief Rich document vocabulary for retain.
 */
inline constexpr char kRetain[] = "retain";

/**
 * @brief Rich document vocabulary for delete.
 */
inline constexpr char kDelete[] = "delete";

/**
 * @brief Rich document vocabulary for imageEmbed.
 */
inline constexpr char kImageEmbed[] = "image";

/**
 * @brief Rich document vocabulary for formulaEmbed.
 */
inline constexpr char kFormulaEmbed[] = "formula";

/**
 * @brief Rich document vocabulary for alt.
 */
inline constexpr char kAlt[] = "alt";

/**
 * @brief Rich document vocabulary for small.
 */
inline constexpr char kSmall[] = "small";

/**
 * @brief Rich document vocabulary for large.
 */
inline constexpr char kLarge[] = "large";

/**
 * @brief Rich document vocabulary for huge.
 */
inline constexpr char kHuge[] = "huge";

/**
 * @brief Rich document vocabulary for pixelSuffix.
 */
inline constexpr char kPixelSuffix[] = "px";

/**
 * @brief Rich document vocabulary for base64Separator.
 */
inline constexpr char kBase64Separator[] = ";base64,";

/**
 * @brief Rich document vocabulary for rasterDataPrefix.
 */
inline constexpr char kRasterDataPrefix[] = "data:image/";

/**
 * @brief Rich document vocabulary for monospace.
 */
inline constexpr char kMonospace[] = "monospace";

/**
 * @brief Rich document vocabulary for superscript.
 */
inline constexpr char kSuperscript[] = "super";

/**
 * @brief Rich document vocabulary for subscript.
 */
inline constexpr char kSubscript[] = "sub";

/**
 * @brief Rich document vocabulary for imageFallback.
 */
inline constexpr char kImageFallback[] = "[image]";

/**
 * @brief Rich document vocabulary for embedFallback.
 */
inline constexpr char kEmbedFallback[] = "[embed]";

/**
 * @brief Rich document vocabulary for openBracket.
 */
inline constexpr char kOpenBracket[] = "[";

/**
 * @brief Rich document vocabulary for closeBracket.
 */
inline constexpr char kCloseBracket[] = "]";

/**
 * @brief Rich document vocabulary for newline.
 */
inline constexpr char kNewline[] = "\n";

/**
 * @brief Rich document vocabulary for richEditorTag.
 */
inline constexpr char kRichEditorTag[] = "RichEditor";

/**
 * @brief Rich document vocabulary for richTextTag.
 */
inline constexpr char kRichTextTag[] = "RichText";

/**
 * @brief Rich document vocabulary for breakTag.
 */
inline constexpr char kBreakTag[] = "Break";

/**
 * @brief Rich document vocabulary for imageTag.
 */
inline constexpr char kImageTag[] = "Image";

/**
 * @brief Rich document vocabulary for runTag.
 */
inline constexpr char kRunTag[] = "Run";

/**
 * @brief Rich document vocabulary for source.
 */
inline constexpr char kSource[] = "src";

/**
 * @brief Rich document vocabulary for strikethrough.
 */
inline constexpr char kStrikethrough[] = "strikethrough";

/**
 * @brief Rich document vocabulary for errorLine.
 */
inline constexpr char kErrorLine[] = "line ";

/**
 * @brief Rich document vocabulary for errorTagStart.
 */
inline constexpr char kErrorTagStart[] = " <";

/**
 * @brief Rich document vocabulary for errorTagEnd.
 */
inline constexpr char kErrorTagEnd[] = ">: ";

/**
 * @brief Rich document vocabulary for errorMixedContent.
 */
inline constexpr char kErrorMixedContent[] =
    "choose either the text or delta attribute or inline content";

/**
 * @brief Rich document vocabulary for errorNestedInline.
 */
inline constexpr char kErrorNestedInline[] = "inline nodes cannot have children";

/**
 * @brief Rich document vocabulary for errorInlineTag.
 */
inline constexpr char kErrorInlineTag[] = "expected a Run, Image, or attribute-free Break";

/**
 * @brief Rich document vocabulary for errorImageSource.
 */
inline constexpr char kErrorImageSource[] = "Image requires src";

/**
 * @brief Rich document vocabulary for errorRunText.
 */
inline constexpr char kErrorRunText[] = "Run requires text";

/**
 * @brief Rich document vocabulary for errorUnresolved.
 */
inline constexpr char kErrorUnresolved[] = "unresolved attribute '";

/**
 * @brief Rich document vocabulary for diagnosticQuote.
 */
inline constexpr char kDiagnosticQuote[] = "'";

/**
 * @brief Rich document vocabulary for errorOpenRaster.
 */
inline constexpr char kErrorOpenRaster[] = "could not open raster image '";

/**
 * @brief Rich document vocabulary for errorInvalidAttribute.
 */
inline constexpr char kErrorInvalidAttribute[] = "unknown or invalid attribute '";

/**
 * @brief Rich document vocabulary for errorDocument.
 */
inline constexpr char kErrorDocument[] = "invalid rich text document";

/**
 * @brief Serialized rtl paragraph value.
 */
inline constexpr char kRtl[] = "rtl";

/**
 * @brief Serialized ordered paragraph value.
 */
inline constexpr char kOrdered[] = "ordered";

/**
 * @brief Serialized bullet paragraph value.
 */
inline constexpr char kBullet[] = "bullet";

/**
 * @brief Serialized checked paragraph value.
 */
inline constexpr char kChecked[] = "checked";

/**
 * @brief Serialized unchecked paragraph value.
 */
inline constexpr char kUnchecked[] = "unchecked";

/**
 * @brief Serialized orderedsuffix paragraph value.
 */
inline constexpr char kOrderedSuffix[] = ".";

/**
 * @brief Shared rich document key for deltachanged.
 */
inline constexpr char kDeltaChanged[] = "delta-changed";

/**
 * @brief Shared rich document key for linkactivated.
 */
inline constexpr char kLinkActivated[] = "link-activated";

/**
 * @brief Shared rich document key for index.
 */
inline constexpr char kIndex[] = "index";

/**
 * @brief Shared rich document key for length.
 */
inline constexpr char kLength[] = "length";

/**
 * @brief Shared rich document key for clipboarddelta.
 */
inline constexpr char kClipboardDelta[] = "application/vnd.xos.rich-delta+json";

/**
 * @brief UTF-16 marker occupying one editing position for an embed.
 */
inline constexpr char16_t kObjectReplacement[] = u"\ufffc";

/**
 * @brief Hard paragraph separators recognized by rich text layout.
 */
inline constexpr std::u16string_view kParagraphSeparators = u"\r\n\u2029";

/**
 * @brief Map a typed formatting attribute to its interchange name.
 * @param format Delta format requested by the C++ caller.
 * @return Empty for an out-of-range format value.
 */
[[nodiscard]] constexpr std::string_view FormatKey(RichFormat format) noexcept {
    constexpr std::array<std::string_view, 20> keys = {
        kBackground, kBold,   kCode,   kColor,     kFont,  kItalic,     kLink,
        kScript,     kSize,   kStrike, kUnderline, kAlign, kBlockquote, kCodeBlock,
        kDirection,  kHeader, kIndent, kList,      kWidth, kHeight};
    const auto index = static_cast<std::size_t>(format);
    return index < keys.size() ? keys[index] : std::string_view{};
}

}
}

#endif
