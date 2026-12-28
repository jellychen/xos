/**
 * @file mesh-view.cc
 * @brief Read vertex attributes independently of triangle traversal order.
 */

#include "mesh-view.h"

#include "query.h"
#include "../bvh-layout.h"

namespace XOS::Parallix {

namespace {
/**
 * @brief Choose the vertex block without trusting offsets from the table.
 * @param mesh Original mesh metadata.
 * @param vertex Original vertex identifier.
 * @param velocity Select optional velocities instead of positions.
 * @return Three attribute components or zero on an invalid access.
 * @throws std::logic_error For invalid scope or operand types.
 */
Vector3 Attribute(const MeshView& mesh, Value vertex, bool velocity) {
    const auto table     = mesh.table_;
    const auto size      = WordCount(table);
    const auto base      = Detail::MeshPayload(table);
    const auto available = Select(base < size, size - base, UInt(0));
    const auto indexed =
        mesh.face_count_ <=
        Select(
            UInt(0) < available, (available - UInt(1)) / UInt(Detail::kIndexedFaceWords), UInt(0));
    const auto start     = base + mesh.face_count_ * UInt(Detail::kIndexedFaceWords) + UInt(1);
    const auto remaining = Select(start < size, size - start, UInt(0));
    const auto address =
        velocity ? start + mesh.point_count_ * UInt(3) : Select(indexed, start, base);
    const auto length =
        velocity ? Select(mesh.point_count_ <= remaining / UInt(6), mesh.point_count_, UInt(0))
                 : mesh.point_count_;
    const auto index = Select(vertex < length, address + vertex * UInt(3), size);
    return {
        AsFloat(ReadWord(table, index)),
        AsFloat(ReadWord(table, index + UInt(1))),
        AsFloat(ReadWord(table, index + UInt(2)))};
}
}  // namespace

/**
 * @brief Resolve a flat triangle corner.
 * @param corner Three times the face ID plus the local vertex.
 * @return Original vertex ID or UINT32_MAX for a missing corner.
 * @throws std::logic_error For invalid scope or operand types.
 */
Value MeshView::Index(Value corner) const {
    return MeshGetIndex(table_, corner);
}

/**
 * @brief Read an original position by vertex ID.
 * @param vertex Original point index.
 * @return XYZ position, or zero outside the vertex array.
 * @throws std::logic_error For invalid scope or operand types.
 */
Vector3 MeshView::Point(Value vertex) const {
    return Attribute(*this, vertex, false);
}

/**
 * @brief Read an original velocity by vertex ID.
 * @param vertex Original point index.
 * @return XYZ velocity, or zero outside the velocity array.
 * @throws std::logic_error For invalid scope or operand types.
 */
Vector3 MeshView::Velocity(Value vertex) const {
    return Attribute(*this, vertex, true);
}

/**
 * @brief Inspect original positions, velocities and corner indices.
 * @param table Triangle hierarchy, optionally built on the device.
 * @return A read-only mesh view with triangle and vertex counts.
 * @throws std::logic_error For invalid scope or operand types.
 */
MeshView MeshGet(Value table) {
    /*
     * Triangle soups have implicit sequential point IDs. Indexed meshes
     * include a point count after the last corner ID, even for zero faces.
     */
    const auto base      = Detail::MeshPayload(table);
    const auto size      = WordCount(table);
    const auto length    = Select(base < size, size - base, UInt(0));
    const auto declared  = ReadWord(table, UInt(1));
    const auto faces     = Select(declared <= length / UInt(Detail::kFaceWords), declared, UInt(0));
    const auto indexed   = faces <= length / UInt(Detail::kIndexedFaceWords);
    const auto offset    = faces * UInt(Detail::kIndexedFaceWords);
    const auto remaining = Select(indexed, length - offset, UInt(0));
    const auto raw       = ReadWord(table, base + offset);
    const auto points    = Select(raw <= (remaining - UInt(1)) / UInt(3), raw, UInt(0));
    return {table, faces, Select(UInt(0) < remaining, points, faces * UInt(3))};
}

}  // namespace XOS::Parallix
