/**
 * @file quad-async.cc
 * @brief Synchronizes background remeshing and forwards errors to the owning thread.
 */

#include "quad-async.h"

#include "quad.h"

#include <algorithm>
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
    return Schedule(
        QuadOptions{
            .max_faces_         = size_t(std::max(0, targetFaces)),
            .preserve_sharp_    = preserveSharp,
            .preserve_boundary_ = preserveBoundary,
            .adaptive_scale_    = adaptiveScale,
            .minimum_cost_flow_ = minimumCostFlow},
        false);
}

/**
 * @brief Runs the same acceptance checks in serial and parallel builds.
 * @param options Settings copied into the worker.
 * @param closed Use the solid-only API.
 * @return True on successful submission.
 */
bool TrisQuadAsync::Schedule(const QuadOptions& options, bool closed) {
    tasks_.Wait();
    error_ = nullptr;
    soup_.reset();
    report_ = {};
    finished_.store(false, std::memory_order_release);
    if (tris_->Empty() || options.max_faces_ == 0) {
        report_.status_ = QuadStatus::INVALID_INPUT;
        finished_.store(true, std::memory_order_release);
        return false;
    }

    tasks_.Run([this, options, closed] {
        try {
            TrisQuad quad(tris_);
            if (closed ? quad.Convert(options)
                       : quad.Convert(
                             int(*options.max_faces_),
                             options.preserve_sharp_,
                             options.preserve_boundary_,
                             options.adaptive_scale_,
                             options.minimum_cost_flow_)) {
                soup_ = quad.GetSoup();
            }
            report_ = quad.Report();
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

/**
 * @brief Waits before copying the measurements so no field races the worker.
 * @return Last completed report.
 */
QuadReport TrisQuadAsync::Report() {
    (void)GetSoup();
    return report_;
}

}
