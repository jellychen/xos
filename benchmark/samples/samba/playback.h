/**
 * @file playback.h
 * @brief Exercises a borrowed native drawable with the same glTF and poses used by desktop tests.
 */

#ifndef NXR_BENCHMARK_SAMBA_PLAYBACK_H
#define NXR_BENCHMARK_SAMBA_PLAYBACK_H

#include "scene.h"
#include "../../../common/functional/scope-exit.h"
#include "../../../components/nerion/isolated.h"

#include <functional>
#include <numeric>

namespace XOS::Nerion::Benchmark {

/**
 * @brief Retain one skeleton and mixer while its host presents and replaces native drawables.
 */
class SambaPlayback final {
public:

    /**
     * @brief Load the Three.js sample and start its named animation.
     * @param path Path to the Michelle GLB on this host.
     */
    explicit SambaPlayback(const std::filesystem::path& path)
        : camera_(sample::ConfigureSamba(scene_, mixer_, path)) {
    }

    /**
     * @brief Submit a deterministic skeletal pose to the currently attached surface.
     * @param renderer Renderer attached to the host's native drawable.
     * @param frame Sequential sample at 60 Hz, beginning just before the animation loops.
     * @return True after the requested pose is submitted.
     */
    [[nodiscard]] bool Present(Isolated& renderer, unsigned frame) {
        return PresentAt(renderer, frame / 60.0);
    }

    // Interactive playback uses the continuous presentation clock, including
    // on displays whose refresh rate is not a multiple of the test cadence.
    [[nodiscard]] bool PresentAt(Isolated& renderer, double seconds) {
        mixer_.SetTime(17.5 + seconds);
        return renderer.Render(scene_, camera_) == FrameStatus::RENDERED;
    }

    /**
     * @brief Export the two UI reference poses and a lighting control on the attached device.
     * @param renderer Renderer using the same output transform as the native presentation.
     * @param directory Destination for the straight-alpha reference images.
     * @details Only the explicit capture path reads these frames back. Changing the environment
     *          intensity keeps the directional lights, ambient light, pose and material fixed.
     */
    void SavePoses(Isolated& renderer, const std::filesystem::path& directory) {
        std::filesystem::create_directories(directory);
        const auto capture = [&](double time, const char* name) {
            mixer_.SetTime(time);
            renderer.SavePng(scene_, camera_, directory / name, {960, 800});
        };
        capture(1.25, "pose-1.png");
        capture(0.25, "pose-0.png");
        const auto intensity = scene_.environment_intensity_;
        const Common::ScopeExit restore([&]() noexcept {
            scene_.environment_intensity_ = intensity;
        });
        scene_.environment_intensity_ = 0;
        capture(0.25, "ibl-off.png");
    }

    /**
     * @brief Check that seeking moves visible pixels and reproduces the original rendered pose.
     * @param renderer Device previously used for the native frame submissions.
     * @throws std::runtime_error When the exported character stays still or seeking is unstable.
     */
    void VerifyPoses(Isolated& renderer) {
        const auto capture = [&](double time) {
            mixer_.SetTime(time);
            return renderer.RenderToImage(scene_, camera_, {192, 160});
        };
        const auto            first  = capture(0.25);
        const auto            next   = capture(1.25);
        const auto            repeat = capture(0.25);
        constexpr std::size_t kBytes = 192 * 160 * 4;
        if (first.pixels_.size() != kBytes || next.pixels_.size() != kBytes ||
            first.pixels_ != repeat.pixels_) {
            throw std::runtime_error("Native Samba readback size or repeated pose diverged");
        }
        const auto changed = std::inner_product(
            first.pixels_.begin(),
            first.pixels_.end(),
            next.pixels_.begin(),
            std::size_t{},
            std::plus<>{},
            std::not_equal_to<>{});
        if (changed < 160) {
            throw std::runtime_error("Native Samba pose did not move enough visible pixels");
        }
    }

private:

    /**
     * @brief Strong owner of the skinned mesh and light nodes.
     */
    Scene scene_;

    /**
     * @brief Animation state bound to this instance's imported nodes.
     */
    AnimationMixer mixer_;

    /**
     * @brief Common reference camera, with aspect taken from the active output.
     */
    PerspectiveCamera camera_;
};

}

#endif
