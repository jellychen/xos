/**
 * @file lazy.h
 * @brief On-demand construction of individual four-way nodes over retained geometry.
 */

#ifndef TS_OCCLUSION_LAZY_H
#define TS_OCCLUSION_LAZY_H

#include "geometry.h"
#include "node.h"

namespace XOS::TS::Detail {

/**
 * @brief Prepares coarse range bounds and a pending root without materializing any child nodes.
 * @param nodes Reserved hierarchy storage in bottom-up level order.
 * @param root Index of the root at the end of the active node range.
 * @param geometry Immutable faces in the selected traversal order.
 * @param count Positive number of retained triangles.
 * @param parallel Allow shared workers to summarize independent ranges.
 */
void PrepareRoot(
    OcclusionNode*  nodes,
    std::uint32_t   root,
    const Geometry& geometry,
    std::uint32_t   count,
    bool            parallel) noexcept;

/**
 * @brief Publishes just the requested node or waits for its current builder.
 * @param nodes Active hierarchy with a published descriptor for this node.
 * @param index Node reached by a live ray at its current distance bound.
 * @param geometry Retained local geometry and shared completion counter.
 * @param count Positive size of the active face range.
 */
void ExpandNode(
    OcclusionNode*  nodes,
    std::uint32_t   index,
    const Geometry& geometry,
    std::uint32_t   count) noexcept;

}

#endif
