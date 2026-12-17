/**
 * @file op-taper-context.cc
 * @brief Op taper context for polygon soup.
 */

#include "op-taper-context.h"

namespace XOS::TS {

/**
 * @brief Retains shared ownership of the soup for the lifetime of this soup taper context.
 * @param soup Shared soup handle.
 * @throws std::invalid_argument Soup is invalid.
 */
SoupTaperContext::SoupTaperContext(std::shared_ptr<Soup> soup) {
    if (!soup) {
        throw std::invalid_argument("soup is invalid");
    }
    soup_ = std::move(soup);
}

/**
 * @brief Reports the current relative displacement.
 * @return Percent offset.
 */
float SoupTaperContext::PercentOffset() const {
    return percent_;
}

/**
 * @brief Updates the displacement relative to the reference length.
 * @param percent Relative amount as a fraction of the reference value.
 */
void SoupTaperContext::SetPercentOffset(float percent) {
    if (vs_.empty() || !soup_ || soup_->Empty()) {
        return;
    }

    /*
     * Percent.
     */
    percent = std::clamp(percent, 0.0f, 1.0f);
    if (XOS::TS::Base::Equal(percent, percent_)) {
        return;
    }

    percent_ = percent;

    auto&      vertices      = soup_->vertices_;
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    for (const auto& v : vs_) {
        if (v.vertex_ >= verticesCount) {
            continue;
        }

        vertices[v.vertex_] = v.start_ + percent * v.dir_;
    }

    soup_->vertices_normal_.Clear();
    soup_->faces_normal_.Clear();
}

}
