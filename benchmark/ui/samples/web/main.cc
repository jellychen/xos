/**
 * @file main.cc
 * @brief Opens Baidu in a window with an interactive Skia address bar.
 */

#include "ui/builder/layout-builder.h"
#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/views.h"
#include "ui/view/attr/desktop-theme.h"
#include "ui/view/attr/theme-session.h"
#include "ui/view/x/window-controls.h"

#include <iostream>
#include <string>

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
    auto             mode = RenderMode::GPU;
    bool             offline = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--cpu") {
            mode = RenderMode::CPU;
        } else if (option == "--offline") {
            offline = true;
            initialUrl = "about:blank";
        } else if (option == "--layers") {
            showLayers = true;
        } else if (option == "--url" && i + 1 < argc) {
            offline = false;
            initialUrl = argv[++i];
        } else if (option == "--user-agent" && i + 1 < argc) {
            userAgent = argv[++i];
        } else {
            std::cerr << "Usage: ui_web_demo [--url URL | --offline] [--cpu] [--user-agent UA] [--layers]\n";
            return 1;
        }
    }
    std::string error;
    Theme palette;
    InstallDesktopTheme(palette, {}, DesktopThemePreset::WORKBENCH);
    auto theme = std::make_shared<ThemeSession>(std::move(palette));
    const auto  root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
        R"(<Flex width="100%" height="100%" background="@color/shell">
             <Flex flex-direction="row" height="42" align-items="center" padding-left="16"
                   gap="12" window-drag="true">
               <Flex id="native-inset" visible="false"/>
               <Label id="title" text="网页浏览" font-size="14" font-weight="600" text-align="center" flex-grow="1" min-width="0"/>
               <Label id="renderer" text-color="@color/muted" font-size="11" width="74"/>
               <Flex id="frame-controls" flex-direction="row" align-self="start" width="138" height="34" flex-shrink="0" visible="false"/>
             </Flex>
             <Flex flex-direction="row" align-items="center" gap="6" padding-horizontal="14" padding-bottom="10">
               <Button id="back" style="DesktopQuiet" icon="back" icon-size="16" borderless="true" width="32" height="30" accessibility-label="后退"/>
               <Button id="forward" style="DesktopQuiet" icon="forward" icon-size="16" borderless="true" width="32" height="30" accessibility-label="前进"/>
               <Button id="reload" style="DesktopQuiet" text="刷新" width="50" height="30"/>
               <Button id="home" style="DesktopQuiet" text="百度" width="50" height="30"/>
               <TextField id="address" flex-grow="1" min-width="0" height="30" font-size="13" corner-radius="9" placeholder="输入网址" />
               <Button id="go" style="DesktopPrimary" text="打开" width="58" height="30"/>
               <Label id="load" width="78" height="30" text-align="center" text="正在加载…" text-color="@color/muted" />
             </Flex>
             <Flex height="1" width="100%" background="@color/line"/>
             <Flex width="100%" flex-grow="1" background="@color/stage">
               <Label id="underlay" text="Skia · 背景" position="absolute" left="24" top="78" width="208"
                      height="72" corner-radius="12" background="#205791" text-color="#FFFFFF"
                      text-align="center" font-size="22" />
               <WebView id="page" position="absolute" left="0" top="0" right="0" bottom="0" />
               <Flex id="overlay" position="absolute" left="24" top="162" width="208"
                     padding="14" gap="10" background="@color/panel" border-color="@color/line" border-width="1" corner-radius="14">
                 <Label text="交互面板" font-weight="650" height="22" font-size="15"/>
                 <Button id="counter" style="DesktopPrimary" text="点击计数 · 0" height="32"/>
                 <TextField id="note" height="32" placeholder="试试在这里输入"/>
                 <Button id="opacity" text="网页不透明" height="32"/>
               </Flex>
             </Flex>
           </Flex>)",
        {.theme_session_ = theme},
        error));
    if (!root) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto address  = std::dynamic_pointer_cast<TextField>(root->FindViewById("address"));
    const auto button   = std::dynamic_pointer_cast<Button>(root->FindViewById("go"));
    const auto reload   = std::dynamic_pointer_cast<Button>(root->FindViewById("reload"));
    const auto back     = std::dynamic_pointer_cast<Button>(root->FindViewById("back"));
    const auto forward  = std::dynamic_pointer_cast<Button>(root->FindViewById("forward"));
    const auto home     = std::dynamic_pointer_cast<Button>(root->FindViewById("home"));
    const auto title    = std::dynamic_pointer_cast<Label>(root->FindViewById("title"));
    const auto renderer = std::dynamic_pointer_cast<Label>(root->FindViewById("renderer"));
    const auto page     = std::dynamic_pointer_cast<WebView>(root->FindViewById("page"));
    const auto progress = std::dynamic_pointer_cast<Label>(root->FindViewById("load"));
    const auto underlay = root->FindViewById("underlay");
    const auto overlay = root->FindViewById("overlay");
    const auto counter = std::dynamic_pointer_cast<Button>(root->FindViewById("counter"));
    const auto opacity = std::dynamic_pointer_cast<Button>(root->FindViewById("opacity"));
    if (!address || !button || !reload || !page || !progress || !underlay || !back || !forward ||
        !home || !title || !renderer || !overlay || !counter || !opacity ||
        !page->SetCustomUserAgent(userAgent) || !address->SetText(initialUrl)) {
        return 1;
    }
    if (offline) {
        page->SetHtml(R"HTML(<!doctype html><meta charset="utf-8"><title>WebView</title>
<style>
body{margin:0;padding:8vw;background:#f4f7fc;color:#172842;font:16px "Microsoft YaHei",sans-serif}
small{color:#2357b9;font-weight:bold;letter-spacing:2px}h1{font-size:32px;margin:16px 0}
p{line-height:1.8;color:#43536c}button{font:inherit;border:none;border-radius:8px;
background:#2357b9;color:white;padding:12px 24px;cursor:pointer}output{margin-left:20px}
</style>
<small>XOS UI / WEBVIEW</small><h1>本地交互页面</h1>
<p>上方地址栏由 Skia 绘制。下方按钮在网页中运行 JavaScript，刷新后计数归零。</p>
<button onclick="count.value = Number(count.value) + 1">点击计数</button>
<output id="count">0</output>)HTML");
    } else if (!page->SetUrl(initialUrl)) {
        return 1;
    }
    underlay->SetVisible(showLayers);
    overlay->SetVisible(showLayers);
    if (showLayers) {
        static_cast<void>(page->SetOpacity(.62f));
        page->SetForegroundElement(overlay);
        counter->SetOnClick([weak = std::weak_ptr(counter), count = 0]() mutable {
            if (const auto target = weak.lock()) {
                target->SetText("点击计数 · " + std::to_string(++count));
            }
        });
        opacity->SetOnClick([weak = std::weak_ptr(opacity), page, opaque = false]() mutable {
            opaque = !opaque;
            static_cast<void>(page->SetOpacity(opaque ? 1.f : .62f));
            if (const auto target = weak.lock()) {
                target->SetText(opaque ? "网页半透明" : "网页不透明");
            }
        });
    }
    const auto open = [field = std::weak_ptr(address), browser = std::weak_ptr(page)] {
        const auto source = field.lock();
        const auto target = browser.lock();
        if (source && target) {
            static_cast<void>(target->SetUrl(source->GetText()));
        }
    };
    button->SetOnClick(open);
    back->SetOnClick([page] { static_cast<void>(page->GoBack()); });
    forward->SetOnClick([page] { static_cast<void>(page->GoForward()); });
    home->SetOnClick([page] { static_cast<void>(page->SetUrl("https://www.baidu.com/")); });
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
    const bool layered = showLayers && app->GetBackend() == BackendKind::WINDOWS;
    const auto window = app->OpenWindow(
        {.title_      = "NXR WebView",
         .width_      = 1100,
         .height_     = 720,
         .layered_ = layered,
         .min_width_  = 640,
         .min_height_ = 400,
         .render_mode_ = mode,
         .titlebar_button_center_ = 21,
         .custom_title_bar_ = true,
        });
    if (!window) return 1;
    WindowControls chrome;
    chrome.Attach(root);
    chrome.Sync(*window, window->GetAppearance().dark_);
    const auto applyAppearance = [theme](WindowAppearance appearance) {
        auto next = theme->GetTheme();
        UpdateDesktopColors(next, appearance, DesktopThemePreset::WORKBENCH);
        if (next != theme->GetTheme()) static_cast<void>(theme->SetTheme(std::move(next)));
    };
    window->SetAppearanceCallback(applyAppearance);
    applyAppearance(window->GetAppearance());
    const auto host = ElementHost::Attach(window, root);
    if (!host) {
        return 1;
    }
    bool firstFrame = true;
    bool firstPage  = true;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        chrome.Sync(*window, window->GetAppearance().dark_);
        const auto backend = frame.render_mode_ == RenderMode::CPU ? "Skia · CPU" :
#if defined(NXR_UI_D3D12_ONLY)
                             "Skia · DX12";
#else
                             "Skia · GPU";
#endif
        if (renderer->GetText() != backend) renderer->SetText(backend);
        if (firstFrame) {
            firstFrame = false;
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::milliseconds>(frame.submitted_ - started);
            std::clog << "Skia first submit " << elapsed.count() << " ms\n";
        }
    });
    std::string lastUrl;
    static_cast<void>(app->StartTimer(100ms, true, [&] {
        const auto state = page->GetNavigationState();
        back->SetEnabled(state.can_go_back_);
        forward->SetEnabled(state.can_go_forward_);
        if (!state.title_.empty() && state.title_ != title->GetText()) title->SetText(state.title_);
        if (!state.url_.empty() && state.url_ != lastUrl) {
            lastUrl = state.url_;
            if (address->GetText() != lastUrl) static_cast<void>(address->SetText(lastUrl));
        }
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
