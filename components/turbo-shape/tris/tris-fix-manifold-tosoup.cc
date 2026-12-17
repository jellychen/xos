/**
 * @file tris-fix-manifold-tosoup.cc
 * @brief Rebuilds manifold vertex fans before publishing a repaired triangle soup.
 */

#include "tris.h"

#include "manifold.h"

namespace XOS::TS {

/**
 * @brief Separates singular triangle fans before exporting the unchanged triangle geometry.
 * @return Independently checked soup or null for invalid input.
 */
std::shared_ptr<Soup> Tris::FixManifoldAndToSoup() const {
    const auto result = TrisManifold::Repair(*this);
    auto       soup   = result ? result->ToSoup() : nullptr;
    return soup && soup->Check() && soup->FacesCount() * 3 == result->IndicesCount() &&
                   soup->IsManifoldSurface()
               ? soup
               : nullptr;
}
}
