/**
 * @file stroke-cache.h
 * @brief Bounded reuse of user-space stroke geometry.
 */

#ifndef XOS_PICASSO_GEOMETRY_STROKE_CACHE_H
#define XOS_PICASSO_GEOMETRY_STROKE_CACHE_H

#include "fill-rule.h"
#include "path.h"
#include "stroke-style.h"

#include <memory>

namespace XOS::Picasso::Detail {

/**
 * @brief Retains the outline of the most recently drawn eligible centerline.
 */
class StrokeCache {
public:

    /**
     * @brief Reuses or constructs a stroke, independently of its placement and paint source.
     * @param input Centerline in user coordinates.
     * @param style Stroke geometry and dash settings.
     * @param tolerance Permitted curve approximation error.
     * @param fill Whether to union the fill and stroke.
     * @param rule Winding convention when the fill is requested.
     * @param mergeMiters Whether analytic fill may cancel the interior joins between strips.
     * @param scratch Caller-owned storage used when the result is too large to retain.
     * @return Resolved winding geometry valid until this cache or scratch is modified.
     */
    [[nodiscard]] const Path& Resolve(
        const Path&        input,
        const StrokeStyle& style,
        double             tolerance,
        bool               fill,
        FillRule           rule,
        bool               mergeMiters,
        Path&              scratch);

    /**
     * @brief Shares the retained outline when the path is owned by this cache.
     * @param candidate Resolved outline from the current draw.
     * @return Ownership if the outline is cached, or an empty pointer otherwise.
     */
    [[nodiscard]] std::shared_ptr<const Path> Retain(const Path& candidate) const noexcept;

private:

    /**
     * @brief Owned key commands for the original centerline.
     */
    std::vector<PathCommand> commands_;

    /**
     * @brief Owned dash lengths used to compare stroke settings.
     */
    std::vector<double> dashes_;

    /**
     * @brief Cached stroke geometry parameters other than its dash lengths.
     */
    StrokeStyle style_;

    /**
     * @brief Approximation error used while resolving the outline.
     */
    double tolerance_ = 0.0;

    /**
     * @brief Whether the cached result includes the fill interior.
     */
    bool fill_ = false;

    /**
     * @brief Whether interior miter edges were canceled for analytic sampling.
     */
    bool merge_miters_ = false;

    /**
     * @brief Interior rule used to add the fill to a cached outline.
     */
    FillRule rule_ = FillRule::WINDING;

    /**
     * @brief Whether the cached key is associated with a complete outline.
     */
    bool valid_ = false;

    /**
     * @brief Cached winding geometry in the original user coordinates.
     */
    std::shared_ptr<const Path> outline_;
};

}

#endif
