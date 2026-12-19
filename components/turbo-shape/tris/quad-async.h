/**
 * @file quad-async.h
 * @brief Schedules quadrilateral remeshing with ownership of the input and result.
 */

#ifndef TS_TRIS_QUAD_ASYNC_H
#define TS_TRIS_QUAD_ASYNC_H

#include "quad-options.h"
#include "quad-report.h"
#include "base/containers/noncopyable.h"
#include "base/parallel/parallel.h"
#include "tris.h"

#include <atomic>
#include <exception>
#include <memory>

namespace XOS::TS {

/**
 * @brief Runs one quadrangulation at a time. Destruction joins a pending conversion.
 * @details Call Convert and GetSoup from the owning thread. Other threads may poll IsFinish.
 */
class TrisQuadAsync final : public Base::Noncopyable {
public:

    /**
     * @brief Retains the source triangle mesh across jobs.
     * @param tris Shared source that must remain unchanged while a conversion runs.
     * @throws std::runtime_error If the input is null.
     */
    TrisQuadAsync(std::shared_ptr<Tris> tris);

    /**
     * @brief Waits until the worker no longer accesses the instance.
     */
    ~TrisQuadAsync();

    /**
     * @brief Borrows the current converter without changing ownership.
     * @return Pointer valid for the lifetime of this instance.
     */
    [[nodiscard]] TrisQuadAsync* GetPtr() noexcept {
        return this;
    }

    /**
     * @brief Schedules watertight reconstruction with default feature protection.
     * @param maxFaces Maximum number of quads across all shells.
     * @return True if the job was accepted.
     */
    [[nodiscard]] bool Convert(size_t maxFaces) {
        return Convert(QuadOptions{.max_faces_ = maxFaces});
    }

    /**
     * @brief Schedules watertight reconstruction with a private copy of the options.
     * @param options Omit to estimate a budget from the input geometry.
     * @return True if the job was accepted.
     */
    [[nodiscard]] bool Convert(const QuadOptions& options = {}) {
        return Schedule(options, true);
    }

    /**
     * @brief Joins the previous job and submits a new conversion.
     * @param targetFaces Positive target number of quadrilaterals.
     * @param preserveSharp Whether to constrain creases.
     * @param preserveBoundary Whether to lock open contours.
     * @param adaptiveScale Whether to vary grid spacing with curvature.
     * @param minimumCostFlow Whether to optimize the cost of the integer assignment.
     * @return True if the job was accepted. A serial build completes it before returning.
     */
    [[nodiscard]] bool Convert(
        int  targetFaces,
        bool preserveSharp,
        bool preserveBoundary,
        bool adaptiveScale,
        bool minimumCostFlow);

    /**
     * @brief Queries completion without blocking.
     * @return True if the last job finished, including a worker failure.
     */
    [[nodiscard]] bool IsFinish() const noexcept;

    /**
     * @brief Waits for the worker and propagates its exception, if any.
     * @return Shared output, or null if the geometry could not be converted.
     */
    [[nodiscard]] std::shared_ptr<Soup> GetSoup();

    /**
     * @brief Joins the worker and retrieves its final budget and measurements.
     * @return Copy of the completed report, including a possible rejection.
     */
    [[nodiscard]] QuadReport Report();

private:

    /**
     * @brief Publishes completion after the converter has finished all checks.
     * @param options Captured conversion settings.
     * @param closed Whether to require a closed solid.
     * @return True if a job was submitted.
     */
    bool Schedule(const QuadOptions& options, bool closed);

    /**
     * @brief Input retained across jobs and the last published output.
     */
    std::shared_ptr<Tris> tris_;
    std::shared_ptr<Soup> soup_;
    QuadReport            report_;

    /**
     * @brief Job lifetime, worker exception and release-acquire completion flag.
     */
    Base::TaskGroup    tasks_;
    std::exception_ptr error_;
    std::atomic<bool>  finished_{false};
};

}

#endif
