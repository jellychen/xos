/**
 * @file quad-async.cc
 * @brief Synchronizes background remeshing and forwards errors to the owning thread.
 */

#include "quad-async.h"

#include "quad.h"

#include <stdexcept>
#include <utility>

namespace XOS::TS {

/**
 * @brief Holds the input until all submitted jobs have joined.
 * @param tris Shared source mesh.
 * @throws std::runtime_error If the input is null.
 */
TrisQuadAsync::TrisQuadAsync(std::shared_ptr<Tris> tris) : tris_(std::move(tris)) {
    if (!tris_) {
        throw std::runtime_error("Missing triangle input");
    }
}

/**
 * @brief Joins before the worker's result and status fields are destroyed.
 */
TrisQuadAsync::~TrisQuadAsync() {
    tasks_.Wait();
}

/**
 * @brief Publishes one conversion at a time and signals completion even after failure.
 * @param targetFaces Positive target face count.
 * @param preserveSharp Whether to constrain creases.
 * @param preserveBoundary Whether to lock open contours.
 * @param adaptiveScale Whether to refine the lattice in curved regions.
 * @param minimumCostFlow Whether to request a minimum-cost integer solution.
 * @return True if the task was submitted.
 */
bool TrisQuadAsync::Convert(
    int  targetFaces,
    bool preserveSharp,
    bool preserveBoundary,
    bool adaptiveScale,
    bool minimumCostFlow) {
    tasks_.Wait();
    error_ = nullptr;
    soup_.reset();
    finished_.store(false, std::memory_order_release);
    if (tris_->Empty() || targetFaces <= 0) {
        return false;
    }

    tasks_.Run([this,
                targetFaces,
                preserveSharp,
                preserveBoundary,
                adaptiveScale,
                minimumCostFlow] {
        try {
            TrisQuad quad(tris_);
            if (quad.Convert(
                    targetFaces, preserveSharp, preserveBoundary, adaptiveScale, minimumCostFlow)) {
                soup_ = quad.GetSoup();
            }
        } catch (...) {
            error_ = std::current_exception();
        }
        finished_.store(true, std::memory_order_release);
    });
    return true;
}

/**
 * @brief Observes completion without touching a partially populated output.
 * @return True once the worker has published its result or exception.
 */
bool TrisQuadAsync::IsFinish() const noexcept {
    return finished_.load(std::memory_order_acquire);
}

/**
 * @brief Synchronizes with the pending worker before reading its output.
 * @return Shared result or null when the conversion rejected the input.
 */
std::shared_ptr<Soup> TrisQuadAsync::GetSoup() {
    tasks_.Wait();
    if (error_) {
        std::rethrow_exception(error_);
    }

    return soup_;
}

}
