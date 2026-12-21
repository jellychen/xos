/**
 * @file topology-shell.h
 * @brief Describes face, wire and isolated vertex shells.
 * @details C++20 adaptation of SolidCraft kernel-api topology. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_TOPOLOGY_SHELL_H
#define TS_SOLID_TOPO_TOPOLOGY_SHELL_H

#include <utility>
#include <variant>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief One oriented collection of faces and any loose edges it carries.
 */
template <class Index>
struct FaceShell {
    /**
     * @brief Face identifiers and agreement with the natural surface normal.
     */
    std::vector<std::pair<Index, bool>> faces_;

    /**
     * @brief Edges carried directly by the shell.
     */
    std::vector<Index> wires_;
};

/**
 * @brief Face shell, standalone wire or isolated vertex.
 */
template <class Index>
using TopologyShell = std::variant<FaceShell<Index>, std::vector<Index>, Index>;

/**
 * @brief An oriented edge loop in stored order, or a single pole vertex.
 */
template <class Index>
using TopologyLoop = std::variant<std::vector<std::pair<Index, bool>>, Index>;

}

#endif
