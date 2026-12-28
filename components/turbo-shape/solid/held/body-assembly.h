/**
 * @file body-assembly.h
 * @brief Edits a single planar shell before its canonical reconstruction.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_BODY_ASSEMBLY_H
#define TS_SOLID_HELD_BODY_ASSEMBLY_H

#include "assembly-edge.h"
#include "assembly-face.h"
#include "body-record.h"

#include <span>

namespace XOS::TS::Solid {

/**
 * @brief Detached planar edit with stable slot numbers until HeldKernel::Assemble.
 * @details Reset a face slot to remove it. Append new faces or reuse shared edges.
 * Unused edges and vertices disappear when the assembly is finished.
 */
struct BodyAssembly {
    /**
     * @brief Uniform model tolerance for generated lines and vertices, in model units.
     */
    double tolerance_ = 2.e-5;

    /**
     * @brief Vertex positions and individual position tolerances, with matching indices.
     */
    std::vector<glm::dvec3> vertices_;
    std::vector<double>     vertex_tolerances_;

    /**
     * @brief Editable edges and face slots, including any deleted faces.
     */
    std::vector<AssemblyEdge>                edges_;
    std::vector<std::optional<AssemblyFace>> faces_;

    /**
     * @brief Detaches all directed trims and original parameter boxes.
     * @param source Immutable input record.
     * @return Independent assembly or no value for invalid or unsupported geometry.
     */
    [[nodiscard]] static std::optional<BodyAssembly> FromRecord(const BodyRecord& source);

    /**
     * @brief Appends a finite point using the assembly tolerance.
     * @param point World coordinates.
     * @return Stable vertex index, empty on invalid input.
     */
    [[nodiscard]] std::optional<std::uint32_t> Vertex(glm::dvec3 point);

    /**
     * @brief Adds a straight edge whose length exceeds the assembly tolerance.
     * @param a Start vertex.
     * @param b End vertex.
     * @return New edge index or no value when endpoints cannot define a line.
     */
    [[nodiscard]] std::optional<std::uint32_t> Line(std::uint32_t a, std::uint32_t b);

    /**
     * @brief Propagates all parent edge origins without duplicates.
     * @param edge Newly made edge.
     * @param parent Edge of which it is a piece, in assembly numbering.
     */
    void Piece(std::uint32_t edge, std::uint32_t parent);

    /**
     * @brief Resolves start and end in the loop's direction.
     * @param use Directed occurrence.
     * @return Vertex indices or no value on an unknown edge.
     */
    [[nodiscard]] std::optional<glm::uvec2> Ends(const AssemblyUse& use) const noexcept;

    /**
     * @brief Reverses the walk, leaving trims in positive edge parameter order.
     * @param loop Directed occurrences of a single ring.
     */
    static void Reverse(std::span<AssemblyUse> loop) noexcept;
};

}

#endif
