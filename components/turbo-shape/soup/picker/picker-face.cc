/**
 * @file picker-face.cc
 * @brief Picker face for polygon soup.
 */

#include "picker.h"

#include "base/parallel/parallel.h"
#include "base/containers/mem-barrier.h"
#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Minimum element count before work is split between worker threads.
 */
const static size_t kParallelThreshold = 10240;

/**
 * @brief Finds the face under the supplied picking ray.
 * @param ray Query ray in model coordinates.
 * @param multithreading Whether to schedule independent partitions concurrently.
 * @return True if a matching element was found.
 */
bool SoupPicker::PickFace(const XOS::TS::Math3D::Ray& ray, bool multithreading) {
    face_                = -1;
    face_indices_offset_ = 0;
    face_indices_count_  = 0;
    distance_            = std::numeric_limits<float>::max();
    intersect_           = {0, 0, 0};

    if (!soup_ || soup_->Empty()) {
        return false;
    }

    const auto& vertices              = soup_->Vertices();
    const auto& facesVerticesCount    = soup_->FacesVerticesCount();
    const auto& facesVerticesStart    = soup_->FacesVerticesStart();
    const auto& facesIndices          = soup_->FacesIndices();
    bool        hasFacesVerticesStart = !facesVerticesStart.Empty();

    size_t facesCount = soup_->FacesCount();
    assert(facesCount > 0);

#ifndef TS_SERIAL
    if (multithreading && facesCount >= kParallelThreshold) {
        soup_->CalcFacesVerticesStartIfNeed();

        /**
         * @brief Result for polygon soup.
         */
        struct Result {
            /**
             * @brief Face associated with this record.
             */
            int face_ = -1;

            /**
             * @brief Distance.
             */
            float distance_ = std::numeric_limits<float>::max();

            /**
             * @brief Intersect.
             */
            glm::vec3 intersect_;
        };

        std::array<Result, 32> slots;

        int concurrency = std::min<int>(slots.size(), XOS::TS::Base::Concurrency());
        assert(concurrency > 0);
        XOS::TS::Base::TaskGroup jobs;
        auto                     step = (unsigned int)std::ceil(facesCount / (float)concurrency);

        XOS::TS::Base::MemBarrier::Store();

        for (int i = 0; i < concurrency; ++i) {
            unsigned int s = i * step, c = step;
            if (s + c > facesCount) {
                c = facesCount - s;
            }

            jobs.Run([&, i, s, c] {
                XOS::TS::Base::MemBarrier::Load();

                auto& result = slots[i];

                glm::vec3 intersect;

                for (int j = 0; j < c; ++j) {
                    auto index = s + j;

                    auto offset = facesVerticesStart[index];
                    auto count  = facesVerticesCount[index];

                    if (count < 3) {
                        continue;
                    }

                    if (!IntersectFace(ray, offset, count)) {
                        continue;
                    }

                    auto plane = ApproximatePlane(offset, count);

                    if (!ray.Intersect(plane, &intersect, true)) {
                        continue;
                    }

                    auto distance = glm::distance(intersect, ray.Origin());
                    if (distance > result.distance_) {
                        continue;
                    }

                    result.distance_  = distance;
                    result.face_      = index;
                    result.intersect_ = intersect;
                }

                XOS::TS::Base::MemBarrier::Store();
            });
        }

        jobs.Wait();

        XOS::TS::Base::MemBarrier::Load();

        distance_ = std::numeric_limits<float>::max();
        for (int i = 0; i < concurrency; ++i) {
            auto& slot = slots[i];

            if (slot.face_ < 0) {
                continue;
            }

            if (slot.distance_ >= distance_) {
                continue;
            }

            face_                = slot.face_;
            face_indices_offset_ = facesVerticesStart[face_];
            face_indices_count_  = facesVerticesCount[face_];
            distance_            = slot.distance_;
            intersect_           = slot.intersect_;
        }

    } else {
#endif

        glm::vec3 intersect;

        size_t offset = 0;
        for (size_t i = 0; i < facesCount; ++i) {
            auto count = facesVerticesCount[i];

            if (count >= 3) {
                if (hasFacesVerticesStart) {
                    offset = facesVerticesStart[i];
                }

                if (IntersectFace(ray, offset, count)) {
                    auto plane = ApproximatePlane(offset, count);

                    if (!ray.Intersect(plane, &intersect, true)) {
                        continue;
                    }

                    auto distance = glm::distance(intersect, ray.Origin());
                    if (distance > distance_) {
                        continue;
                    }

                    face_                = i;
                    face_indices_offset_ = offset;
                    face_indices_count_  = count;
                    distance_            = distance;
                    intersect_           = intersect;
                }
            }

            if (!hasFacesVerticesStart) {
                offset += count;
            }
        }

#ifndef TS_SERIAL
    }
#endif

    return face_ >= 0;
}

bool SoupPicker::PickFace(
    const XOS::TS::Math3D::Ray& ray,
    size_t                      faceIndex,
    size_t                      offset,
    size_t                      count) {
    if (count < 3) {
        return false;
    }

    if (!IntersectFace(ray, offset, count)) {
        return false;
    }

    auto plane = ApproximatePlane(offset, count);

    glm::vec3 intersect;

    if (!ray.Intersect(plane, &intersect, true)) {
        return false;
    }

    auto distance = glm::distance(intersect, ray.Origin());
    if (distance >= distance_) {
        return false;
    }

    face_                = faceIndex;
    face_indices_offset_ = offset;
    face_indices_count_  = count;
    distance_            = distance;
    intersect_           = intersect;

    return true;
}

bool SoupPicker::IntersectFace(const XOS::TS::Math3D::Ray& ray, size_t offset, size_t count) {
    if (!soup_ || soup_->Empty() || count < 3) {
        return false;
    }

    const auto& vertices     = soup_->Vertices();
    const auto& facesIndices = soup_->FacesIndices();

    if (offset + count > facesIndices.Count()) {
        return false;
    }

    auto relative = XOS::TS::Math3D::Ray::RELATIVE::Z;
    for (size_t i = 0; i < count; ++i) {
        auto        a = offset + i;
        auto        b = offset + (i + 1) % count;
        const auto& s = vertices[facesIndices[a]];
        const auto& t = vertices[facesIndices[b]];
        if (XOS::TS::Math::Equals(s, t)) {
            continue;
        }

        auto r = ray.CalcRelative(s, t);
        if (XOS::TS::Math3D::Ray::RELATIVE::Z == r) {
            continue;
        } else {
            if (XOS::TS::Math3D::Ray::RELATIVE::Z == relative) {
                relative = r;
            } else if (relative != r) {
                return false;
            }
        }
    }

    return true;
}

}
