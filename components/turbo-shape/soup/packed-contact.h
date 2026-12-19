/**
 * @file packed-contact.h
 * @brief Detects unintended contacts on validated packed triangle and quad meshes.
 */

#ifndef TS_SOUP_PACKED_CONTACT_H
#define TS_SOUP_PACKED_CONTACT_H

#include <cstdint>
#include <span>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Checks shared features and nonlocal collisions using the modeling diagonals.
 * @pre Input connectivity, corner indices and positions must already be validated.
 * @param points Borrowed vertex array.
 * @param indices Flat stream with quads followed by triangles.
 * @param quads Number of leading quadrilaterals.
 * @param decomposition Optional output triangle indices, usable only on success.
 * @return True if triangles only meet along intended shared features.
 */
[[nodiscard]] bool EmbeddedPolygons(
    std::span<const glm::vec3> points,
    std::span<const uint32_t>  indices,
    size_t                     quads,
    std::vector<uint32_t>*     decomposition = nullptr);

/**
 * @brief Collects every quad involved in a contact, without stopping after the first hit.
 * @pre Each face has four valid indices and topology has already been checked.
 * @param points Read-only positions at publication precision.
 * @param indices Packed quadrilateral indices.
 * @param hits One flag per quad, reset and then set for every conflicting face.
 * @param flipOpposed Switch the diagonal when the two selected triangle normals oppose.
 * @return True if all quad triangles were valid and free of unexpected contact.
 */
[[nodiscard]] bool MarkQuadContacts(
    std::span<const glm::vec3> points,
    std::span<const uint32_t>  indices,
    std::span<unsigned char>   hits,
    bool                       flipOpposed = false);

}

#endif
