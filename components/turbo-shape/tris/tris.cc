/**
 * @file tris.cc
 * @brief Tris for triangle mesh.
 */

#include "tris.h"

#include "base/parallel/parallel.h"
#include "base/containers/mem-barrier.h"

namespace XOS::TS {

/**
 * @brief Minimum element count before work is split between worker threads.
 */
static constexpr size_t kParallelThreshold = 4096;

/**
 * @brief Initializes the tris from the supplied parameters.
 * @param verticesCount Number of stored vertices.
 * @param indicesCount Number of valid index entries.
 */
Tris::Tris(size_t verticesCount, size_t indicesCount) {
    vertices_.resize(verticesCount);
    indices_.resize(indicesCount);
}

/**
 * @brief Transfers the tris state from another instance.
 * @param other Instance whose contents can be moved.
 */
Tris::Tris(Tris&& other) {
    operator=(std::move(other));
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
Tris& Tris::operator=(Tris&& other) {
    vertices_ = std::move(other.vertices_);
    indices_  = std::move(other.indices_);
    return *this;
}

/**
 * @brief Checks whether the tris contains no elements.
 * @return True when the active range is empty.
 */
bool Tris::Empty() const {
    return vertices_.empty();
}

/**
 * @brief Discards the current contents.
 */
void Tris::Clear() {
    vertices_.clear();
    indices_.clear();
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 */
void Tris::Transform(const glm::mat4& matrix) {
    if (XOS::TS::Math::IsIdentity(matrix)) {
        return;
    }

    auto count = vertices_.size();

#ifndef TS_SERIAL
    if (count < kParallelThreshold) {
#endif

        for (auto& v : vertices_) {
            v = XOS::TS::Math::Transform(matrix, v, true);
        }

        return;

#ifndef TS_SERIAL
    }

    int concurrency = XOS::TS::Base::Concurrency();
    assert(concurrency > 0);
    XOS::TS::Base::TaskGroup jobs;
    auto                     step = (unsigned int)std::ceil(count / (float)concurrency);

    XOS::TS::Base::MemBarrier::Store();

    for (int i = 0; i < concurrency; ++i) {
        unsigned int s = i * step, c = step;
        if (s + c > count) {
            c = count - s;
        }

        jobs.Run([&, i, s, c] {
            XOS::TS::Base::MemBarrier::Load();

            for (int j = s; j < s + c; ++j) {
                auto& ref = vertices_[j];
                ref       = XOS::TS::Math::Transform(matrix, ref, true);
            }

            XOS::TS::Base::MemBarrier::Store();
        });
    }

    jobs.Wait();

    XOS::TS::Base::MemBarrier::Load();

#endif
}

const std::vector<glm::vec3>& Tris::Vertices() const {
    return vertices_;
}

const std::vector<uint32_t>& Tris::Indices() const {
    return indices_;
}

size_t Tris::VerticesCount() const {
    return vertices_.size();
}

size_t Tris::IndicesCount() const {
    return indices_.size();
}

}
