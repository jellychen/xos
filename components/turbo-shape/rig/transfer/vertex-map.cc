/**
 * @file vertex-map.cc
 * @brief Constructs source stencils without borrowing mutable mesh data.
 */

#include "vertex-map.h"

#include <array>
#include <cmath>
#include <functional>

namespace XOS::TS::Rig {

/**
 * @brief Captures the version used for all subsequent source references.
 * @param rest Immutable original mesh.
 */
VertexMap::VertexMap(const Soup& rest) : version_(rest.GetUID()), count_(rest.Vertices().Count()) {
}

/**
 * @brief Preserves every original logical vertex.
 * @return False for nonempty maps or inputs too large for vertex indices.
 */
bool VertexMap::Identity() {
    if (offsets_.size() != 1 || count_ > UINT32_MAX) {
        return false;
    }
    offsets_.reserve(count_ + 1);
    sources_.reserve(count_);
    for (uint32_t v = 0; v < count_; ++v) {
        sources_.push_back({v, 1});
        offsets_.push_back(sources_.size());
    }
    return true;
}

/**
 * @brief Preserves a single original logical vertex.
 * @param vertex Source index.
 * @return True on success.
 */
bool VertexMap::Copy(uint32_t vertex) {
    const Source source{vertex, 1};
    return Blend({&source, 1});
}

/**
 * @brief Generates the two linear basis coefficients.
 * @param first Source at fraction zero.
 * @param second Source at fraction one.
 * @param t Edge fraction.
 * @return True if the source row is valid.
 */
bool VertexMap::Edge(uint32_t first, uint32_t second, double t) {
    const std::array<Source, 2> pair{
        {{first, 1 - t}, {second, t}}
    };
    return Blend(pair);
}

/**
 * @brief Validates the entire stencil before extending the map.
 * @param sources Borrowed row, possibly from this map.
 * @return False without appending any invalid data.
 */
bool VertexMap::Blend(std::span<const Source> sources) {
    double total = 0;
    for (const auto& source : sources) {
        if (source.vertex_ >= count_ || !std::isfinite(source.factor_) || source.factor_ < 0) {
            return false;
        }
        total += source.factor_;
    }
    if (std::abs(total - 1) > 1e-6 || offsets_.size() > UINT32_MAX) {
        return false;
    }

    /*
     * A caller may reuse Row() as the source of a new extrusion.
     * Copy such a span before growing its underlying allocation.
     */
    std::vector<Source> owned;
    if (!sources_.empty() && !std::less{}(sources.data(), sources_.data()) &&
        std::less{}(sources.data(), sources_.data() + sources_.size())) {
        owned.assign(sources.begin(), sources.end());
        sources = owned;
    }
    offsets_.push_back(sources_.size());
    try {
        sources_.insert(sources_.end(), sources.begin(), sources.end());
    } catch (...) {
        offsets_.pop_back();
        throw;
    }
    offsets_.back() = sources_.size();
    return true;
}

/**
 * @brief Borrows a row of source vertices.
 * @param vertex Target index.
 * @return Packed source contributions or an empty view.
 */
std::span<const Source> VertexMap::Row(uint32_t vertex) const noexcept {
    if (size_t(vertex) + 1 >= offsets_.size()) {
        return {};
    }
    return std::span(sources_).subspan(offsets_[vertex], offsets_[vertex + 1] - offsets_[vertex]);
}

/**
 * @brief Prevents replay on an unrelated rest version with matching counts.
 * @param rest Source expected by the session.
 * @param count New logical vertex count.
 * @return True for a complete map from this source.
 */
bool VertexMap::Matches(const Soup& rest, size_t count) const noexcept {
    return rest.GetUID() == version_ && rest.Vertices().Count() == count_ && !offsets_.empty() &&
           offsets_.size() - 1 == count;
}

}
