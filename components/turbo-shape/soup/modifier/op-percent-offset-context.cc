/**
 * @file op-percent-offset-context.cc
 * @brief Op percent offset context for polygon soup.
 */

#include "op-percent-offset-context.h"

#include "base/parallel/parallel.h"

#include <cmath>

namespace XOS::TS {

/**
 * @brief Retains shared ownership of the soup for the lifetime of this soup percent offset
 * context.
 * @param soup Shared soup handle.
 * @throws std::invalid_argument Soup is invalid.
 */
SoupPercentOffsetContext::SoupPercentOffsetContext(std::shared_ptr<Soup> soup) {
    if (!soup) {
        throw std::invalid_argument("soup is invalid");
    }
    soup_ = std::move(soup);
}

/**
 * @brief Reports the current relative displacement.
 * @return Percent offset.
 */
float SoupPercentOffsetContext::PercentOffset() const {
    return percent_;
}

/**
 * @brief Updates the displacement relative to the reference length.
 * @param percent Relative amount as a fraction of the reference value.
 */
void SoupPercentOffsetContext::SetPercentOffset(float percent) {
    if (!std::isfinite(percent) || vs_.empty() || !soup_ ||
        soup_->VerticesCount() != vertex_count_) {
        return;
    }
    percent = std::clamp(percent, 0.0f, 1.0f);
    if (percent_ == percent) {
        return;
    }

    auto positions = soup_->vertices_;
    /*
     * The preview can omit stationary vertices. Only the recorded changes
     * participate in the parallel loop, with one writer per affected vertex.
     */
    XOS::TS::Base::ParallelFor(vs_.size(), 5120, [&](size_t index) {
        const auto& v = vs_[index];
        positions[v.vertex_] =
            percent == 0 ? v.start_ : v.start_ * (1.0f - percent) + v.target_ * percent;
    });
    if (soup_->TryCommitPositions(positions)) {
        percent_ = percent;
    }
}

}
