/** Local, native browsing and full-size raster proofs of the supplied Figma frames. */
#include "boards.h"
#include "../design/png-proof.h"
#include "ui/backend/application.h"
#include "ui/backend/system-fonts.h"
#include "ui/backend/window-options.h"

#include "include/core/SkSurface.h"
#include <iostream>
#include <optional>

namespace XOS::UI::Sample {
SkFont Font(float size, bool bold) {
    static const auto load = [](const char* name) {
        auto file = (assets / "../../design/dashboard/assets" / name).u8string();
        auto face = GetSystemFontManager()->makeFromFile(reinterpret_cast<const char*>(file.c_str()));
        if (!face) throw std::runtime_error("Missing bundled Inter font");
        return face;
    };
    static const auto regular = load("Inter-Regular.ttf"), strong = load("Inter-SemiBold.ttf");
    SkFont font(bold ? strong : regular, size);
    font.setSubpixel(true);
    return font;
}

std::shared_ptr<Label> Text(const Group& p, float x, float y, float w, float h,
                            std::string_view s, float size, SkColor color, bool bold, bool center) {
    auto label = Add<Label>(p, x, y, w, h);
    label->SetFont(Font(size, bold));
    label->SetTextColor(color);
    if (center) label->SetAttribute("text-align", "center");
    label->SetText(s);
    return label;
}

class Preview final : public ElementGroup {
public:
    void Init(int index = 2) {
        SetBackground(0xE6131418);
        tabs_ = std::make_shared<ElementGroup>();
        Place(*tabs_, 0, 7, 582, 32);
        tabs_->SetBackground(0x772C3038);
        tabs_->SetCornerRadius(10);
        AddChild(tabs_);
        for (int i = 0; i < std::ssize(boards); ++i) {
            labels_[i] = Text(tabs_, 3 + i*115, 3, 115, 26, boards[i].title, 13, 0xFFB8BCC6, true, true);
            labels_[i]->SetCornerRadius(7);
            Click(labels_[i], [owner = weak_from_this(), i] {
                if (auto live = owner.lock()) static_cast<Preview&>(*live).Select(i);
            });
        }
        Select(index);
    }

    void Select(int i) {
        if (index_ == i) return;
        auto& next = pages_[i];
        if (!next) {
            next = MakeBoard(i);
            Place(*next, 0, 0, boards[i].width, boards[i].height);
            next->SetTransformOrigin({0,YGUnitPoint}, {0,YGUnitPoint});
            AddChild(next);
        }
        if (index_ >= 0) {
            pages_[index_]->SetVisible(false);
            labels_[index_]->SetBackground(0);
            labels_[index_]->SetTextColor(0xFFB8BCC6);
        }
        index_ = i;
        next->SetVisible(true);
        labels_[i]->SetBackground(0xFF444751);
        labels_[i]->SetTextColor(SK_ColorWHITE);
        Fit();
    }

    void OnLayout() override {
        if (index_ >= 0) Fit();
    }

    const Group& Current() const { return pages_[index_]; }
    int Index() const { return index_; }

private:
    void Fit() {
        const auto r = GetBounds();
        if (r.height() <= 46 || r.width() <= 0) return;
        auto& spec = boards[index_];
        const float scale = std::min(r.width()/spec.width, (r.height()-46)/spec.height);
        auto fit = SkMatrix::Scale(scale, scale);
        fit.postTranslate((r.width()-scale*spec.width)/2, 46+(r.height()-46-scale*spec.height)/2);
        Current()->SetTransform(fit);
        tabs_->SetTransform(SkMatrix::Translate((r.width()-582)*.5f, 0));
    }

    Group tabs_;
    std::array<Group, std::size(boards)> pages_;
    std::array<std::shared_ptr<Label>, std::size(boards)> labels_;
    int index_ = -1;
};

int MeasureResize(Application& app, ElementHost& host, RenderMode renderer);
#if defined(__APPLE__)
int CheckFullscreen(Application& app, ElementHost& host, RenderMode renderer);
#endif

int Run(int argc, char** argv) {
    using namespace std::chrono_literals;
    auto renderer = RenderMode::GPU;
    auto backend = BackendKind::AUTOMATIC;
    bool smoke = false, resize = false, cache = true;
#if defined(__APPLE__)
    bool fullscreen = false;
#endif
    int index = 2;
    for (int i = 1; i < argc; ++i) {
        std::string_view flag = argv[i];
        if (flag == "--cpu") renderer = RenderMode::CPU;
        else if (flag == "--x11") backend = BackendKind::X11;
        else if (flag == "--wayland") backend = BackendKind::WAYLAND;
        else if (flag == "--no-cache") cache = false;
        else if (flag == "--blender") index = 1;
        else if (flag == "--resize") { resize = true; index = 1; }
#if defined(__APPLE__)
        else if (flag == "--fullscreen") { fullscreen = true; index = 1; }
#endif
        else if (flag == "--smoke") smoke = true;
        else if (flag == "--check" || (flag == "--png" && i+1 < argc)) {
            const auto dir = flag == "--png" ? std::filesystem::path(argv[++i]) : std::filesystem::path{};
            if (!dir.empty()) std::filesystem::create_directories(dir);
            for (int j = 0; j < std::ssize(boards); ++j) {
                auto view = MakeBoard(j);
                const auto& b = boards[j];
                auto file = dir.empty() ? std::filesystem::path{} : dir / (std::string(b.name)+".png");
                if (file.empty()) {
                    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(b.width, b.height));
                    if (!surface) return 1;
                    view->Layout({float(b.width), float(b.height)});
                    view->Paint(*surface->getCanvas());
                } else if (WriteProof(*view, b.width, b.height, 1, file, {}, {}, 0)) return 1;
                std::cout << b.title << " " << b.width << " x " << b.height << '\n';
            }
            auto gallery = std::make_shared<Preview>();
            gallery->Init();
            gallery->Layout({1360, 850});
            auto play = gallery->Current()->Animate().Y(3).Loop().Play();
            gallery->Select(0);
            if (play || !gallery->Current()->IsVisible()) return 1;
            return 0;
        } else return 1;
    }

