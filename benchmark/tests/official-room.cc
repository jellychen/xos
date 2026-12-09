/**
 * @file official-room.cc
 * @brief Reproduce the original r187 room used to generate image-based lighting.
 */

#include "official-room.h"

#include "../../components/nerion/scene/light/point.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <array>

namespace XOS::Nerion::test {

/**
 * @brief Recreate the room geometry, emitters and punctual light before environment capture.
 * @param room Scene sampled from the original probe origin.
 */
void ConfigureOfficialRoom(Scene& room) {
    room.position_.y_   = -3.5f;
    const auto geometry = Geometry::Box();
    const auto light    = room.CreateChild<PointLight>(Color{1, 1, 1, 1}, 900, 28, 2);
    light->position_.Set(0.418f, 16.199f, 0.300f);
    MeshStandardMaterial interior;
    interior.side_   = MaterialSide::BACK;
    const auto shell = room.CreateChild<Mesh>(geometry, interior);
    shell->position_.Set(-0.757f, 13.219f, 0.717f);
    shell->scale_.Set(31.713f, 28.305f, 28.591f);

    // Each row gives the position, Y rotation and dimensions of an opaque room object.
    constexpr std::array<std::array<float, 7>, 6> kBoxes{
        {
         {-10.906f, 2.009f, 1.846f, -0.195f, 2.328f, 7.905f, 4.651f},
         {-5.607f, -0.754f, -0.758f, 0.994f, 1.970f, 1.534f, 3.955f},
         {6.167f, 0.857f, 7.803f, 0.561f, 3.927f, 6.285f, 3.687f},
         {-2.017f, 0.018f, 6.124f, 0.333f, 2.002f, 4.566f, 2.064f},
         {2.291f, -0.756f, -2.621f, -0.286f, 1.546f, 1.552f, 1.496f},
         {-2.193f, -0.369f, -5.547f, 0.516f, 3.875f, 3.487f, 2.986f},
         }
    };
    for (const auto& [x, y, z, angle, width, height, depth] : kBoxes) {
        auto box = room.CreateChild<Mesh>(geometry, MeshStandardMaterial{});
        box->position_.Set(x, y, z);
        box->rotation_.y_ = angle;
        box->scale_.Set(width, height, depth);
    }

    // The panels emit these linear radiance values without reflecting the punctual light.
    constexpr std::array<std::array<float, 7>, 6> kPanels{
        {
         {-16.116f, 14.37f, 8.208f, 0.1f, 2.428f, 2.739f, 50},
         {-16.109f, 18.021f, -8.207f, 0.1f, 2.425f, 2.751f, 50},
         {14.904f, 12.198f, -1.832f, 0.15f, 4.265f, 6.331f, 17},
         {-0.462f, 8.89f, 14.520f, 4.38f, 5.441f, 0.088f, 43},
         {3.235f, 11.486f, -12.541f, 2.5f, 2.0f, 0.1f, 20},
         {0, 20, 0, 1, 0.1f, 1, 100},
         }
    };
    for (const auto& [x, y, z, width, height, depth, radiance] : kPanels) {
        auto panel = room.CreateChild<Mesh>(
            geometry,
            MeshBasicMaterial{
                {radiance, radiance, radiance, 1}
        });
        panel->position_.Set(x, y, z);
        panel->scale_.Set(width, height, depth);
    }
}

}  // namespace XOS::Nerion::test
