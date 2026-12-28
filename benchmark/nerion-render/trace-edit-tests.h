/**
 * @file trace-edit-tests.h
 * @brief Compare animated trace inputs against freshly initialized workers.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_TRACE_EDIT_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_TRACE_EDIT_TESTS_H

#include "../../components/nerion-render/core/pixel-size.h"
#include "../../components/nerion-render/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Check frame reuse, automatic invalidation and exact output against fresh workers.
 * @param backend Explicit path backend for both sides of every comparison.
 * @throws std::runtime_error If an edit invalidates the wrong resources or changes the result.
 */
void CheckTraceReuse(TraceBackend backend);

/**
 * @brief Time complete frames while alternating camera, light and graph edits.
 * @param backend Native integrator to require for every submission.
 * @param directory Existing output directory for linear pixels and timing records.
 * @param clear Drop the previous renderer state before each frame for the control run.
 * @param size Output image dimensions.
 * @param samples Positive path count per pixel in each frame.
 * @param exportFrames Write the complete scene packets for independent Cycles replay.
 * @throws std::runtime_error On failed submission, device substitution or inconsistent output.
 */
void MeasureTraceEdits(
    TraceBackend                 backend,
    const std::filesystem::path& directory,
    bool                         clear,
    PixelSize                    size,
    unsigned                     samples,
    bool                         exportFrames);

}

#endif
