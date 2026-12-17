/**
 * @file op-normal-offset-context.cc
 * @brief Op normal offset context for polygon soup.
 */

#include "op-normal-offset-context.h"

#include "base/parallel/parallel.h"
#include "base/containers/mem-barrier.h"

namespace XOS::TS {

/**
 * @brief Minimum element count before work is split between worker threads.
 */
const static size_t kParallelThreshold = 10240;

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
    if (XOS::TS::Base::Equal(offset_, offset)) {
        return;
    }

    if (vs_.empty() || !soup_ || soup_->Empty()) {
        return;
    }

    auto&      vertices      = soup_->vertices_;
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    offset_ = offset;

#ifndef TS_SERIAL
    if (verticesCount < kParallelThreshold) {
#endif

        for (const auto& v : vs_) {
            if (v.vertex_ >= verticesCount) {
                continue;
            }

            vertices[v.vertex_] = v.start_ + v.dir_ * offset;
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

                    vertices[v.vertex_] = v.start_ + v.dir_ * offset;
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
