/**
 * @file vertex-stencil.cc
 * @brief Composes convex vertex stencils while bounding duplicate contributions.
 */

#include "vertex-stencil.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Base {

/**
 * @brief Initializes a single-source reference.
 * @param version Control mesh identity.
 * @param vertex Control point index.
 */
VertexStencil::VertexStencil(uint64_t version, uint32_t vertex)
    : version_(version), point_{vertex, 1} {
}

/**
 * @brief Resolves only terms belonging to the requested control mesh.
 * @param version Bound control mesh identity.
 * @return Immutable terms for the lifetime of this stencil.
 */
std::span<const VertexSource> VertexStencil::Sources(uint64_t version) const noexcept {
    if (!version || version_ != version) {
        return {};
    }
    if (terms_) {
        return *terms_;
    }
    return point_.vertex_ == UINT32_MAX ? std::span<const VertexSource>{}
                                        : std::span<const VertexSource>{&point_, 1};
}

/**
 * @brief Compares values that can be safely shared by a property page.
 * @param other Other optional source reference.
 * @return True for identical inline values or shared terms.
 */
bool VertexStencil::operator==(const VertexStencil& other) const noexcept {
    return version_ == other.version_ && point_.vertex_ == other.point_.vertex_ &&
           terms_ == other.terms_;
}

/**
 * @brief Combines repeated ancestors before storing a new interpolation.
 * @param inputs Current control stencils.
 * @param factors Optional coefficients in input order.
 * @return Unresolved if any required parent is missing.
 */
VertexStencil VertexStencil::Blend(
    std::span<const VertexStencil> inputs,
    std::span<const double>        factors) {
    if (inputs.empty() || (!factors.empty() && inputs.size() != factors.size())) {
        return {};
    }
    const auto version = inputs.front().version_;
    auto       terms   = std::make_shared<std::vector<VertexSource>>();
    double     sum     = 0;
    for (size_t i = 0; i < inputs.size(); ++i) {
        const double factor  = factors.empty() ? 1 : factors[i];
        const auto   sources = inputs[i].Sources(version);
        if (sources.empty() || !std::isfinite(factor) || factor < 0) {
            return {};
        }
        if (factor > 0) {
            for (const auto& term : sources) {
                terms->push_back({term.vertex_, term.factor_ * factor});
            }
            sum += factor;
        }
    }
    if (!(sum > 0 && std::isfinite(sum))) {
        return {};
    }

    /*
     * Keep the number of terms bounded by the number of distinct ancestors
     * even across many consecutive splits and merges.
     */
    std::ranges::sort(*terms, {}, &VertexSource::vertex_);
    size_t count = 0;
    for (const auto term : *terms) {
        if (count && (*terms)[count - 1].vertex_ == term.vertex_) {
            (*terms)[count - 1].factor_ += term.factor_ / sum;
        } else {
            (*terms)[count++] = {term.vertex_, term.factor_ / sum};
        }
    }
    if (count == 1) {
        return {version, terms->front().vertex_};
    }
    terms->resize(count);
    VertexStencil result;
    result.version_ = version;
    result.terms_   = std::move(terms);
    return result;
}

}
