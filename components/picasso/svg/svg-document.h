/**
 * @file svg-document.h
 * @brief Retained SVG vector documents drawn by the CPU Canvas.
 */

#ifndef XOS_PICASSO_SVG_SVG_DOCUMENT_H
#define XOS_PICASSO_SVG_SVG_DOCUMENT_H

#include "../geometry/rect.h"

#include <memory>
#include <string_view>

namespace XOS::Picasso {

class Canvas;

namespace Detail {
struct SvgTree;
}

/**
 * @brief Holds a parsed SVG document for repeated drawing into any Picasso Canvas.
 * @details The document owns its render tree and does not retain the input markup.
 * Concurrent draws may share a document when each uses a separate canvas.
 */
class SvgDocument {
public:

    /**
     * @brief Transfers a parsed document and its geometry.
     * @param other Document to move from, leaving it empty.
     */
    SvgDocument(SvgDocument&& other) noexcept;

    /**
     * @brief Replaces the current document with a moved render tree.
     * @param other Document to move from, leaving it empty.
     * @return This document.
     */
    SvgDocument& operator=(SvgDocument&& other) noexcept;

    /**
     * @brief Releases the compiled render tree.
     */
    ~SvgDocument();

    /**
     * @brief Parses vector shapes and presentation properties from UTF-8 XML.
     * @param source SVG XML borrowed for this call.
     * @return Parsed document ready to draw.
     * @throws std::invalid_argument On malformed input or an unsupported rendering element.
     */
    [[nodiscard]] static SvgDocument Parse(std::string_view source);

    /**
     * @brief Draws within the given rectangle in current Canvas user coordinates.
     * @param canvas Target whose transform and clipping state are preserved.
     * @param viewport Output rectangle in user units. A zero extent skips the draw.
     * @throws std::invalid_argument If viewport dimensions are negative or coordinates exceed
     * the native path domain.
     */
    void Draw(Canvas& canvas, Rect viewport) const;

    /**
     * @brief Draws into the canvas's full dimensions in current user coordinates.
     * @param canvas Target for the drawing.
     */
    void Draw(Canvas& canvas) const;

private:

    /**
     * @brief Takes ownership of a compiled render tree.
     * @param tree Parsed rendering operations.
     */
    explicit SvgDocument(std::unique_ptr<Detail::SvgTree> tree) noexcept;

    /**
     * @brief Retained render data, null after a move.
     */
    std::unique_ptr<Detail::SvgTree> tree_;
};

}

#endif
