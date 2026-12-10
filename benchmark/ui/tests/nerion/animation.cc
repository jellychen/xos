/**
 * @file animation.cc
 * @brief Measures display-paced submission through a real desktop window with UI and 3D content.
 */

#include "../../../samples/samba/scene.h"

#include "../../../../components/ui/platform/application.h"
#include "../../../../components/ui/platform/window-options.h"
#include "../../../../components/ui/view/base/element-group.h"
#include "../../../../components/ui/view/base/element-host.h"
#include "../../../../components/ui/view/controller/ext/nerion-view.h"
#include "../../../../components/nerion/scene/camera/perspective.h"
#include "../../../../components/nerion/scene/mesh.h"
#include "../../../../components/nerion/scene/scene.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

/**
 * @brief Verify that independent UI and scene loops share ticks across exposure and idle frames.
 */
void VerifyAnimation(bool layered, const std::filesystem::path& model) {
    using namespace XOS;
    using namespace std::chrono_literals;
    auto app = UI::Application::Create();
    if (!app) {
        throw std::runtime_error("Desktop connection unavailable");
    }
    const auto window = app->OpenWindow(
        {.title_       = "Nerion display clock test",
         .width_       = 320,
         .height_      = 240,
         .layered_     = layered,
         .render_mode_ = UI::RenderMode::GPU});
    auto root  = std::make_shared<UI::ElementGroup>();
    auto view  = std::make_shared<UI::NerionView>();
    auto label = std::make_shared<UI::Element>();
    view->SetSize({240, 180});
    label->SetSize({60, 20});
    auto                          scene  = std::make_shared<Nerion::Scene>();
    auto                          camera = std::make_shared<Nerion::PerspectiveCamera>();
    Nerion::AnimationMixer        mixer;
    std::shared_ptr<Nerion::Mesh> mesh;
    if (model.empty()) {
        camera->position_.z_ = 4;
        mesh                 = scene->CreateChild<Nerion::Mesh>(
            Nerion::Geometry::Box(),
            Nerion::MeshBasicMaterial{
                                {1, 0, 0, 1}
        });
    } else {
        camera = std::make_shared<Nerion::PerspectiveCamera>(
            Nerion::sample::ConfigureSamba(*scene, mixer, model));
    }
    view->SetScene(scene, camera);
    if (!window || !root->AddChild(view) || !root->AddChild(label)) {
        throw std::runtime_error("Could not create the animated window");
    }
    const auto host = UI::ElementHost::Attach(window, root);
    const auto pump = [&](const auto& done) {
        const auto end = UI::Window::Clock::now() + 8s;
        while (!done() && UI::Window::Clock::now() < end && app->Pump(20ms)) {
        }
        if (!done()) {
            throw std::runtime_error("Timed out waiting for window display ticks");
        }
    };
    bool painted = false;
    window->SetFrameSubmissionCallback([&](const UI::FrameSubmission&) { painted = true; });
    pump([&] { return painted; });
    if (!view->GetLastError().empty() || !window->HasVSync()) {
        throw std::runtime_error("No native scene or display clock: " + view->GetLastError());
    }

    /*
     * Observe the actual backend submission rather than counting scene callback invocations as
     * frames.
     */
    constexpr int       frames = 100;
    const auto          count  = static_cast<std::size_t>(frames);
    std::vector<double> sceneTimes, uiTimes, submittedTimes, costs;
    const auto          begin         = UI::Window::Clock::now();
    std::size_t         lastSubmitted = 0;
    window->SetFrameSubmissionCallback([&](const UI::FrameSubmission& frame) {
        if (sceneTimes.size() == lastSubmitted) {
            return;
        }
        if (!frame.display_paced_ || frame.render_mode_ != UI::RenderMode::GPU ||
            sceneTimes.size() != uiTimes.size() || sceneTimes.size() != lastSubmitted + 1) {
            throw std::runtime_error(
                "Animation updates did not correspond to a single paced GPU submission");
        }
        lastSubmitted = sceneTimes.size();
        costs.push_back(
            std::chrono::duration<double, std::milli>(frame.submitted_ - frame.draw_started_)
                .count());
        submittedTimes.push_back(
            std::chrono::duration<double, std::milli>(frame.submitted_ - begin).count());
    });
    view->SetAnimationLoop([&](double seconds) {
        sceneTimes.push_back(seconds);
        if (mesh) {
            mesh->position_.x_ = static_cast<float>(0.5 * std::sin(seconds));
        } else {
            mixer.SetTime(seconds);
        }

        /*
         * Multiple input sources can mark the scene before the same paint.
         */
        view->Invalidate();
        view->Invalidate();
        if (sceneTimes.size() == count) {
            view->SetAnimationLoop({});
        }
    });
    label->SetAnimationLoop([&](double seconds) {
        uiTimes.push_back(seconds);
        label->SetBackground(uiTimes.size() % 2 ? SK_ColorRED : SK_ColorBLUE);
        if (uiTimes.size() == count) {
            label->SetAnimationLoop({});
        }
    });
    pump([&] { return lastSubmitted == count; });
    if (sceneTimes != uiTimes || sceneTimes.front() != 0 ||
        std::adjacent_find(sceneTimes.begin(), sceneTimes.end(), std::greater_equal<>()) !=
            sceneTimes.end()) {
        throw std::runtime_error("UI and 3D animation clocks diverged");
    }

    /*
     * A forced window repaint after cancellation must leave both scene clocks stopped.
     */
    painted = false;
    window->SetFrameSubmissionCallback([&](const UI::FrameSubmission&) { painted = true; });
    window->RequestFrame();
    pump([&] { return painted; });
    if (sceneTimes.size() != count || uiTimes.size() != count || !view->GetLastError().empty()) {
        throw std::runtime_error("Stopped animations advanced during ordinary window painting");
    }
    std::vector<double> intervals;
    for (std::size_t index = 1; index < count; ++index) {
        intervals.push_back(submittedTimes[index] - submittedTimes[index - 1]);
    }
    std::ranges::sort(costs);
    std::ranges::sort(intervals);
    std::cout << "frames=" << count << " output_hz=" << window->GetMetrics().refresh_hz_
              << " submission_interval_ms_p50=" << intervals[intervals.size() / 2]
              << " submission_interval_ms_p95=" << intervals[intervals.size() * 95 / 100]
              << " cpu_submit_ms_p95=" << costs[costs.size() * 95 / 100] << '\n';
    window->SetFrameSubmissionCallback({});
    window->Close();
}
