/**
 * @file op-percent-offset-context.cc
 * @brief Op percent offset context for polygon soup.
 */

#include "op-percent-offset-context.h"

#include "base/parallel/parallel.h"
#include "base/containers/mem-barrier.h"

namespace XOS::TS {

/**
 * @brief Minimum element count before work is split between worker threads.
 */
const static size_t kParallelThreshold = 10240;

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

#ifndef TS_SERIAL
    if (verticesCount < kParallelThreshold) {
#endif

        for (const auto& v : vs_) {
            if (v.vertex_ >= verticesCount) {
                continue;
            }

            vertices[v.vertex_] = v.start_ * (1.0f - percent) + v.target_ * percent;
        }
#ifndef TS_SERIAL
    } else {
        int concurrency = XOS::TS::Base::Concurrency();
        assert(concurrency > 0);
        XOS::TS::Base::TaskGroup jobs;
        auto                     step = (unsigned int)std::ceil(verticesCount / (float)concurrency);

        XOS::TS::Base::MemBarrier::Store();

        for (int i = 0; i < concurrency; ++i) {
            unsigned int s = i * step, c = step;
            if (s + c > verticesCount) {
                c = verticesCount - s;
            }

            jobs.Run([&, i, s, c] {
                XOS::TS::Base::MemBarrier::Load();

                for (auto j = s; j < s + c; ++j) {
                    auto& v = vs_[j];

                    if (v.vertex_ >= verticesCount) {
                        continue;
                    }

                    vertices[v.vertex_] = v.start_ * (1.0f - percent) + v.target_ * percent;
                }

                XOS::TS::Base::MemBarrier::Store();
            });
        }

        jobs.Wait();

        XOS::TS::Base::MemBarrier::Load();
    }

#endif

    soup_->vertices_normal_.Clear();
    soup_->faces_normal_.Clear();
}

}
