/**
 * @file packet.h
 * @brief Serialize a frozen frame for local Cycles execution.
 */

#ifndef NXR_NERION_RENDER_BACKEND_CYCLES_PACKET_H
#define NXR_NERION_RENDER_BACKEND_CYCLES_PACKET_H

#include "../../../components/nerion-render/tracer/trace-scene.h"

#include <filesystem>

namespace XOS::Nerion {
class Scene;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Write metadata, shared images and deformed triangle streams into a private directory.
 * @param directory Job-owned temporary directory.
 * @param scene Completed pose and material capture.
 * @param options Validated sampling and selected device controls.
 * @param panorama Optional original linear studio panorama for independent world evaluation.
 * @param strength Strength of the studio Background node.
 * @param source Original scene for independent Object Info inputs, if available.
 * @throws std::exception For unsupported inputs or failed writes.
 */
void WritePacket(
    const std::filesystem::path& directory,
    const TraceScene&            scene,
    const TraceOptions&          options,
    const Texture*               panorama = nullptr,
    float                        strength = 1.f,
    const Scene*                 source   = nullptr);

}

#endif
