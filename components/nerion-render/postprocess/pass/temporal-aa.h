/**
 * @file temporal-aa.h
 * @brief Records progressive per-View antialiasing.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_TEMPORAL_AA_H
#define NXR_RENDER_POSTPROCESS_PASS_TEMPORAL_AA_H

namespace XOS::Nerion {
struct TaaOptions;
}

namespace XOS::Nerion::Detail {

struct DrawPass;
struct Frame;
struct TaaHistory;

/**
 * @brief Advance the View's 32-sample series and resolve its intermediate output.
 * @param frame Native passes for the next submission.
 * @param pass Retained View target and unjittered scene draw range.
 * @param options Per-update sample count and baseline weighting.
 * @param retainDepth Whether centered depth is required by a later stage.
 * @param history Staged history that becomes visible only after a successful submission.
 */
void AppendTemporalAa(
    Frame&            frame,
    const DrawPass&   pass,
    const TaaOptions& options,
    bool              retainDepth,
    TaaHistory&       history);

}  // namespace XOS::Nerion::Detail
#endif
