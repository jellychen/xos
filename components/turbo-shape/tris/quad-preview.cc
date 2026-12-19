/**
 * @file quad-preview.cc
 * @brief Compares the complete input before allowing an organic candidate to be audited again.
 */

#include "quad-preview.h"

#include "tris.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace XOS::TS {

/**
 * @brief Compares every index and component, including the sign of zero used by angle functions.
 * @param input Mesh that may have been edited in place since the previous preview.
 * @param triangles Requested sampling triangle count.
 * @return True for an unchanged source and density.
 */
bool QuadPreview::Matches(const Tris& input, size_t triangles) const {
    if (!layout_ || triangles != triangles_ || indices_ != input.Indices()) {
        return false;
    }
    return std::ranges::equal(vertices_, input.Vertices(), [](const auto& a, const auto& b) {
        for (int j = 0; j < 3; ++j) {
            if (std::bit_cast<uint32_t>(a[j]) != std::bit_cast<uint32_t>(b[j])) {
                return false;
            }
        }
        return true;
    });
}

/**
 * @brief Copies a verified layout without sharing mutable buffers with the caller.
 * @param input Mesh used to generate the layout.
 * @param triangles Density used by the field solver.
 * @param output Certified all-quad result.
 */
void QuadPreview::Save(const Tris& input, size_t triangles, const Soup& output) {
    QuadPreview next;
    next.vertices_  = input.Vertices();
    next.indices_   = input.Indices();
    next.triangles_ = triangles;
    next.layout_    = output.MakeSnapshot();
    *this           = std::move(next);
}

/**
 * @brief Releases the privately held snapshot and source buffers.
 */
void QuadPreview::Clear() noexcept {
    *this = QuadPreview{};
}
}
