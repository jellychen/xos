/**
 * @file svg-tree.h
 * @brief Coordinate information and compiled drawing commands for a standalone SVG.
 */

#ifndef XOS_PICASSO_SVG_SVG_TREE_H
#define XOS_PICASSO_SVG_SVG_TREE_H

#include "svg-node.h"
#include "../geometry/rect.h"

#include <memory>
#include <string>
#include <string_view>

namespace XOS::Picasso::Detail {

/**
 * @brief Retained root node and its mapping into a destination viewport.
 */
struct SvgTree {
    /**
     * @brief Root rendering operations.
     */
    SvgNode root_;

    /**
     * @brief Source viewport, taken from viewBox or the document's intrinsic size.
     */
    Rect box_;

    /**
     * @brief Whether a viewBox controls scaling and alignment.
     */
    bool has_view_box_ = false;

    /**
     * @brief Root preserveAspectRatio presentation value.
     */
    std::string aspect_;
};

/**
 * @brief Compiles SVG XML into immutable drawing operations.
 * @param source Complete UTF-8 XML document.
 * @return Owning pointer to the render tree.
 */
[[nodiscard]] std::unique_ptr<SvgTree> CompileSvg(std::string_view source);

}

#endif
