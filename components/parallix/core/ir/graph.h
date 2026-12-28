/**
 * @file graph.h
 * @brief Share one ordered, typed instruction graph between all frontends and targets.
 */

#ifndef PARALLIX_CORE_IR_GRAPH_H
#define PARALLIX_CORE_IR_GRAPH_H

#include "node.h"

#include <span>

namespace XOS::Parallix::Detail {
class Recording;
}

namespace XOS::Parallix::IR {

/**
 * @brief Own the verified instruction stream. Kernel retains the corresponding binding metadata.
 */
class Graph final {
public:

    /**
     * @brief Inspect instructions in dependency and execution order.
     * @return Borrowed nodes valid until graph replacement or destruction.
     */
    [[nodiscard]] std::span<const Node> Nodes() const noexcept {
        return nodes_;
    }

private:

    friend class Detail::Recording;

    /**
     * @brief Only the common recording and lowering machinery can mutate instruction identities.
     */
    std::vector<Node> nodes_;
};

}  // namespace XOS::Parallix::IR

#endif
