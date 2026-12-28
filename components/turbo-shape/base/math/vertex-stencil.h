/**
 * @file vertex-stencil.h
 * @brief Tracks optional rest-vertex provenance across geometry operations.
 */

#ifndef TS_BASE_MATH_VERTEX_STENCIL_H
#define TS_BASE_MATH_VERTEX_STENCIL_H

#include "vertex-source.h"

#include <memory>
#include <span>
#include <vector>

namespace XOS::TS::Base {

/**
 * @brief Name of the optional per-vertex source attribute.
 */
inline constexpr char kVertexStencil[] = "v:topo:stencil";

/**
 * @brief Single-source vertices need no allocation. Blends share immutable sparse terms.
 */
class VertexStencil final {
public:

    /**
     * @brief Constructs a source reference, or an unresolved entry by default.
     * @param version Nonzero identity of the source mesh.
     * @param vertex Logical source index.
     */
    VertexStencil(uint64_t version = 0, uint32_t vertex = UINT32_MAX);

    /**
     * @brief Composes stencils while preserving their common original domain.
     * @param inputs Nonempty source list.
     * @param factors Optional nonnegative coefficients. Empty requests equal weights.
     * @return Normalized stencil or an unresolved entry for mixed or missing origins.
     */
    [[nodiscard]] static VertexStencil Blend(
        std::span<const VertexStencil> inputs,
        std::span<const double>        factors = {});

    /**
     * @brief Obtains source coefficients relative to a retained version.
     * @param version Expected original mesh identity.
     * @return View borrowed from this object, empty for missing or obsolete origins.
     */
    [[nodiscard]] std::span<const VertexSource> Sources(uint64_t version) const noexcept;

    /**
     * @brief Compares storage identity for copy-on-write property updates.
     * @param other Another stencil.
     * @return True for the same original point or shared coefficient list.
     */
    [[nodiscard]] bool operator==(const VertexStencil& other) const noexcept;

private:

    /**
     * @brief Identity of the control mesh, zero for an unresolved entry.
     */
    uint64_t version_ = 0;

    /**
     * @brief Inline point for copied and extruded vertices.
     */
    VertexSource point_;

    /**
     * @brief Only interpolated points require an external coefficient list.
     */
    std::shared_ptr<const std::vector<VertexSource>> terms_;
};

}

#endif
