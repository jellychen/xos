/**
 * @file supersampling.h
 * @brief Record the scene supersampling render and accumulation stages.
 */

#ifndef NXR_POSTPROCESS_SUPERSAMPLING_H
#define NXR_POSTPROCESS_SUPERSAMPLING_H

#include "../ssaa-options.h"

namespace XOS::Nerion::Detail {

struct DrawPass;
struct Frame;

/**
 * @brief Check that the requested number of samples has a reference jitter pattern.
 * @param samples Requested samples per render.
 * @throws std::invalid_argument If the sample count is invalid.
 */
void ValidateSceneSamples(unsigned samples);

/**
 * @brief Rasterize onto a shared sample target and accumulate into the original View image.
 * @param frame Current submission with one recorded draw range and its center projection.
 * @param pass Original destination, draw range and unjittered camera.
 * @param options Validated sample count and weighting policy.
 * @param retainDepth Whether later post-effects read the View's centered depth.
 */
void AppendSupersampling(
    Frame&             frame,
    const DrawPass&    pass,
    const SsaaOptions& options,
    bool               retainDepth);

/**
 * @brief Record a consecutive interval of one jitter pattern into a linear additive destination.
 * @param frame Current submission with an unjittered scene draw range.
 * @param pass Original draw, lighting and centered camera.
 * @param output Target that already contains the earlier contributions or has been cleared.
 * @param pattern Full sample count and weighting convention.
 * @param first First offset within the pattern.
 * @param end First offset after the requested interval.
 */
void AppendJitteredSamples(
    Frame&             frame,
    const DrawPass&    pass,
    unsigned           output,
    const SsaaOptions& pattern,
    unsigned           first,
    unsigned           end);

}  // namespace XOS::Nerion::Detail
#endif
