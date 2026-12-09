/**
 * @file official-room.h
 * @brief Shared room source for original r187 example environments.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_ROOM_H
#define NXR_BENCHMARK_OFFICIAL_ROOM_H

namespace XOS::Nerion {
class Scene;
}

namespace XOS::Nerion::test {

/**
 * @brief Recreate the stock RoomEnvironment geometry, light and radiance panels.
 * @param room Empty scene to capture from the probe at the world origin.
 */
void ConfigureOfficialRoom(Scene& room);

}  // namespace XOS::Nerion::test
#endif
