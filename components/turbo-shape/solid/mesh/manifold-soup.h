/**
 * @file manifold-soup.h
 * @brief Converts closed exact bodies to independent editable polygon meshes.
 */

#ifndef TS_SOLID_MESH_MANIFOLD_SOUP_H
#define TS_SOLID_MESH_MANIFOLD_SOUP_H

#include <memory>
#include <span>
#include <stop_token>

namespace XOS::TS {

class Soup;

namespace Solid {

class Body;

/**
 * @brief Tessellates a closed body and validates its welded editable representation.
 * @param body Immutable exact source in model coordinates.
 * @param stop Optional cancellation request.
 * @return Owned triangle and quad soup, empty on cancellation or failure.
 */
[[nodiscard]] std::shared_ptr<Soup> MakeManifoldSoup(const Body& body, std::stop_token stop = {});

/**
 * @brief Converts disjoint bodies together and checks mutual contacts before publication.
 * @param bodies Exact sources, borrowed only for the duration of the call.
 * @param stop Optional cancellation request.
 * @return One validated soup or empty when any component fails or touches another.
 */
[[nodiscard]] std::shared_ptr<Soup> MakeManifoldSoup(
    std::span<const Body> bodies,
    std::stop_token       stop = {});

}
}

#endif
