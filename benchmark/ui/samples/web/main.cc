/**
 * @file main.cc
 * @brief Opens Baidu in a window with an interactive Skia address bar.
 */

#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/views.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

#include <iostream>
#include <string>

namespace {

/**
 * @brief Render a regular Skia label into a small transparent foreground image.
 * @return Immutable RGBA data composited above WebKit.
 */
sk_sp<SkImage> MakeForeground() {
    using namespace XOS::UI;
    constexpr int kWidth  = 220;
    constexpr int kHeight = 56;
    std::string   error;
    const auto    label = BuildLayoutXml(
        R"(<Label text="Skia · 前景" width="220" height="56" background="#6338A5"
                  corner-radius="10" text-color="#FFFFFF" text-align="center" font-size="17" />)",
        {},
        error);
    const auto surface = SkSurfaces::Raster(
        SkImageInfo::Make(2 * kWidth, 2 * kHeight, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
    if (!label || !surface) {
        return {};
    }
    auto& canvas = *surface->getCanvas();
    canvas.clear(SK_ColorTRANSPARENT);
    canvas.scale(2, 2);
    label->Layout(SkSize::Make(kWidth, kHeight));
    label->Paint(canvas);
    return surface->makeImageSnapshot();
}

}

/**
 * @brief Open the mixed rendering sample and handle its native window loop.
 * @param argc Number of sample options.
 * @param argv Optional page URL, user agent and layer demonstration flags.
 * @return Zero when the mixed sample closes normally.
 */
int main(int argc, char** argv) {
    using namespace XOS::UI;
    using namespace std::chrono_literals;
    const auto       started    = Window::Clock::now();
    std::string_view initialUrl = "https://www.baidu.com/";
    std::string_view userAgent;
    bool             showLayers = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--layers") {
            showLayers = true;
        } else if (option == "--url" && i + 1 < argc) {
            initialUrl = argv[++i];
        } else if (option == "--user-agent" && i + 1 < argc) {
            userAgent = argv[++i];
        } else {
            std::cerr << "Usage: ui_web_demo [--url URL] [--user-agent UA] [--layers]\n";
            return 1;
        }
    }
    std::string error;
    const auto  root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex width="100%" height="100%" background="#F0F3F8">
             <Flex flex-direction="row" align-items="center" gap="10" padding="12">
               <TextField id="address" flex-grow="1" height="36" placeholder="输入网址" />
               <Button id="go" text="打开" width="78" height="36" button-color="#2357B9"
                       text-color="#FFFFFF" />
               <Button id="reload" text="刷新" width="64" height="36" />
               <Label id="load" width="130" height="36" text="正在加载…" text-color="#43536C" />
             </Flex>
             <Flex width="100%" flex-grow="1" background="#EFF5FC">
               <Label id="underlay" text="Skia · 背景" position="absolute" left="24" top="122" width="256"
                      height="72" corner-radius="12" background="#205791" text-color="#FFFFFF"
                      text-align="center" font-size="22" />
               <WebView id="page" position="absolute" left="0" top="0" right="0" bottom="0" />
             </Flex>
           </Flex>)",
        {},
        error));
    if (!root) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto address  = std::dynamic_pointer_cast<TextField>(root->FindViewById("address"));
    const auto button   = std::dynamic_pointer_cast<Button>(root->FindViewById("go"));
    const auto reload   = std::dynamic_pointer_cast<Button>(root->FindViewById("reload"));
    const auto page     = std::dynamic_pointer_cast<WebView>(root->FindViewById("page"));
    const auto progress = std::dynamic_pointer_cast<Label>(root->FindViewById("load"));
    const auto underlay = root->FindViewById("underlay");
    if (!address || !button || !reload || !page || !progress || !underlay ||
        !page->SetCustomUserAgent(userAgent) || !address->SetText(initialUrl) ||
        !page->SetUrl(initialUrl)) {
        return 1;
    }
    underlay->SetVisible(showLayers);
    if (showLayers) {
        static_cast<void>(page->SetOpacity(.62f));
        page->SetForegroundImage(MakeForeground(), SkRect::MakeXYWH(166, 166, 220, 56));
    }
    const auto open = [field = std::weak_ptr(address), browser = std::weak_ptr(page)] {
        const auto source = field.lock();
        const auto target = browser.lock();
        if (source && target) {
            static_cast<void>(target->SetUrl(source->GetText()));
        }
    };
    button->SetOnClick(open);
    reload->SetOnClick([browser = std::weak_ptr(page)] {
        if (const auto target = browser.lock()) {
            static_cast<void>(target->Reload());
        }
    });
    address->AddEventListener("submit", EventPhase::TARGET, [open](ViewEvent&) { open(); });
    const auto app = Application::Create();
    if (!app) {
        return 1;
    }
    const auto window = app->OpenWindow(
        {.title_      = "NXR WebView",
         .width_      = 1100,
         .height_     = 720,
         .min_width_  = 640,
         .min_height_ = 400});
    const auto host = ElementHost::Attach(window, root);
    if (!host) {
        return 1;
    }
    bool firstFrame = true;
    bool firstPage  = true;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (firstFrame) {
            firstFrame = false;
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(frame.submitted_ - started);
            std::clog << "Skia first submit " << elapsed.count() << " ms\n";
        }
    });
    static_cast<void>(app->StartTimer(100ms, true, [&] {
        if (const auto estimate = page->GetLoadProgress()) {
            const auto text = *estimate >= 1 ? std::string("页面已加载")
                                             : "加载 " + std::to_string(int(*estimate * 100)) + "%";
            if (progress->GetText() != text) {
                progress->SetText(text);
            }
            if (firstPage && *estimate >= 1) {
                firstPage          = false;
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    Window::Clock::now() - started);
                std::clog << "Native page load estimate complete " << elapsed.count() << " ms\n";
            }
        } else if (page->GetStatus() == WebView::Status::UNAVAILABLE) {
            if (progress->GetText() != "WebView 不可用") {
                progress->SetText("WebView 不可用");
            }
        } else if (page->GetStatus() == WebView::Status::READY && progress->GetText() != "已连接") {
            progress->SetText("已连接");
        }
    }));
    app->Run();
    return 0;
}
