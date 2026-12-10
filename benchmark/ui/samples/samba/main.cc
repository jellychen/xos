/**
 * @file main.cc
 * @brief Play Michelle inside a regular desktop UI window, between retained 2D sibling views.
 */

#include "../../../samples/samba/scene.h"
#include "../../../../components/ui/builder/layout-builder.h"
#include "../../../../components/ui/platform/application.h"
#include "../../../../components/ui/platform/window-options.h"
#include "../../../../components/ui/view/base/element-host.h"
#include "../../../../components/ui/view/controller/basic/button.h"
#include "../../../../components/ui/view/controller/basic/slider.h"
#include "../../../../components/ui/view/controller/ext/nerion-view.h"

#include <cmath>
#include <iostream>

namespace {

/**
 * @brief Ordinary UI siblings provide the background lettering and interactive foreground.
 * @details The scene view clears to transparent, so changing the stage color works while paused.
 */
constexpr char kLayout[] = R"xml(
<Flex width="100%" height="100%" background="#202529" padding="14">
  <Flex id="stage" flex-grow="1" min-height="0" background="#C5D9DA" corner-radius="14" clip-to-outline="true">
    <Label id="title" text="Samba" position="absolute" left="28" top="16%" right="8" height="178"
           font-family="Georgia" font-size="134" text-color="#233F42" />
    <Label id="artist" text="Michelle" position="absolute" left="39" top="56%" width="160" height="38"
           font-weight="600" font-size="26" text-color="#233F42"/>
    <NerionView id="dancer" position="absolute" left="19%" right="0" top="0" bottom="18"/>
    <Button id="theme" text="深色背景" position="absolute" right="20" top="20" width="108" height="40"
            corner-radius="8" font-size="14" button-color="#263A3B" text-color="#FFFFFF"/>
    <Flex position="absolute" left="20" right="20" bottom="16" height="58" padding-horizontal="14"
          flex-direction="row" align-items="center" gap="14" background="#ED20292B" corner-radius="10">
      <Button id="play" text="暂停" width="82" height="36" corner-radius="6" font-size="15"
              button-color="#D5F087" text-color="#182425"/>
      <Slider id="seek" height="35" flex-grow="1" min-width="0" track-color="#627476"
              progress-color="#D5F087" thumb-color="#F3FFD8" focus-ring-color="#D5F087"/>
      <Label id="time" width="96" height="30" font-size="15" text-align="center"
              text-color="#FFFFFF"/>
    </Flex>
  </Flex>
</Flex>)xml";

/**
 * @brief Format seconds as a compact transport time using whole seconds.
 * @param seconds Nonnegative local clip time.
 */
std::string ClockText(double seconds) {
    const int whole = static_cast<int>(seconds);
    return std::to_string(whole / 60) + (whole % 60 < 10 ? ":0" : ":") + std::to_string(whole % 60);
}

/**
 * @brief Attach the scene and transport controls to a single UI event loop.
 * @param path Local Three.js Michelle GLB with the SambaDance clip.
 */
