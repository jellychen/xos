/**
 * @file detail.h
 * @brief Transfer sculpt detail onto a refined quad level with matching vertex order.
 */
#ifndef TS_SCULPTER_GEO_DETAIL_H
#define TS_SCULPTER_GEO_DETAIL_H

#include <glm/vec3.hpp>
#include <cstdint>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

namespace XOS::TS::Sculpter {

/**
 * @brief Reapply local displacements to a new parent subdivision.
 * @param saved Edited child positions.
 * @param reference Child positions before editing.
 * @param refined Corresponding positions from the new parent.
 * @param quads Ordered groups of four vertex indices shared by both levels.
 * @param stop Optional cancellation token.
 * @return Private result or nullopt on invalid data, a fold or cancellation.
 */
[[nodiscard]] std::optional<std::vector<glm::vec3>> RebaseDetail(
    std::span<const glm::vec3>     saved,
    std::span<const glm::vec3>     reference,
    std::span<const glm::vec3>     refined,
    std::span<const std::uint32_t> quads,
    std::stop_token                stop = {});
}
#endif
