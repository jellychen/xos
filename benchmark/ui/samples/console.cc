/**
 * @file console.cc
 * @brief Exercises an application debug console in a native UI window.
 */

#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"
#include "ui/view/views.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

/**
 * @brief Write a PPM preview using only the engine's raster surface.
 * @param path Snapshot destination.
 * @param pixels Raster pixels in the window's client area.
 * @return True when the file was written.
 */
bool WriteSnapshot(const char* path, const SkPixmap& pixels) {
    std::ofstream output(path, std::ios::binary);
    output << "P6\n" << pixels.width() << ' ' << pixels.height() << "\n255\n";
    std::vector<char> row(static_cast<std::size_t>(pixels.width()) * 3);
    for (int y = 0; y < pixels.height(); ++y) {
        for (int x = 0; x < pixels.width(); ++x) {
            const auto color = pixels.getColor(x, y);
            const auto index = static_cast<std::size_t>(x) * 3;
            row[index]       = static_cast<char>(SkColorGetR(color));
            row[index + 1]   = static_cast<char>(SkColorGetG(color));
            row[index + 2]   = static_cast<char>(SkColorGetB(color));
        }
        output.write(row.data(), static_cast<std::streamsize>(row.size()));
    }
    return static_cast<bool>(output);
}

}

/**
 * @brief Open the native debug console example and process its demonstration commands.
 * @param argc Process arguments count.
 * @param argv Optional --check or --snapshot PATH verification mode. Snapshots use PPM.
 * @return Zero when the window closes normally.
 */
int main(int argc, char** argv) {
    using namespace XOS::UI;
    using namespace std::chrono_literals;
    const bool verify   = argc == 2 && std::string_view(argv[1]) == "--check";
    const bool snapshot = argc == 3 && std::string_view(argv[1]) == "--snapshot";
    if (argc != 1 && !verify && !snapshot) {
        std::cerr << "Usage: ui_console [--check | --snapshot PATH]\n";
        return 1;
    }
    const auto app = Application::Create();
    if (!app) {
        std::cerr << "Cannot connect to the desktop session.\n";
        return 1;
    }

    std::string error;
    const auto  console = std::dynamic_pointer_cast<ConsoleView>(BuildLayoutXml(
        R"xml(<ConsoleView prompt="debug&gt;" placeholder="输入命令"
            max-lines="20000" font-size="14" />)xml",
        {},
        error));
    if (!console) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto window = app->OpenWindow(
        {.title_      = "调试控制台",
         .width_      = 760,
         .height_     = 440,
         .min_width_  = 360,
         .min_height_ = 220});
    const auto host = ElementHost::Attach(window, console);
    if (!host) {
        return 1;
    }
    console->SetOnCommand([&console](std::string_view command) {
        if (command == "clear") {
            console->ClearOutput();
        } else if (command == "help") {
            console->AppendOutput(
                "help        显示可用命令\n"
                "echo TEXT   输出文本\n"
                "clear       清空输出\n"
                "burst       写入 20,000 行示例日志\n");
        } else if (command.starts_with("echo ")) {
            console->AppendLine(command.substr(5));
        } else if (command == "burst") {
            std::string output;
            for (int index = 1; index <= 20000; ++index) {
                output += "[debug] message " + std::to_string(index) + '\n';
            }
            console->AppendOutput(output);
            console->ScrollToBottom();
        } else {
            console->AppendLine("未知命令。输入 help 查看可用命令。");
        }
    });
    console->AppendLine("调试控制台已就绪。输入 help 查看命令。");
    static_cast<void>(console->RequestFocus());
    if (snapshot) {
        if (!console->SetCommandText("help") || !console->SubmitCommand() ||
            !console->SetCommandText("echo hello")) {
            return 1;
        }
        const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1520, 880));
        if (!surface) {
            return 1;
        }
        auto& canvas = *surface->getCanvas();
        canvas.scale(2, 2);
        host->Draw(canvas, {1520, 880, 2});
        SkPixmap pixels;
        return surface->peekPixels(&pixels) && WriteSnapshot(argv[2], pixels) ? 0 : 1;
    }
    if (verify) {
        bool submitted = false;
        window->SetFrameSubmissionCallback([&](const FrameSubmission&) { submitted = true; });
        const auto deadline = Window::Clock::now() + 3s;
        while (!submitted && Window::Clock::now() < deadline && app->Pump(20ms)) {
        }
        window->SetFrameSubmissionCallback({});
        window->Close();
        if (!submitted) {
            std::cerr << "Console window did not submit a frame.\n";
            return 1;
        }
        std::cout << "Console native frame submitted.\n";
        return 0;
    }
    app->Run();
    return 0;
}
