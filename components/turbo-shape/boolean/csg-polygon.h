/**
 * @file csg-polygon.h
 * @brief Csg polygon for solid boolean operations.
 */

#ifndef TS_BOOLEAN_CSG_POLYGON_H
#define TS_BOOLEAN_CSG_POLYGON_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "base/parameters-scoped.h"
#include "constants.h"
#include "boundary.h"

namespace XOS::TS {

class CsgPolygonMeshAdapter;

/**
 * @brief CSG polygon for boundary representation booleans.
 */
class CsgPolygon final : public XOS::TS::Base::Noncopyable {
    friend class CsgPolygonBuilder;
    friend bool ComputeParts(
        const CsgPolygon&        a,
        const CsgPolygon&        b,
        std::vector<CsgPolygon>& parts,
        Boolean                  op);

    /**
     * @brief Evaluates the requested operation using the current inputs.
     * @param a First operand.
     * @param b Second operand.
     * @param result Destination for the result.
     * @param op Operation to perform.
     * @return True on success, false if the input or operation is invalid.
     */
    friend bool Compute(CsgPolygon* a, CsgPolygon* b, CsgPolygon* result, Boolean op);

public:

    /**
     * @brief Initializes the CSG polygon with its default state.
     */
    CsgPolygon();

    /**
     * @brief Transfers the CSG polygon state from another instance.
     * @param other Instance whose contents can be moved.
     */
    CsgPolygon(CsgPolygon&& other) noexcept;

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    CsgPolygon& operator=(CsgPolygon&& other) noexcept;

    /**
     * @brief Releases the resources held by this CSG polygon.
     */
    ~CsgPolygon();

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    CsgPolygon* GetPtr() {
        return this;
    }

    /**
     * @brief Checks whether the CSG polygon contains no elements.
     * @return True when the active range is empty.
     */
    [[nodiscard]] bool Empty() const noexcept;

    /**
     * @brief Counts the stored vertices.
     * @return Number of active vertices.
     */
    [[nodiscard]] size_t VerticesCount() const noexcept;

    /**
     * @brief Counts the stored polygons.
     * @return Number of active polygons.
     */
    [[nodiscard]] size_t FacesCount() const noexcept;

    /**
     * @brief Resets the transform.
     */
    void ResetTransform();

    /**
     * @brief Updates the transform.
     * @param mat4 Mat4.
     * @return True on success, false if the input or operation is invalid.
     */
    bool SetTransform(const glm::mat4& mat4);

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param mat4 Mat4.
     * @return True if the requested operation succeeds.
     */
    bool Transform(const glm::mat4& mat4);

    /**
     * @brief Updates the transform with parameters.
     * @return True on success, false if the input or operation is invalid.
     */
    bool SetTransformWithParameters();

    /**
     * @brief Transforms the with scoped parameters.
     * @return True if the requested operation succeeds.
     */
    bool TransformWithScopedParameters();

    /**
     * @brief Emits indexed vertices and polygon loops through the supplied adapter.
     * @param adapter Adapter.
     * @return True if the requested operation succeeds.
     */
    bool LoopAsMeshSoup(CsgPolygonMeshAdapter* adapter) const;

private:

    /**
     * @brief Shared ownership of the boundary.
     */
    std::shared_ptr<const Detail::Boundary> boundary_;

    /**
     * @brief Current transform.
     */
    glm::dmat4 current_transform_{1.0};

    /**
     * @brief Retrieves the materialize of the CSG polygon.
     * @return Shared ownership of the resulting boundary.
     */
    [[nodiscard]] std::shared_ptr<const Detail::Boundary> Materialize() const;
};

}

#endif