void Run(const std::filesystem::path& path) {
    using namespace XOS;
    std::string error;
    const auto  root = UI::BuildLayoutXml(kLayout, {}, error);
    if (!root) {
        throw std::runtime_error(error);
    }
    const auto application = UI::Application::Create();
    if (!application) {
        throw std::runtime_error("Desktop UI connection unavailable");
    }
    const auto window = application->OpenWindow(
        {.title_       = "Michelle · 桑巴舞 | NerionView",
         .width_       = 860,
         .height_      = 560,
         .min_width_   = 570,
         .min_height_  = 370,
         .render_mode_ = UI::RenderMode::GPU});
    const auto host = UI::ElementHost::Attach(window, root);
    if (!host) {
        throw std::runtime_error("Could not attach the Samba UI tree");
    }
    const auto dancer = host->Find<UI::NerionView>("dancer");
    const auto play   = host->Find<UI::Button>("play");
    const auto theme  = host->Find<UI::Button>("theme");
    const auto seek   = host->Find<UI::Slider>("seek");
    const auto time   = host->Find<UI::Label>("time");
    const auto title  = host->Find<UI::Label>("title");
    const auto artist = host->Find<UI::Label>("artist");
    const auto stage  = host->Find("stage");
    if (!dancer || !play || !theme || !seek || !time || !title || !artist || !stage) {
        throw std::runtime_error("A required Samba UI control is unavailable");
    }

    Nerion::AnimationMixer mixer;
    auto                   scene    = std::make_shared<Nerion::Scene>();
    double                 duration = 0;
    auto                   camera   = std::make_shared<Nerion::PerspectiveCamera>(
        Nerion::sample::ConfigureSamba(*scene, mixer, path, &duration));
    if (!(duration > 0)) {
        throw std::runtime_error("SambaDance has an empty timeline");
    }
    dancer->SetScene(scene, camera);

    double     position = 0, previous = 0;
    bool       playing = true, dragging = false, publishing = false, dark = false;
    int        displayedSecond = -1;
    const auto sample          = [&] {
        mixer.SetTime(position);
        dancer->Invalidate();
        if (displayedSecond != static_cast<int>(position)) {
            displayedSecond = static_cast<int>(position);
            time->SetText(ClockText(position) + " / " + ClockText(duration));
        }
        /*
         * A programmatic thumb move must not feed back into the seek callback.
         */
        publishing = true;
        seek->SetValue(static_cast<float>(position / duration));
        publishing = false;
    };
    const auto tick = [&](double seconds) {
        if (!dragging) {
            position = std::fmod(position + seconds - previous, duration);
            sample();
        }
        previous = seconds;
    };
    play->SetOnClick([&] {
        playing = !playing;
        if (playing) {
            previous = 0;
            dancer->SetAnimationLoop(tick);
        } else {
            dancer->SetAnimationLoop({});
        }
        play->SetText(playing ? "暂停" : "播放");
    });
    seek->SetOnValueChanged([&](float fraction) {
        if (!publishing) {
            position = fraction * duration;
            sample();
        }
    });
    seek->AddEventListener(
        "drag-started", UI::EventPhase::TARGET, [&](UI::ViewEvent&) { dragging = true; });
    seek->AddEventListener(
        "drag-ended", UI::EventPhase::TARGET, [&](UI::ViewEvent&) { dragging = false; });
    theme->SetOnClick([&] {
        dark = !dark;
        stage->SetBackground(dark ? 0xff293c46 : 0xffc5d9da);
        const SkColor ink = dark ? 0xffc4d9d7 : 0xff233f42;
        title->SetTextColor(ink);
        artist->SetTextColor(ink);
        theme->SetText(dark ? "浅色背景" : "深色背景");
    });
    sample();
    dancer->SetAnimationLoop(tick);
    bool reported = false;
    window->SetFrameSubmissionCallback([&](const UI::FrameSubmission& frame) {
        if (!dancer->GetLastError().empty() || frame.render_mode_ != UI::RenderMode::GPU) {
            error = "Embedded GPU playback failed: " + dancer->GetLastError();
            window->Close();
        } else if (!reported) {
            reported = true;
            std::cout << "NerionView SambaDance UI presented" << std::endl;
        }
    });
    static_cast<void>(window->BringToTop());
    application->Run();
    window->SetFrameSubmissionCallback({});
    dancer->SetAnimationLoop({});
    if (!error.empty()) {
        throw std::runtime_error(error);
    }
}

}

/**
 * @brief Launch the interactive embedded UI example with a local Michelle.glb argument.
 * @param argc Number of command-line arguments.
 * @param argv Executable and model file path.
 * @return Zero on ordinary window closure.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 2) {
            throw std::invalid_argument("Usage: ui_samba_demo path/to/Michelle.glb");
        }
        const std::string_view model(argv[1]);
        Run(std::u8string(model.begin(), model.end()));
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
