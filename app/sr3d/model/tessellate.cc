/**
 * @file tessellate.cc
 * @brief Translate immutable edit rings to the Turbo Shape tessellator.
 */
#include "tessellate.h"
#include "soup/soup.h"
#include "soup/tess/triangulator.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
bool Tessellate(const Cage& data, TS::SoupTrianglesIndicesContainer& triangles) {
    const auto n = data.offsets_.size() - 1;
    TS::Soup   soup(data.points_.size(), 0, 0, 0, 0, data.corners_.size(), n, n, 0);
    std::copy(data.points_.begin(), data.points_.end(), soup.Vertices().View().begin());
    std::copy(data.corners_.begin(), data.corners_.end(), soup.FacesIndices().View().begin());
    for (std::size_t i = 0; i < n; ++i) {
        soup.FacesVerticesStart().View()[i] = data.offsets_[i];
        soup.FacesVerticesCount().View()[i] = data.Face(i).size();
    }
    return TS::SoupTriangulator::PerformReadOnly(&soup, &triangles);
}
}
