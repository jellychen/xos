/**
 * @file mesh-3d-creased-normals.h
 * @brief Mesh 3d creased normals for geometry primitives.
 */

#ifndef TS_BASE_MATH_MESH_3D_CREASED_NORMALS_H
#define TS_BASE_MATH_MESH_3D_CREASED_NORMALS_H

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace XOS::TS::Math {

class Mesh3D;

/**
 * @brief Builds indexed or expanded normals grouped by crease angle.
 */
class Mesh3DCreasedNormals {
public:

    /**
     * @brief Default crease angle.
     */
    static constexpr float default_crease_angle_ = 1.0471975511965976f;

    /**
     * @brief Initializes the mesh3D creased normals with its default state.
     */
    Mesh3DCreasedNormals();

    /**
     * @brief Builds the mesh3D creased normals from the current inputs.
     * @param vertices Vertex data in traversal order.
     * @param indices Ordered index buffer.
     * @param creaseAngleRadians Crease angle radians.
     * @param indexed Flag controlling indexed.
     * @param opacities Opacities.
     * @param paints Paints.
     * @param cornerNormals Corner normals.
     */
    void Build(
        std::span<const float>    vertices,
        std::span<const uint32_t> indices,
        float                     creaseAngleRadians = default_crease_angle_,
        bool                      indexed            = false,
        std::span<const float>    opacities          = {},
        std::span<const float>    paints             = {},
        std::span<const float>    cornerNormals      = {});

    /**
     * @brief Builds the mesh3D creased normals from the current inputs.
     * @param mesh Surface mesh borrowed for the operation.
     * @param creaseAngleRadians Crease angle radians.
     * @param indexed Flag controlling indexed.
     */
    void Build(
        const Mesh3D* mesh,
        float         creaseAngleRadians = default_crease_angle_,
        bool          indexed            = false);

    /**
     * @brief Retrieves the vertices.
     * @return Borrowed pointer to the vertices, valid while its owner retains the storage.
     */
    [[nodiscard]] const std::vector<float>* GetVertices() const noexcept;

    /**
     * @brief Retrieves the indices.
     * @return Borrowed pointer to the indices, valid while its owner retains the storage.
     */
    [[nodiscard]] const std::vector<uint32_t>* GetIndices() const noexcept;

    /**
     * @brief Retrieves the normals.
     * @return Borrowed pointer to the normals, valid while its owner retains the storage.
     */
    [[nodiscard]] const std::vector<float>* GetNormals() const noexcept;

    /**
     * @brief Retrieves the opacities.
     * @return Borrowed pointer to the opacities, valid while its owner retains the storage.
     */
    [[nodiscard]] const std::vector<float>* GetOpacities() const noexcept;

    /**
     * @brief Retrieves the paints.
     * @return Borrowed pointer to the paints, valid while its owner retains the storage.
     */
    [[nodiscard]] const std::vector<float>* GetPaints() const noexcept;

private:

    /**
     * @brief Validates the input.
     * @param vertices Vertex data in traversal order.
     * @param indices Ordered index buffer.
     */
    void ValidateInput(std::span<const float> vertices, std::span<const uint32_t> indices) const;

    /**
     * @brief Expands the triangles.
     * @param vertices Vertex data in traversal order.
     * @param indices Ordered index buffer.
     * @param calculateNormals Flag controlling calculate normals.
     */
    void ExpandTriangles(
        std::span<const float>    vertices,
        std::span<const uint32_t> indices,
        bool                      calculateNormals);

    /**
     * @brief Builds the position groups.
     * @param sourceIndices Source indices.
     * @param sourceVertexCount Source vertex count.
     */
    void BuildPositionGroups(
        std::span<const uint32_t> sourceIndices,
        std::size_t               sourceVertexCount);

    /**
     * @brief Builds the corner normals.
     * @param indexed Flag controlling indexed.
     */
    void BuildCornerNormals(bool indexed);

    /**
     * @brief Crease dot.
     */
    float crease_dot_ = 0.5f;

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<float> vertices_;

    /**
     * @brief Indices into the associated vertex or element storage.
     */
    std::vector<uint32_t> indices_;

    /**
     * @brief Surface normals in element order.
     */
    std::vector<float> normals_;

    /**
     * @brief Opacities in storage order.
     */
    std::vector<float> opacities_;

    /**
     * @brief Paints in storage order.
     */
    std::vector<float> paints_;

    /**
     * @brief Corner groups in storage order.
     */
    std::vector<uint32_t> corner_groups_;

    /**
     * @brief Group offsets in storage order.
     */
    std::vector<uint32_t> group_offsets_;

    /**
     * @brief Grouped corners in storage order.
     */
    std::vector<uint32_t> grouped_corners_;

    /**
     * @brief Face normals in storage order.
     */
    std::vector<float> face_normals_;

    /**
     * @brief Face areas in storage order.
     */
    std::vector<double> face_areas_;

    /**
     * @brief Number of group entries.
     */
    std::size_t group_count_ = 0;
};

}

#endif
