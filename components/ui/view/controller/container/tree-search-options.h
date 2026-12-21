/**
 * @file tree-search-options.h
 * @brief Declares filtering, direction and start position for a tree label search.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_SEARCH_OPTIONS_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_SEARCH_OPTIONS_H

#include <cstdint>
#include <optional>

namespace XOS::UI {

/**
 * @brief Controls a preorder search by stable node identity.
 */
struct TreeSearchOptions {
    /**
     * @brief Begin after this node and wrap once. A missing ID starts at the boundary.
     */
    std::optional<std::uint64_t> after_;

    /**
     * @brief Search in reverse preorder instead of forward.
     */
    bool backwards_ = false;

    /**
     * @brief Skip descendants of collapsed branches.
     */
    bool visible_only_ = false;

    /**
     * @brief Match exact case instead of using Unicode uppercase comparison.
     */
    bool case_sensitive_ = false;
};

}

#endif
