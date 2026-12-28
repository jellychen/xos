/**
 * @file order.cc
 * @brief Linear-time spatial ordering of sculpt vertices by interleaved coordinate bits.
 */

#include "order.h"
#include "surface/mesh.h"

#include "sculpter/stroke/batch.h"

#include <array>
#include <cstdint>

namespace XOS::TS::Sculpter::Detail {

namespace {

/**
 * @brief Associates an original vertex with its quantized spatial key.
 */
struct Entry {
    /**
     * @brief Live mesh handle independent of sort order.
     */
    Surface::Vertex vertex_;

    /**
     * @brief Thirty interleaved bits, ten from each axis.
     */
    uint32_t key_;
};

/**
 * @brief Inserts two zero bits between adjacent bits of one coordinate.
 * @param value Integer between zero and 1023.
 * @return Ten bits in every third position of a 32-bit word.
 */
uint32_t Spread(uint32_t value) noexcept {
    value = (value | value << 16) & 0x030000FFu;
    value = (value | value << 8) & 0x0300F00Fu;
    value = (value | value << 4) & 0x030C30C3u;
    return (value | value << 2) & 0x09249249u;
}

}

/**
 * @brief Uses three stable radix passes instead of recursively sorting individual subranges.
 * @param mesh Nonempty validated input with optional deleted vertex slots.
 * @return Shared spatial ordering. Exact distances always use the original coordinates.
 */
std::shared_ptr<const std::vector<Surface::Vertex>> SortSlots(const auto& mesh, size_t count) {
    auto result = std::make_shared<std::vector<Surface::Vertex>>();
    result->reserve(count);
    auto live  = mesh.Vertices();
    auto lower = Position(mesh, *live.begin()), upper = lower;
    for (auto vertex : live) {
        const auto position = Position(mesh, vertex);
        lower               = glm::min(lower, position);
        upper               = glm::max(upper, position);
        result->push_back(vertex);
    }

    /*
     * Zero spans on planar patches map to a single bucket. Only the sorting keys
     * are quantized, so coincident buckets never remove vertices from a query.
     */
    const auto range = upper - lower;
    glm::dvec3 scale(0.0);
    for (int axis = 0; axis < 3; ++axis) {
        if (range[axis] > 0.0) {
            scale[axis] = 1023.0 / range[axis];
        }
    }
    std::vector<Entry> keys(result->size()), scratch(keys.size());
    SculptFor(keys.size(), 8192, [&](size_t i) {
        const auto vertex = (*result)[i];
        const auto q      = glm::clamp((Position(mesh, vertex) - lower) * scale, 0.0, 1023.0);
        const auto code   = Spread(static_cast<uint32_t>(q.x)) |
                          (Spread(static_cast<uint32_t>(q.y)) << 1) |
                          (Spread(static_cast<uint32_t>(q.z)) << 2);
        keys[i] = {vertex, code};
    });

    for (unsigned shift = 0; shift < 30; shift += 10) {
        std::array<size_t, 1024> offsets{};
        const auto bucket = [shift](const Entry& entry) { return (entry.key_ >> shift) & 1023u; };
        for (const auto& entry : keys) {
            ++offsets[bucket(entry)];
        }
        size_t first = 0;
        for (auto& offset : offsets) {
            const auto count = offset;
            offset           = first;
            first += count;
        }
        for (const auto& entry : keys) {
            scratch[offsets[bucket(entry)]++] = entry;
        }
        keys.swap(scratch);
    }
    for (size_t i = 0; i < keys.size(); ++i) {
        (*result)[i] = keys[i].vertex_;
    }
    return result;
}

std::shared_ptr<const std::vector<Surface::Vertex>> SpatialOrder(const Surface::Mesh& mesh) {
    return SortSlots(mesh, mesh.VerticesCount());
}

std::shared_ptr<const std::vector<Surface::Vertex>> SpatialOrder(const SculptMesh& mesh) {
    return SortSlots(mesh, mesh.rings_->live_);
}
}