    auto app = Application::Create(backend);
    if (!app || (backend != BackendKind::AUTOMATIC && app->GetBackend() != backend)) return 1;
    auto root = std::make_shared<Preview>();
    root->Init(index);
    if (!cache && index == 1) {
        for (const auto& view : root->Current()->GetChildren()) {
            if (auto* svg = dynamic_cast<SvgView*>(view.get())) svg->SetLayerCachingEnabled(false);
        }
    }
    auto host = ElementHost::OpenWindow(*app, {
        .title_ = "Figma   /   UI Preview", .width_ = 1400, .height_ = 856,
        .min_width_ = 640, .min_height_ = 432, .render_mode_ = renderer,
        .backdrop_ = WindowBackdrop::SIDEBAR}, root);
    if (!host) return 1;
#if defined(__APPLE__)
    if (fullscreen) return CheckFullscreen(*app, *host, renderer);
#endif
    if (resize) return MeasureResize(*app, *host, renderer);
    auto window = host->GetWindow();
    int step = 0;
    unsigned rendered = 0;
    bool correct = true;
    if (smoke) {
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            correct &= frame.render_mode_ == renderer && frame.metrics_.MatchesFrame(window->GetMetrics());
            rendered |= 1u << root->Index();
        });
        if (!app->StartTimer(550ms, true, [&] {
                if (root->Index() == 1) {
                    const auto board = root->Current();
                    const auto cube = Find(board, "cube");
                    const auto head = Find(board, "playhead");
                    const auto send = [&](Pointer type, float x, float y) {
                        const auto pt = board->GetTransform().mapPoint({x, y});
                        host->OnPointer({type, pt.x(), pt.y()});
                    };
                    send(Pointer::DOWN, 780, 480);
                    send(Pointer::MOVE, 820, 500);
                    send(Pointer::UP, 820, 500);
                    correct &= std::abs(cube->GetTransform().getTranslateX() - 40) < .1f;
                    send(Pointer::DOWN, 820, 950);
                    send(Pointer::UP, 820, 950);
                    correct &= head->HasAnimation(1);
                    root->Select(0);
                    correct &= !head->HasAnimation(1);
                }
                if (++step >= std::ssize(boards)) {
                    window->Close();
                    return;
                }
                const auto target = (step + index) % std::ssize(boards);
                const auto x = (root->GetBounds().width() - 582) / 2 + 60 + target * 115;
                host->OnPointer({Pointer::DOWN, x, 23});
                host->OnPointer({Pointer::UP, x, 23});
                correct &= root->Index() == target;
            })) return 1;
    } else {
        // Use the submitted backend, including any later device recovery or CPU fallback.
        window->SetFrameSubmissionCallback(
            [weak = std::weak_ptr<Window>{window}, last = std::optional<RenderMode>{}]
            (const FrameSubmission& frame) mutable {
                if (last == frame.render_mode_) return;
                last = frame.render_mode_;
                if (const auto live = weak.lock()) {
#if defined(__APPLE__)
                    constexpr auto gpu = "Figma   /   UI Preview   ·   Metal GPU";
#else
                    constexpr auto gpu = "Figma   /   UI Preview   ·   GPU";
#endif
                    live->SetTitle(*last == RenderMode::GPU ? gpu : "Figma   /   UI Preview   ·   CPU");
                }
            });
    }
    app->Run();
    window->SetFrameSubmissionCallback({});
    if (smoke) {
        std::cout << "Native boards mask " << rendered << " backend " << (correct ? "OK" : "check failed") << '\n';
        if (!correct || rendered != (1u << std::size(boards))-1) return 1;
    }
    return 0;
}
}

int main(int argc, char** argv) {
    try {
        return XOS::UI::Sample::Run(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
