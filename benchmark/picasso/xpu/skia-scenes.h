/**
 * @file skia-scenes.h
 * @brief Independent reference drawing recipes for the Picasso smoke matrix.
 */
#ifndef XOS_PICASSO_BENCHMARK_XPU_SKIA_SCENES_H
#define XOS_PICASSO_BENCHMARK_XPU_SKIA_SCENES_H

#include <string_view>

class SkSurface;
class SkImage;

namespace XOS::Picasso::Benchmark {

/**
 * @brief Stable key of a single drawing recipe shared between the two test drivers.
 */
struct SkiaScene {
    /**
     * @brief Feature family selecting the reference recipe.
     */
    std::string_view family_;

    /**
     * @brief Operator, source extension, cap or effect being tested.
     */
    std::string_view variant_;

    /**
     * @brief Drawing entry point or geometric operation.
     */
    std::string_view operation_;

    /**
     * @brief Variant bits for sampling, fill rule, antialiasing or layer effects.
     */
    unsigned mode_;
};

/**
 * @brief Replay a recipe using Skia operations from original input data.
 * @param target Raster or Graphite target, cleared by the recipe.
 * @param scene Borrowed identifiers for one synchronous replay.
 * @param tile Original unfiltered premultiplied image.
 * @throws std::runtime_error For unknown recipes or unavailable Skia operations.
 */
void DrawSkiaScene(SkSurface& target, const SkiaScene& scene, const SkImage& tile);

}

#endif
