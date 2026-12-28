/**
 * @file sculpt-channels.h
 * @brief Operate on independent mask, face group and paint channels of an editable mesh.
 */
#ifndef APP_SR3D_MODEL_SCULPT_CHANNELS_H
#define APP_SR3D_MODEL_SCULPT_CHANNELS_H
#include "sculpt.h"
#include "mask-region.h"
#include "components/turbo-shape/sculpter/session/channels.h"
#include <cstdint>

namespace XOS::Sr3d::Detail {
using ChannelEdit = TS::Sculpter::ChannelEdit;
/** @brief Report which channels exist without visiting vertices or resolving tiles. */
enum class SculptLayer {
    MASK,
    COLOR,
    GROUP
};
[[nodiscard]] bool HasLayer(const SculptResult& version, SculptLayer layer);

/** @brief Convert an sRGB menu swatch into a linear vertex color. */
[[nodiscard]] glm::vec3 BrushColor(uint32_t rgb);

/** @brief Resolve the tint used to distinguish labeled face groups. */
[[nodiscard]] glm::vec3 GroupColor(int group);

/**
 * @brief Apply an operation to an isolated snapshot in source vertex order.
 * @return The original for a no-op, null for an error, or the complete updated version.
 */
[[nodiscard]] SculptResult EditChannel(
    const std::shared_ptr<const Cage>& cage,
    const SculptResult&                original,
    ChannelEdit                        edit,
    const SculptSettings&              settings,
    std::stop_token                    stop   = {},
    SculptCache*                       cache  = nullptr,
    const TS::Sculpter::MaskRegion&    region = {});

/** @brief Resolve visibility against the most recent sculpt version on its owning worker. */
[[nodiscard]] SculptResult ApplyProjectedMask(
    const std::shared_ptr<const Cage>& cage,
    const SculptResult&                original,
    const ProjectedMask&               region,
    const SculptSettings&              settings,
    std::stop_token                    stop,
    SculptCache*                       cache);
}
#endif
