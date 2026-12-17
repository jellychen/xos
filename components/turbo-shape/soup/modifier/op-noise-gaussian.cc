/**
 * @file op-noise-gaussian.cc
 * @brief Op noise gaussian for polygon soup.
 */

#include "op.h"

#include "base/containers/random.h"
#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Applies the noise gaussian operation to the current selection.
 * @param sigma Standard deviation.
 * @param amplitude Noise amplitude.
 * @return True if the requested operation succeeds.
 */
bool SoupOP::NoiseGaussian(float sigma, float amplitude) {
    if (!soup_ || soup_->Empty() || XOS::TS::Base::IsZero(amplitude)) {
        return false;
    }
    sigma = std::max(0.01f, sigma);

    /*
     * Define random generator with Gaussian distribution.
     */
    const double mean = 0.0;

    /*
     * Construct a trivial random generator engine from a time-based seed:.
     */
    unsigned int seed = (unsigned int)std::chrono::system_clock::now().time_since_epoch().count();
    std::default_random_engine       generator(seed);
    std::normal_distribution<double> distribution(mean, sigma);

    auto&      vertices      = soup_->vertices_;
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    for (size_t i = 0; i < verticesCount; ++i) {
        double     offset = distribution(generator);
        float      dirX   = XOS::TS::Base::RandomFloat(-1.0f, 1.0f) * offset;
        float      dirY   = XOS::TS::Base::RandomFloat(-1.0f, 1.0f) * offset;
        float      dirZ   = XOS::TS::Base::RandomFloat(-1.0f, 1.0f) * offset;
        glm::vec3  dir    = {dirX, dirY, dirZ};
        const auto length = glm::length(dir);
        if (XOS::TS::Base::IsZero(length)) {
            continue;
        }
        dir /= length;
        glm::vec3 dirOffset = dir * amplitude;

        vertices[i] += dirOffset;
    }

    soup_->vertices_normal_.Clear();
    soup_->faces_normal_.Clear();

    return true;
}

}
