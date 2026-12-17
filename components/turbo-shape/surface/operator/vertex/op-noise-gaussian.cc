/**
 * @file op-noise-gaussian.cc
 * @brief Op noise gaussian for halfedge mesh.
 */

#include "op.h"

#include "base/containers/random.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Applies the noise gaussian operation to the current selection.
 * @param sigma Standard deviation.
 * @param amplitude Noise amplitude.
 * @return True if the requested operation succeeds.
 */
bool OP::NoiseGaussian(float sigma, float amplitude) {
    if (!mesh_ || sigma <= 0 || XOS::TS::Base::IsZero(sigma)) {
        return false;
    }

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
    auto                             points = mesh_->GetVertexProperty<Point>("v:point");

    for (auto v : mesh_->Vertices()) {
        /*
         * Generate a random offset.
         */
        double offset = distribution(generator);

        /*
         * Generate a random direction.
         */
        float dirX = XOS::TS::Base::RandomFloat(-1.0f, 1.0f) * offset;
        float dirY = XOS::TS::Base::RandomFloat(-1.0f, 1.0f) * offset;
        float dirZ = XOS::TS::Base::RandomFloat(-1.0f, 1.0f) * offset;

        /*
         * Normalize the direction.
         */
        glm::vec3 dir       = glm::normalize(glm::vec3(dirX, dirY, dirZ));
        glm::vec3 dirOffset = dir * amplitude;

        auto newPoint = points[v];

        newPoint[0] += dirOffset.x;
        newPoint[1] += dirOffset.y;
        newPoint[2] += dirOffset.z;

        points(v, true) = newPoint;
    }

    return true;
}

/**
 * @brief Applies the noise gaussian operation to the current selection.
 * @param vertices Vertex data in traversal order.
 * @param count Number of entries to process.
 * @param sigma Standard deviation.
 * @param amplitude Noise amplitude.
 * @return True if the requested operation succeeds.
 */
bool OP::NoiseGaussian(const Vertex* vertices, size_t count, float sigma, float amplitude) {
    if (!mesh_ || !vertices || count == 0 || sigma <= 0 || XOS::TS::Base::IsZero(sigma)) {
        return false;
    }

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
    auto                             points = mesh_->GetVertexProperty<Point>("v:point");

    for (size_t i = 0; i < count; ++i) {
        const auto& v = vertices[i];

        /*
         * Skip vertices that are not valid or are deleted.
         */
        if (!mesh_->IsValid(v) || mesh_->IsDeleted(v)) {
            continue;
        }

        /*
         * Generate a random offset.
         */
        double offset = distribution(generator);

        /*
         * Generate a random direction.
         */
        float dirX = XOS::TS::Base::RandomFloat(-1.0f, 1.0f) * offset;
        float dirY = XOS::TS::Base::RandomFloat(-1.0f, 1.0f) * offset;
        float dirZ = XOS::TS::Base::RandomFloat(-1.0f, 1.0f) * offset;

        /*
         * Normalize the direction.
         */
        glm::vec3 dir       = glm::normalize(glm::vec3(dirX, dirY, dirZ));
        glm::vec3 dirOffset = dir * amplitude;

        auto newPoint = points[v];

        newPoint[0] += dirOffset.x;
        newPoint[1] += dirOffset.y;
        newPoint[2] += dirOffset.z;

        points(v, true) = newPoint;
    }

    return true;
}

}
