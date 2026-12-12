/**
 * @file fill-rule.h
 * @brief Interior rules for complex paths.
 */

#ifndef XOS_PICASSO_GEOMETRY_FILL_RULE_H
#define XOS_PICASSO_GEOMETRY_FILL_RULE_H

namespace XOS::Picasso {

/**
 * @brief Chooses how edge crossings determine the filled interior.
 */
enum class FillRule {
    /**
     * @brief Fill where the signed crossing count is nonzero.
     */
    WINDING,

    /**
     * @brief Fill where the crossing count is odd.
     */
    EVEN_ODD,

    /**
     * @brief Use the path's own fill convention, winding for newly constructed paths.
     */
    PATH,
};

}

#endif
