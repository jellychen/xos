/**
 * @file skia-oracle.h
 * @brief Matched CPU and GPU reference comparisons for the smoke matrix.
 */
#ifndef XOS_PICASSO_BENCHMARK_XPU_SKIA_ORACLE_H
#define XOS_PICASSO_BENCHMARK_XPU_SKIA_ORACLE_H

#include "skia-device.h"
#include "skia-scenes.h"
#include "../../../components/picasso/images/image.h"

#include <set>
#include <string>
#include <tuple>

namespace XOS::Picasso::Benchmark {

/**
 * @brief Record one full-frame comparison per backend for each unique scenario.
 */
class SkiaOracle {
public:

    /**
     * @brief Allocate independent Skia targets with the same channel order.
     * @param width Device width in pixels.
     * @param height Device height in pixels.
     * @throws std::runtime_error If the SDK cannot provide either target.
     */
    SkiaOracle(int width, int height);

    /**
     * @brief Compare each Picasso output against the matching Skia backend.
     * @param scene Test key whose strings need only survive this call.
     * @param tile Unfiltered source with any row padding.
     * @param base Initial target for detecting unintentional empty draws.
     * @param cpu Finished CPU image.
     * @param gpu Synchronously downloaded device image.
     * @param limit Maximum allowed absolute error of any premultiplied channel.
     * @throws std::runtime_error If any reference cannot be rendered or read.
     */
    void Compare(
        const SkiaScene& scene,
        const Image&     tile,
        const Image&     base,
        const Image&     cpu,
        const Image&     gpu,
        unsigned         limit);

    /**
     * @brief Check completeness and accuracy separately.
     * @return True only for a complete run without mismatches.
     */
    [[nodiscard]] bool Complete() const;

private:

    /**
     * @brief Host-backed reference for native Skia raster commands.
     */
    sk_sp<SkSurface> cpu_;
    /**
     * @brief Device-backed reference for comparisons with Picasso Metal.
     */
    SkiaDevice gpu_;

    /**
     * @brief Keys that completed both readbacks, including mismatched frames.
     */
    std::set<std::tuple<std::string, std::string, std::string, unsigned>> seen_;

    /**
     * @brief Number of failed Skia raster comparisons.
     */
    unsigned cpu_failed_ = 0;

    /**
     * @brief Number of failed Graphite comparisons.
     */
    unsigned gpu_failed_ = 0;
};

}

#endif
