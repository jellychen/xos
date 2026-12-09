/**
 * @file main.cc
 * @brief Runs a native window configured with the XML layout builder.
 */

#include "sample-assets.h"

#include "ui/builder/layout-window.h"
#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/views.h"

#include <array>
#include <chrono>
#include <iostream>

namespace XOS::UI {
namespace {

/**
 * @brief Select a native backend from a sample command-line flag.
 * @param flag Optional argument.
 * @return Selected desktop backend.
 */
BackendKind GetBackend(std::string_view flag) {
    if (flag == "--x11") {
        return BackendKind::X11;
    }
    if (flag == "--wayland") {
        return BackendKind::WAYLAND;
    }
    return BackendKind::AUTOMATIC;
}

/**
 * @brief Route XML actions to the window and components in their current scene.
 * @param action Name assigned by an on-* attribute.
 * @param event Event delivered by the component.
 */
void HandleAction(std::string_view action, ViewEvent& event) {
    const auto scene = event.GetCurrentTarget().GetElementHost();
    if (!scene) {
        return;
    }
    if (action == "close") {
        scene->GetWindow()->Close();
    } else if (action == "jump") {
        if (const auto list = scene->Find<ListView>("records")) {
            list->ScrollToIndex(9999999);
        }
    } else if (action == "search") {
        const auto output = scene->Find<Label>("status");
        const auto editor = scene->Find<TextField>("query");
        if (output && editor) {
            static_cast<void>(
                output->SetLocalizedAttribute("text", "demo_query", {{"query", editor->GetText()}}));
        }
    }
}

/**
 * @brief Build the themed XML window and install application-specific row data and event handlers.
 * @param kind Native desktop protocol.
 * @param mode Renderer requested for this window.
 * @param locale Preferred language tag.
 * @param resources Directory containing XML and media.
 * @param smoke True to verify the sample and close it automatically.
 * @param borderless True to use the XML header as the only window title bar.
 * @return Zero on a clean exit.
 */
int RunDemo(
    BackendKind                  kind,
    RenderMode                   mode,
    std::string_view             locale,
    const std::filesystem::path& resources,
    bool                         smoke,
    bool                         borderless) {
    auto application = Application::Create(kind);
    if (!application) {
        std::cerr << "Could not connect to the desktop session.\n";
        return 1;
    }

    std::string error;
    auto& strings = LocalizationManager::GetInstance();
    const std::array files{resources / "demo-strings.xml"};
    if (!strings.LoadFiles(files, locale, "en", error)) {
        std::cerr << error << '\n';
        return 1;
    }

    auto scene = OpenLayoutWindow(
        *application,
        resources / "layout.xml",
        {.window_ = {.title_ = strings.Format("demo_title").value_or("NXR Desktop UI"),
                     .width_ = 820,
                     .height_ = 610,
                     .borderless_ = borderless,
                     .render_mode_ = mode},
         .layout_ = {.on_event_ = HandleAction},
         .theme_file_ = "theme.xml"},
        error);
    if (!scene) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto list = scene->Find<ListView>("records");
    if (!list ||
        !list->SetItems(
            10000000,
            [] { return std::make_shared<Label>(); },
            [](Element& row, std::size_t index) {
                auto& label = static_cast<Label&>(row);
                static_cast<void>(label.SetLocalizedAttribute(
                    "text", "demo_record", {{"number", static_cast<std::int64_t>(index + 1)}}));
                label.SetBackground(index % 2 == 0 ? SkColorSetRGB(244, 247, 252) : SK_ColorWHITE);
            })) {
        std::cerr << "Could not bind the sample records.\n";
        return 1;
    }

    const auto window = scene->GetWindow();
    const std::weak_ptr<ElementHost> retainedScene = scene;
    scene.reset();
    bool submitted = false;
    bool checked = false;
    Application::TimerId readiness = 0;
    if (smoke) {
        using namespace std::chrono_literals;
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            submitted |= frame.render_mode_ == mode;
        });
        readiness = application->StartTimer(20ms, true, [&] {
            if (!submitted) {
                return;
            }
            application->CancelTimer(readiness);
            if (const auto host = retainedScene.lock()) {
                const auto editor = host->Find<TextField>("query");
                const auto search = host->Find<Button>("search");
                const auto status = host->Find<Label>("status");
                const auto close = host->Find<Button>("close");
                if (editor && search && status && close && editor->SetText("Skia")) {
                    const auto expected = strings.Format("demo_query", {{"query", std::string("Skia")}});
                    checked = host->Find("demo_root") == host->GetRoot() &&
                              !host->Find<Button>("status") && search->EmitEvent("click") && expected &&
                              status->GetText() == *expected && close->EmitEvent("click") &&
                              window->IsClosed();
                }
            }
            window->Close();
        });
        if (!readiness || !application->StartTimer(3s, false, [window] { window->Close(); })) {
            return 1;
        }
    }
    application->Run();
    if (smoke && (!checked || !retainedScene.expired())) {
        std::cerr << "The XML window did not submit, dispatch its localized actions or release its scene.\n";
        return 1;
    }
    return 0;
}

}
}

/**
 * @brief Run the XML-based application sample.
 * @param argc Process argument count.
 * @param argv Process arguments.
 * @return Process result.
 */
int main(int argc, char** argv) {
    auto backend    = XOS::UI::BackendKind::AUTOMATIC;
    auto mode       = XOS::UI::RenderMode::GPU;
    std::string_view locale = "en";
    bool smoke      = false;
    bool borderless = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "--smoke") {
            smoke = true;
        } else if (argument == "--cpu") {
            mode = XOS::UI::RenderMode::CPU;
        } else if (argument == "--locale" && index + 1 < argc) {
            locale = argv[++index];
        } else if (argument == "--borderless") {
            borderless = true;
        } else if (const auto requested = XOS::UI::GetBackend(argument);
                   requested != XOS::UI::BackendKind::AUTOMATIC) {
            backend = requested;
        } else {
            std::cerr << "Unknown sample option: " << argument << '\n';
            return 1;
        }
    }
    const auto assets = XOS::UI::Sample::ResolveSampleAssets(argv[0], "demo", NXR_UI_SAMPLE_DIRECTORY);
    return XOS::UI::RunDemo(backend, mode, locale, assets, smoke, borderless);
}
