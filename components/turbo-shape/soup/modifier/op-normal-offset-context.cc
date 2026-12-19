/**
 * @file op-normal-offset-context.cc
 * @brief Op normal offset context for polygon soup.
 */

#include "op-normal-offset-context.h"

#include "base/parallel/parallel.h"

#include <cmath>

namespace XOS::TS {

/**
 * @brief Retains shared ownership of the soup for the lifetime of this soup normal offset context.
 * @param soup Shared soup handle.
 * @throws std::invalid_argument Soup == nullptr.
 */
SoupNormalOffsetContext::SoupNormalOffsetContext(std::shared_ptr<Soup> soup) {
    if (!soup) {
        throw std::invalid_argument("soup == nullptr");
    }
    soup_ = std::move(soup);
}

/**
 * @brief Returns the current displacement.
 * @return Offset.
 */
float SoupNormalOffsetContext::Offset() const {
    return offset_;
}

/**
 * @brief Updates the offset.
 * @param offset Displacement or starting offset.
 */
void SoupNormalOffsetContext::SetOffset(float offset) {
    if (!std::isfinite(offset) || vs_.empty() || !soup_ ||
        soup_->VerticesCount() != vertex_count_) {
        return;
    }
    if (offset_ == offset) {
        return;
    }

    auto positions = soup_->vertices_;
    /*
     * The preview can omit stationary vertices. Only the recorded changes
     * participate in the parallel loop, with one writer per affected vertex.
     */
    XOS::TS::Base::ParallelFor(vs_.size(), 5120, [&](size_t index) {
        const auto& v        = vs_[index];
        positions[v.vertex_] = offset == 0 ? v.start_ : v.start_ + v.dir_ * offset;
    });
    if (soup_->TryCommitPositions(positions)) {
        offset_ = offset;
    }
}

}
