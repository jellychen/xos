#include "profile.h"

#include <cstdio>
#include <array>

namespace {
int Palette(bool cpu) {
    using namespace XOS::UI;
    namespace UI = XOS::UI::Builder;
    auto app = Application::Create();
    if (!app) return 1;
    std::weak_ptr<Window> window;
    std::weak_ptr<Label> status;
    const std::array names{"左上", "顶部", "右上", "左侧", "居中", "右侧", "左下", "底部", "右下"};
    auto cell = [&](int i) {
        auto button = UI::Button(names[i]).Width(80).Height(33).Radius(8);
        if (i == 4) button.Primary();
        button.OnClick([&, i] {
            if (auto target = window.lock()) {
                const bool placed = target->Place(static_cast<WindowAnchor>(i));
                if (auto text = status.lock()) text->SetText(placed ? names[i] : "系统未接受定位");
            }
        });
        return button;
    };
    const auto row = [&](int i) {
        return UI::Row().Gap(8).Center().Children(UI::ForEach(std::views::iota(i, i + 3), cell));
    };
    UI::Window palette(WindowOptions{.title_ = "XOS · 窗口定位", .width_ = 288, .height_ = 230,
        .resizable_ = false, .borderless_ = true, .tool_window_ = true,
        .always_on_top_ = true, .render_mode_ = cpu ? RenderMode::CPU : RenderMode::GPU});
    palette.Place(WindowAnchor::TOP_RIGHT).Focusable(false)
        .OnPointer([&](Window::PointerPhase phase, const PointerEvent&) {
            if (phase == Window::PointerPhase::INPUT) return;
            if (auto text = status.lock()) {
                text->SetText(phase == Window::PointerPhase::ENTER ? "鼠标已进入 · 不抢焦点" : "鼠标已离开 · 不抢焦点");
            }
        })
        .Content(UI::Column().Gap(8).Background("#F5F6FA").Children(
            UI::Row().WindowDrag().Height(54).PaddingHorizontal(16).Center().Children(
                UI::Text("窗口定位").FontSize(16).Color("#202636").Grow(1),
                UI::Button("关闭").Width(56).Height(28).WindowDrag(false).OnClick([&] {
                    if (auto target = window.lock()) target->Close();
                })),
            UI::ForEach(std::array{0, 3, 6}, row),
            UI::Text("可拖动标题 · 不抢焦点").Id("status").PaddingHorizontal(16).FontSize(12).Height(20).Color("#495C75")));
    std::string error;
    const auto host = palette.Open(*app, error);
    if (!host) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    window = host->GetWindow();
    status = host->Find<Label>("status");
    app->Run();
    return 0;
}
}

int main(int argc, char** argv) {
    namespace UI = XOS::UI::Builder;
    UI::Window window("个人名片", 400, 376);
    bool xml = false, check = false, palette = false, cpu = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view arg(argv[index]);
        if (arg == "--xml") xml = true;
        else if (arg == "--check") check = true;
        else if (arg == "--palette") palette = true;
        else if (arg == "--cpu") { cpu = true; window.Renderer(UI::CPU); }
        else {
            std::fprintf(stderr, "Usage: ui_quick_start [--xml] [--cpu] [--check] | --palette [--cpu]\n");
            return 1;
        }
    }
    if (palette) return (xml || check) ? 1 : Palette(cpu);
    if (xml) window.File(Profile::File(argv[0]));
    else window.Content(Profile::Content());
    window.Action("preview", Profile::Preview);
    if (check) {
        std::string error;
        if (window.Build(error)) return 0;
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    return window.Show();
}
