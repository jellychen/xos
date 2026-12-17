/**
 * @file tris-from-soup.cc
 * @brief Tris from soup for triangle mesh.
 */

#include "tris.h"

#include "soup/tess/triangulator.h"

namespace XOS::TS {

/**
 * @brief Creates the from soup.
 * @param soup Polygon soup borrowed for the operation.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Tris> Tris::MakeFromSoup(Soup* soup) {
    SoupTrianglesIndicesContainer triangles;
    if (!SoupTriangulator::Perform(soup, &triangles, true, TriangulationMode::CHECKED)) {
        return nullptr;
    }

    /*
     * The validated triangle stream already has the correct winding and
     * contains every source face. Preserve all indices, including padded input.
     */
    auto        result  = std::make_shared<Tris>();
    const auto  points  = soup->Vertices().View();
    const auto& indices = triangles.Indices();
    result->vertices_.assign(points.begin(), points.end());
    result->indices_.assign(indices.Data(), indices.Data() + indices.Count());
    return result;
}

}
