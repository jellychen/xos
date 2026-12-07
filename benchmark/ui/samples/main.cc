/**
 * @file main.cc
 * @brief Runs a native window configured with the XML layout builder.
 */

#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/views.h"

#include <chrono>
#include <filesystem>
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
 * @brief Build the themed XML window and install application-specific row data and event handlers.
 * @param kind Native desktop protocol.
 * @param smoke True to verify the sample and close it automatically.
 * @param borderless True to use the XML header as the only window title bar.
 * @return Zero on a clean exit.
 */
int RunDemo(BackendKind kind, bool smoke, bool borderless) {
    auto application = Application::Create(kind);
    if (!application) {
        std::cerr << "Could not connect to the desktop session.\n";
        return 1;
    }

    const std::filesystem::path resources(NXR_UI_SAMPLE_DIRECTORY);
    std::string                 error;
    auto                        theme = LoadThemeFile(resources / "theme.xml", error);
    if (!theme) {
        std::cerr << error << '\n';
        return 1;
    }

    const auto window = application->OpenWindow({
        .title_      = "NXR Desktop UI",
        .width_      = 820,
        .height_     = 610,
        .borderless_ = borderless,
    });
    if (!window) {
        std::cerr << "The desktop did not create a window.\n";
        return 1;
    }

    std::weak_ptr<ElementGroup> tree;
    LayoutOptions            options;
    options.theme_    = &*theme;
    options.on_event_ = [&](std::string_view action, ViewEvent&) {
        if (action == "close") {
            window->Close();
        } else if (auto root = tree.lock()) {
            if (action == "jump") {
                auto list = std::dynamic_pointer_cast<ListView>(root->FindViewById("records"));
                list->ScrollToIndex(9999999);
            } else if (action == "search") {
                auto output = std::dynamic_pointer_cast<Label>(root->FindViewById("status"));
                auto editor = std::dynamic_pointer_cast<TextField>(root->FindViewById("query"));
                output->SetText("Query: " + editor->GetText());
            }
        }
    };

    auto root = std::dynamic_pointer_cast<ElementGroup>(
        BuildLayoutFile(resources / "layout.xml", options, error));
    if (!root) {
        std::cerr << error << '\n';
        return 1;
    }
    tree      = root;
    auto list = std::dynamic_pointer_cast<ListView>(root->FindViewById("records"));
    if (!list ||
        !list->SetItems(
            10000000,
            [] { return std::make_shared<Label>(); },
            [](Element& row, std::size_t index) {
                auto& label = static_cast<Label&>(row);
                label.SetText("  Record " + std::to_string(index + 1));
                label.SetBackground(index % 2 == 0 ? SkColorSetRGB(244, 247, 252) : SK_ColorWHITE);
            })) {
        std::cerr << "Could not bind the sample records.\n";
        return 1;
    }

    auto host = ElementHost::Attach(window, root);
    if (!host) {
        std::cerr << "Could not attach the view tree.\n";
        return 1;
    }
    if (smoke) {
        using namespace std::chrono_literals;
        if (application->StartTimer(350ms, false, [window] { window->Close(); }) == 0) {
            return 1;
        }
    }
    application->Run();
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
    bool smoke      = false;
    bool borderless = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index]);
        if (argument == "--smoke") {
            smoke = true;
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
    return XOS::UI::RunDemo(backend, smoke, borderless);
}
