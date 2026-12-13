/**
 * @file ir-arena.h
 * @brief Typed allocation and bulk lifetime of syntax nodes.
 */

#ifndef TSCC_AST_IR_ARENA_H
#define TSCC_AST_IR_ARENA_H

#include "ir-node.h"

#include <deque>

namespace XOS::TSCC {

/**
 * @brief Keep addresses stable while pooling heterogeneous nodes for one program.
 */
class Arena {
public:

    /**
     * @brief Use a dedicated allocation domain for all nodes and their child lists.
     * @param pool Upstream storage owned by the program.
     */
    explicit Arena(std::pmr::memory_resource* pool) : objects_(pool), nodes_(&objects_) {
    }

    /**
     * @brief Run all concrete destructors before releasing the pages.
     */
    ~Arena();

    /**
     * @brief Construct the concrete class registered for a TypeScript syntax kind.
     * @param kind Valid discriminant other than Count.
     * @return Arena-owned detached node.
     * @throws std::out_of_range On an invalid kind.
     */
    [[nodiscard]] Node* Make(Kind kind);

    /**
     * @brief Resolve a provisional production after lookahead determines its final form.
     * @param node Detached provisional root, updated to reference the resolved class.
     * @param kind Final syntax category.
     * @throws std::logic_error If the node already has a parent or belongs to another arena.
     */
    void Resolve(Node*& node, Kind kind);

    /**
     * @brief Copy a synthesized spelling to the arena.
     * @param text Temporary bytes produced by a transformation.
     * @return Borrowed text valid for this arena's lifetime.
     */
    [[nodiscard]] std::string_view Save(std::string_view text);

private:

    /**
     * @brief Node storage and destruction order. Both use bulk page allocation.
     */
    std::pmr::monotonic_buffer_resource objects_;
    std::pmr::deque<Node*>              nodes_;
};

}

#endif
