/**
 * @file tagged-body.h
 * @brief Borrows double-precision body meshes for 3MF export with source face labels.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_TAGGED_BODY_H
#define TS_SOLID_IO_TAGGED_BODY_H

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief One Z-up body in millimeters. Input arrays are borrowed only during serialization.
 * @details Supply a welded, consistently oriented mesh and original zero-based face indices.
 * The writer validates index bounds, edge use and vertex links. It does not test
 * self-intersections.
 */
struct TaggedBody {
    /**
     * @brief Optional UTF-8 body name without control characters.
     */
    std::string_view name_;

    /**
     * @brief Double positions and counterclockwise triangle indices.
     */
    std::span<const glm::dvec3> positions_;
    std::span<const glm::uvec3> triangles_;

    /**
     * @brief One original face index per triangle, and total faces including unsampled faces.
     */
    std::span<const std::uint32_t> face_ids_;
    std::uint32_t                  face_count_ = 0;
};

/**
 * @brief Encodes one or more tagged bodies as a 3MF package with deterministic ordering.
 * @param bodies Nonempty input, borrowed until return.
 * @param output Receives the entire binary archive only on success.
 * @return False for invalid topology, tags, encoding or size.
 */
[[nodiscard]] bool SaveTagged3mf(std::span<const TaggedBody> bodies, std::string& output);

/**
 * @brief Publishes a complete tagged 3MF to a single file.
 * @param bodies Nonempty input, borrowed until return.
 * @param path Exact destination file.
 * @return False without replacing the destination when validation or writing fails.
 */
[[nodiscard]] bool SaveTagged3mfFile(
    std::span<const TaggedBody>  bodies,
    const std::filesystem::path& path);

}

#endif
