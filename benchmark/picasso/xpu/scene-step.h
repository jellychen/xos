/**
 * @file scene-step.h
 * @brief Device-independent description of a randomized Picasso operation.
 */

#ifndef XOS_PICASSO_BENCHMARK_XPU_SCENE_STEP_H
#define XOS_PICASSO_BENCHMARK_XPU_SCENE_STEP_H

#include "../../../components/picasso/picasso.h"

#include <array>
#include <random>

namespace XOS::Picasso::Benchmark {

/**
 * @brief One balanced drawing operation. Resolve all randomness before drawing
 * so debug readbacks, batching and differences in driver behavior cannot change the input.
 */
struct SceneStep {
    /**
     * @brief Stable operation identifiers for CSV reports and single-step replay.
     */
    static constexpr std::array names_{"rect",          "path",         "stroke",
                                       "fill-stroke",   "boolean",      "region",
                                       "region-clear",  "image",        "snapshot",
                                       "mask",          "paint",        "layer",
                                       "backdrop",      "nested",       "shadow",
                                       "picture",       "svg",          "text",
                                       "filter-image",  "filter-mask",  "filter-recording",
                                       "filter-group",  "binary-clip",  "region-path",
                                       "retained-text", "multi-contour"};

    /**
     * @brief Sample an operation from the scene-local generator.
     * @param random Engine seeded exactly once for this scene.
     * @param index Zero-based paint order.
     */
    SceneStep(std::mt19937& random, unsigned index);

    /**
     * @brief Apply the saved recipe and restore the previous canvas state.
     * @param canvas Destination with earlier operations already applied.
     * @param tile Immutable premultiplied sprite used as source, pattern and mask.
     * @throws std::runtime_error On an unbalanced save stack or a renderer failure.
     */
    void Draw(Canvas& canvas, const Image& tile) const;

    /**
     * @brief Index into names_ selecting the command family.
     */
    unsigned kind_;

    /**
     * @brief Solid, linear, radial, conic or image-pattern source.
     */
    unsigned source_;

    /**
     * @brief Clip family, including intersections of paths and integer regions.
     */
    unsigned clip_;

    /**
     * @brief Identity, translation, scale, reflection or shear.
     */
    unsigned transform_;

    /**
     * @brief Operator applied to the draw or its isolated group.
     */
    BlendOperator blend_;

    /**
     * @brief Fill winding or parity rule.
     */
    FillRule rule_;

    /**
     * @brief Enable fractional coverage for geometry and layer clips.
     */
    bool smooth_;

    /**
     * @brief Flush after restoring this step to exercise command ordering across batches.
     */
    bool flush_;

    /**
     * @brief Placement and extent, in user pixels.
     */
    Rect box_;

    /**
     * @brief Deterministic choices for geometry, sampling and effect parameters.
     */
    std::array<unsigned, 24> choices_;

private:

    /**
     * @brief Render a composed image or coverage operation for the extended frame.
     * @param canvas Destination inside the current clip and transform.
     * @param tile Premultiplied scene-local image.
     * @param ink Selected source, operator, sampling and opacity.
     * @throws std::runtime_error If a save stack or replay invariant fails.
     */
    void DrawComplex(Canvas& canvas, const Image& tile, const Paint& ink) const;

    /**
     * @brief Construct a curved, crossing, open or compound contour.
     * @return Fresh path independent of any previous subdivision cache.
     */
    [[nodiscard]] Path Outline() const;

    /**
     * @brief Build overlapping and out-of-bounds device rectangles.
     * @return Canonical pixel membership.
     */
    [[nodiscard]] Region Bands() const;

    /**
     * @brief Resolve gradient stops, pattern placement and stroke settings.
     * @param tile Source pixels for image patterns.
     * @return Complete paint for the chosen operation.
     */
    [[nodiscard]] Paint Ink(const Image& tile) const;

    /**
     * @brief Apply group effects around overlapping geometry and image draws.
     * @param canvas Borrowed destination.
     * @param tile Image inside the isolated group.
     * @param ink Foreground source-over paint.
     * @throws std::runtime_error If a nested group cannot be restored.
     */
    void Layer(Canvas& canvas, const Image& tile, const Paint& ink) const;
};

}

#endif
