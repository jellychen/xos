/**
 * @file tris-to-soup.cc
 * @brief Tris to soup for triangle mesh.
 */

#include "tris.h"

#include "soup/soup-creator.h"

namespace XOS::TS {

/**
 * @brief Exports positions and indexed polygon loops into a soup.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Soup> Tris::ToSoup() const {
    const auto vs = VerticesCount();
    const auto is = IndicesCount();
    if (vs == 0) {
        return nullptr;
    }

    size_t facesCount = 0;
    if (is > 0) {
        facesCount = is / 3;
    } else {
        facesCount = vs / 3;
    }

    SoupCreator creator;
    creator.ReserveVerticesCount(vs);
    creator.ReserveFacesCount(facesCount);

    for (const auto& v : vertices_) {
        creator.AddVertex(v);
    }

    for (size_t i = 0; i < facesCount; ++i) {
        uint32_t i0, i1, i2;
        if (is > 0) {
            i0 = indices_[i * 3];
            i1 = indices_[i * 3 + 1];
            i2 = indices_[i * 3 + 2];
        } else {
            i0 = i * 3;
            i1 = i * 3 + 1;
            i2 = i * 3 + 2;
        }
        creator.AddTriangle(i0, i1, i2);
    }

    return creator.Build();
}

}
