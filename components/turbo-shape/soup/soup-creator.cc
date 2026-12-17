/**
 * @file soup-creator.cc
 * @brief Soup creator for polygon soup.
 */

#include "soup-creator.h"

namespace XOS::TS {

/**
 * @brief Reports the number of reserve vertices.
 * @param count Number of entries to process.
 */
void SoupCreator::ReserveVerticesCount(size_t count) {
    vertices_.Reserve(count);
}

/**
 * @brief Reports the number of reserve vertices color.
 * @param count Number of entries to process.
 */
void SoupCreator::ReserveVerticesColorCount(size_t count) {
    vertices_color_.Reserve(count);
}

/**
 * @brief Reports the number of reserve faces.
 * @param count Number of entries to process.
 */
void SoupCreator::ReserveFacesCount(size_t count) {
    faces_indices_.Reserve(3 * count);
    faces_vertices_start_.Reserve(count);
    faces_vertices_count_.Reserve(count);
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return Index assigned to the new element.
 */
uint32_t SoupCreator::AddVertex(float x, float y, float z) {
    vertices_.Push();
    auto& ref = vertices_.Back();
    ref.x     = x;
    ref.y     = y;
    ref.z     = z;
    return vertices_.Count() - 1;
}

/**
 * @brief Appends a vertex at the supplied position.
 * @param v3 Fourth vertex.
 * @return Index assigned to the new element.
 */
uint32_t SoupCreator::AddVertex(const glm::vec3& v3) {
    vertices_.Push();
    vertices_.Back() = v3;
    return vertices_.Count() - 1;
}

/**
 * @brief Adds the color.
 * @param r Radius in model units.
 * @param g Float used for this operation.
 * @param b Second operand.
 */
void SoupCreator::AddColor(float r, float g, float b) {
    vertices_color_.Push();
    auto& ref = vertices_color_.Back();
    ref.x     = r;
    ref.y     = g;
    ref.z     = b;
}

/**
 * @brief Appends one triangle with the given winding.
 * @param i0 First corner in boundary order.
 * @param i1 Second corner in boundary order.
 * @param i2 Third corner in boundary order.
 * @return Index assigned to the new element.
 * @throws std::runtime_error Index >= vertices_.Count().
 */
uint32_t SoupCreator::AddTriangle(uint32_t i0, uint32_t i1, uint32_t i2) {
    if (i0 >= vertices_.Count() || i1 >= vertices_.Count() || i2 >= vertices_.Count()) {
        throw std::runtime_error("index >= vertices_.Count()");
    }
    faces_vertices_start_.Push(faces_indices_.Count());
    faces_indices_.Push(i0);
    faces_indices_.Push(i1);
    faces_indices_.Push(i2);
    faces_vertices_count_.Push(3);
    return faces_vertices_count_.Count() - 1;
}

/**
 * @brief Appends one quadrilateral with the given winding.
 * @param i0 First corner in boundary order.
 * @param i1 Second corner in boundary order.
 * @param i2 Third corner in boundary order.
 * @param i3 Fourth corner in boundary order.
 * @return Index assigned to the new element.
 * @throws std::runtime_error Index >= vertices_.Count().
 */
uint32_t SoupCreator::AddQuad(uint32_t i0, uint32_t i1, uint32_t i2, uint32_t i3) {
    if (i0 >= vertices_.Count() || i1 >= vertices_.Count() || i2 >= vertices_.Count() ||
        i3 >= vertices_.Count()) {
        throw std::runtime_error("index >= vertices_.Count()");
    }
    faces_vertices_start_.Push(faces_indices_.Count());
    faces_indices_.Push(i0);
    faces_indices_.Push(i1);
    faces_indices_.Push(i2);
    faces_indices_.Push(i3);
    faces_vertices_count_.Push(4);
    return faces_vertices_count_.Count() - 1;
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param vertices Vertex data in traversal order.
 * @param count Number of entries to process.
 * @return Index assigned to the new element.
 */
uint32_t SoupCreator::AddFace(const int* vertices, size_t count) {
    assert(vertices && count >= 3);
    faces_vertices_start_.Push(faces_indices_.Count());
    for (size_t i = 0; i < count; ++i) {
        assert(vertices[i] >= 0);
        faces_indices_.Push((unsigned int)vertices[i]);
    }
    faces_vertices_count_.Push(count);
    return faces_vertices_count_.Count() - 1;
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param vertices Vertex data in traversal order.
 * @param count Number of entries to process.
 * @return Index assigned to the new element.
 * @throws std::runtime_error Index >= vertices_.Count().
 */
uint32_t SoupCreator::AddFace(const uint32_t* vertices, size_t count) {
    assert(vertices && count >= 3);
    faces_vertices_start_.Push(faces_indices_.Count());
    for (size_t i = 0; i < count; ++i) {
        auto index = vertices[i];
        if (index >= vertices_.Count()) {
            throw std::runtime_error("index >= vertices_.Count()");
        }
        faces_indices_.Push(index);
    }
    faces_vertices_count_.Push(count);
    return faces_vertices_count_.Count() - 1;
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param vertices Vertex data in traversal order.
 * @return Index assigned to the new element.
 */
uint32_t SoupCreator::AddFace(const std::vector<int>& vertices) {
    return AddFace(vertices.data(), vertices.size());
}

/**
 * @brief Adds the face manual begin.
 * @param count Number of entries to process.
 */
void SoupCreator::AddFaceManualBegin(size_t count) {
    assert(count >= 3);
    faces_vertices_start_.Push(faces_indices_.Count());
    faces_vertices_count_.Push(count);
}

/**
 * @brief Adds the face manual vertex index.
 * @param index Zero-based element index.
 */
void SoupCreator::AddFaceManualVertexIndex(uint32_t index) {
    faces_indices_.Push((unsigned int)index);
}

/**
 * @brief Adds the face manual end.
 */
void SoupCreator::AddFaceManualEnd() {
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 */
void SoupCreator::Transform(const glm::mat4& matrix) {
    glm::vec4 p0 = {0, 0, 0, 1};
    for (size_t i = 0; i < vertices_.Count(); ++i) {
        auto& ref = vertices_.At(i);
        p0.x      = ref.x;
        p0.y      = ref.y;
        p0.z      = ref.z;

        auto p1 = matrix * p0;
        ref.x   = p1.x / p1.w;
        ref.y   = p1.y / p1.w;
        ref.z   = p1.z / p1.w;
    }
}

/**
 * @brief Appends a polygon with the supplied corner order.
 * @param vertices Vertex data in traversal order.
 * @return Index assigned to the new element.
 */
uint32_t SoupCreator::AddFace(const std::vector<uint32_t>& vertices) {
    return AddFace(vertices.data(), vertices.size());
}

/**
 * @brief Builds the soup creator from the current inputs.
 * @param soup Polygon soup borrowed for the operation.
 * @return True on success, false if the input or operation is invalid.
 * @throws std::runtime_error Vertices_color_ not match vertices_.
 */
bool SoupCreator::Build(Soup* soup) {
    if (nullptr == soup) {
        return false;
    }

    if (!vertices_color_.Empty()) {
        auto c0 = vertices_color_.Count();
        auto c1 = vertices_.Count();
        if (c0 != c1) {
            throw std::runtime_error("vertices_color_ not match vertices_");
        }
    }

    soup->Clear();

    Span::TransferOwnership(vertices_, soup->vertices_);
    Span::TransferOwnership(vertices_color_, soup->vertices_color_);
    Span::TransferOwnership(faces_indices_, soup->faces_indices_);
    Span::TransferOwnership(faces_vertices_start_, soup->faces_vertices_start_);
    Span::TransferOwnership(faces_vertices_count_, soup->faces_vertices_count_);

    return true;
}

/**
 * @brief Builds the soup creator from the current inputs.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Soup> SoupCreator::Build() {
    if (faces_indices_.Empty() || vertices_.Empty()) {
        return {};
    }

    auto soup = std::make_shared<Soup>();
    if (!Build(soup.get())) {
        return {};
    }

    return soup;
}

}
