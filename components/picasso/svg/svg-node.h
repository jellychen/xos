/**
 * @file svg-node.h
 * @brief Compiled SVG drawing commands used by a retained document.
 */

#ifndef XOS_PICASSO_SVG_SVG_NODE_H
#define XOS_PICASSO_SVG_SVG_NODE_H

#include "../core/paint.h"
#include "../geometry/affine.h"

#include <optional>
#include <vector>

namespace XOS::Picasso::Detail {

/**
 * @brief A retained path or group with precomputed drawing settings.
 */
struct SvgNode {
    /**
     * @brief Maps this node's local units into the parent coordinate system.
     */
    Affine transform_;

    /**
     * @brief Optional clipping geometry in local coordinates.
     */
    std::optional<Path> clip_;

    /**
     * @brief Interior rule for the local clip geometry.
     */
    FillRule clip_rule_ = FillRule::WINDING;

    /**
     * @brief Local path, empty on groups and undrawn nodes.
     */
    Path path_;

    /**
     * @brief Native paint when this node has a visible fill.
     */
    std::optional<Paint> fill_;

    /**
     * @brief Native paint when this node has a visible stroke.
     */
    std::optional<Paint> stroke_;

    /**
     * @brief Opacity applied after drawing all content of the node.
     */
    std::uint8_t opacity_ = 255;

    /**
     * @brief Nested paint operations in document order.
     */
    std::vector<SvgNode> children_;
};

}

#endif
