/**
 * @file op-noise-gaussian.cc
 * @brief Displaces live vertices in the original random sampling order.
 */

#include "op.h"

#include "base/containers/random.h"
#include "surface/operator/vertex-motion.h"

#include <chrono>
#include <cmath>
#include <random>

namespace XOS::TS::Surface::VertexOps {

namespace {

/**
 * @brief Samples the signed Gaussian multiplier before the three independent axes.
 * @param p Original coordinates, including for repeated selected handles.
 * @param engine Time-seeded generator local to this operation.
 * @param distribution Normal distribution retaining its cached second sample.
 * @param amplitude Signed displacement length.
 * @return Target position. Nonfinite results are rejected by the caller before publication.
 */
Point Displaced(
    Point                             p,
    std::default_random_engine&       engine,
    std::normal_distribution<double>& distribution,
    float                             amplitude) {
    const double    offset = distribution(engine);
    const glm::vec3 direction{
        float(Base::RandomFloat(-1.0f, 1.0f) * offset),
        float(Base::RandomFloat(-1.0f, 1.0f) * offset),
        float(Base::RandomFloat(-1.0f, 1.0f) * offset)};
    const auto delta = glm::normalize(direction) * amplitude;
    p[0] += delta.x;
    p[1] += delta.y;
    p[2] += delta.z;
    return p;
}

}

/**
 * @brief Streams the entire live selection without allocating a target per vertex.
 * @param sigma Positive standard deviation.
 * @param amplitude Signed displacement length.
 * @return False without publishing partial coordinates on an invalid sample.
 */
bool OP::NoiseGaussian(float sigma, float amplitude) {
    if (!mesh_ || !mesh_->VerticesCount() || !std::isfinite(sigma) || !std::isfinite(amplitude) ||
        sigma <= 0 || Base::IsZero(sigma)) {
        return false;
    }

    /*
     * Only the coordinate directory is staged. A rejected random sample releases
     * its pages without publishing any of the preceding offsets.
     */
    const auto seed =
        static_cast<unsigned>(std::chrono::system_clock::now().time_since_epoch().count());
    std::default_random_engine       engine(seed);
    std::normal_distribution<double> distribution(0.0, sigma);
    return mesh_->EditPositions([&](VertexProperty<Point> points) {
        for (const auto vertex : mesh_->Vertices()) {
            const auto p = Displaced(points[vertex], engine, distribution, amplitude);
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) {
                return false;
            }
            points.Set(vertex, p);
        }
        return true;
    });
}

/**
 * @brief Applies independent offsets to a sparse selection with last-request precedence.
 * @param vertices Borrowed handles in sampling order.
 * @param count Number of requests.
 * @param sigma Positive standard deviation.
 * @param amplitude Signed displacement length.
 * @return False without writes for invalid handles, parameters or targets.
 */
bool OP::NoiseGaussian(const Vertex* vertices, size_t count, float sigma, float amplitude) {
    if (!mesh_ || !vertices || count == 0 || !std::isfinite(sigma) || !std::isfinite(amplitude) ||
        sigma <= 0 || Base::IsZero(sigma)) {
        return false;
    }

    /*
     * Each occurrence uses the original coordinate. Commit only after the last
     * handle and target have been accepted.
     */
    const auto seed =
        static_cast<unsigned>(std::chrono::system_clock::now().time_since_epoch().count());
    std::default_random_engine       engine(seed);
    std::normal_distribution<double> distribution(0.0, sigma);
    Surface::Detail::VertexMotion    motion(*mesh_);
    motion.Reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const auto vertex = vertices[i];
        if (!mesh_->Available(vertex)) {
            return false;
        }
        motion.Set(vertex, Displaced(mesh_->GetPosition(vertex), engine, distribution, amplitude));
    }
    return motion.Apply();
}

}
