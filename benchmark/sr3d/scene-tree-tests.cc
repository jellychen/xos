/**
 * @file scene-tree-tests.cc
 * @brief Exercise the native scene tree at its real sidebar width with no GPU or window.
 */

#include "app/sr3d/components/module/scene-tree/v.h"
#include "app/sr3d/components/module/workspace-divider/v.h"
#include "app/sr3d/components/module/scene-disclosure/v.h"
#include "common/thread/run-loop.h"
#include "components/nerion/utils/write-png.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace XOS::Sr3d::Detail {

/** @brief Resolve production assets without a platform bundle. */
std::filesystem::path FindAssets() {
    return SR3D_TEST_ASSETS;
}

namespace {

/** @brief Leave checks enabled on release builds. */
void Check(bool ok, Key message) {
    if (!ok) {
        throw std::runtime_error(std::string(message));
    }
}

/** @brief Paint the real recycled rows and export an optional two-times density review image. */
void Render(UI::Element& view, const std::string& path, int minHeight = 0) {
    const int w       = 2 * int(view.GetBounds().width() + 20);
    const int h       = 2 * std::max(minHeight, int(view.GetBounds().height() + 20));
    auto      surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(w, h));
    auto*     canvas  = surface->getCanvas();
    canvas->clear(CurrentPalette().frame_);
    canvas->scale(2, 2);
    canvas->translate(10, 10);
    view.Paint(*canvas);
    if (!path.empty()) {
        Nerion::Image pixels{
            {w, h},
            {}
        };
        pixels.pixels_.resize(w * h * 4);
        Check(
            surface->readPixels(
                SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kPremul_SkAlphaType),
                pixels.pixels_.data(),
                w * 4,
                0,
                0),
            "read scene image");
        Nerion::Detail::WritePng(pixels, path, true);
    }
}

/** @brief Check layout coordinates across both repeated and nested list content. */
float Left(const UI::Element& item) {
    float left = 0;
    for (const auto* p = &item; p; p = p->GetParent()) {
        left += p->GetBounds().left();
    }
    return left;
}

/** @brief Verify the two approved scenes, rebinds, rapid reversals and reduced motion. */
void Run(const std::shared_ptr<WindowEvents>& events, const std::string& output) {
    const auto tree    = std::make_shared<SceneTreeView>(events);
    const auto divider = std::make_shared<WorkspaceDivider>(events, PaneAxis::SCENE_HEIGHT);
    State      state;
    state.objects_[0].kind_ = 4;
    state.selected_objects_.clear();
    const auto empty = state.scene_.Insert(SceneKind::FOLDER, -1, 0, "文件夹");
    const auto build = [&](float width = 296) {
        tree->Synchronize(state);
        std::string error;
        const auto  height = SceneHeight(state);
        auto        node   = SceneTree(state, ActionPublisher(events)).Width(width).Height(height);
        auto root = std::dynamic_pointer_cast<UI::ElementGroup>(UI::BuildLayout(node, {}, error));
        Check(bool(root), error);
        divider->ArrangeScene(SkRect::MakeWH(width, 800), root, height);
        tree->Mount(*root);
        root->Layout(SkSize::Make(width, height));
        return root;
    };
    auto       panel = build();
    const auto tick  = [&](SceneChevron::Clock::time_point now) {
        const bool active = tree->OnFrame(now);
        panel->Layout(SkSize::Make(296, 800));
        return active;
    };
    const auto paint = [&](Key name) {
        Render(
            *panel,
            output.empty() ? std::string{} : output + "/tree-" + std::string(name) + ".png");
    };
    const auto view = [&](const std::string& id) {
        auto item = panel->FindViewById(id);
        Check(bool(item), "missing " + id);
        return item;
    };
    paint("simple");
    Check(!panel->FindViewById(ArrowId(empty)), "empty folder has an arrow");
    Check(
        SceneHeight(state) == 128 && DescribeScene(state).rows_.size() == 2,
        "unexpected trailing platform row");
    State sample;
    sample.repaired_ = true;
    Check(
        DescribeScene(sample).rows_.size() == 2 && SceneHeight(sample) == 128,
        "lost repair source");
    sample.mode_ = Mode::RENDER;
    Check(DescribeScene(sample).environment_ && SceneHeight(sample) == 128, "lost environment");
    const auto torus   = state.scene_.Id(SceneKind::OBJECT, 0);
    const auto caption = [&](SceneId id) { return view("scene-caption-" + std::to_string(id)); };
    Check(Left(*caption(empty)) == Left(*caption(torus)), "empty folder and mesh are misaligned");
    state.scene_.rows_.clear();
    state.objects_.emplace_back().kind_ = 4;
    state.objects_.emplace_back().kind_ = 1;
    state.objects_.emplace_back().kind_ = 0;
    state.objects_[1].locked_           = true;
    const auto box                      = state.scene_.Insert(SceneKind::OBJECT, 3);
    const auto assembly                 = state.scene_.Insert(SceneKind::FOLDER, -1, 0, "装配件");
    state.scene_.Insert(SceneKind::OBJECT, 2, assembly);
    const auto rings = state.scene_.Insert(SceneKind::FOLDER, -1, assembly, "连接环组");
    state.scene_.Insert(SceneKind::OBJECT, 1, rings, "圆环.001");
    const auto ring         = state.scene_.Insert(SceneKind::OBJECT, 0, rings);
    state.selected_objects_ = {0};
    panel                   = build();
    paint("deep");
    Check(Left(*caption(assembly)) == Left(*caption(box)), "sibling alignment");
    Check(Left(*caption(rings)) == Left(*caption(assembly)) + 18, "folder indent");
    Check(Left(*caption(ring)) == Left(*caption(rings)) + 18, "object indent");
    const auto arrow  = [&](SceneId id) { return view(ArrowId(id)); };
    const auto down   = [&](SceneId id) { return arrow(id)->GetTransform().getSkewY(); };
    const auto settle = [&](SceneId id) {
        tick(SceneChevron::Clock::now() + std::chrono::milliseconds(250));
        auto glyph = std::dynamic_pointer_cast<SceneChevron>(arrow(id));
        return glyph &&
               !glyph->OnFrame(SceneChevron::Clock::now() + std::chrono::milliseconds(200));
    };
    Check(down(rings) > .99f, "expanded group arrow");
    const int slot                     = state.scene_.Find(rings);
    state.scene_.rows_[slot].expanded_ = false;
    panel                              = build();
    Check(panel->GetBounds().height() == 240 && caption(ring), "children vanished before fold");
    Check(down(rings) > .99f, "fold animation starts at displayed angle");
    const auto glyph = std::dynamic_pointer_cast<SceneChevron>(arrow(rings));
    Check(
        glyph && glyph->OnFrame(SceneChevron::Clock::now() + std::chrono::milliseconds(25)),
        "no intermediate frame");
    Check(tick(SceneChevron::Clock::now() + std::chrono::milliseconds(40)), "no row frames");
    const auto midway = panel->GetBounds().height();
    Check(midway > 184 && midway < 240, "missing intermediate panel height");
    Check(view("scene-branch-reveal")->GetBounds().height() == midway - 184, "unmatched reveal");
    const auto halfway = down(rings);
    Check(halfway > 0 && halfway < 1, "rotation missed intermediate angle");
    state.scene_.rows_[slot].expanded_ = true;
    panel                              = build();
    Check(panel->GetBounds().height() == midway, "reversal changed height");
    Check(std::abs(down(rings) - halfway) < .001f, "reversal snapped");
    Check(settle(rings) && down(rings) > .99f, "reverse turn completion");
    state.scene_.rows_[slot].expanded_ = false;
    panel                              = build();
    Check(settle(rings) && std::abs(down(rings)) < .001f, "fold completion");
    Check(!panel->FindViewById("scene-caption-" + std::to_string(ring)), "collapsed children");
    Check(
        panel->GetBounds().height() == 184 && !panel->FindViewById("scene-branch-reveal"),
        "temporary rows survived fold");
    paint("folded");
    // Exercise both full turns with the same fixed frame times as an animation export.
    for (bool open : {true, false}) {
        state.scene_.rows_[slot].expanded_ = open;
        const auto origin                  = SceneChevron::Clock::now();
        panel                              = build();
        const auto mark                    = std::dynamic_pointer_cast<SceneChevron>(arrow(rings));
        Check(bool(mark), "recycled disclosure has no artwork");
        auto last           = down(rings);
        auto previousHeight = panel->GetBounds().height();
        for (int frame = 0; frame <= 11; ++frame) {
            const auto time = origin + std::chrono::milliseconds(frame * 20);
            mark->OnFrame(time);
            tick(time);
            const auto height = panel->GetBounds().height();
            Check(
                open ? height >= previousHeight : height <= previousHeight, "non-monotonic reveal");
            previousHeight   = height;
            const auto value = down(rings);
            Check(open ? value >= last : value <= last, "non-monotonic group turn");
            last = value;
            if (!output.empty()) {
                Render(
                    *panel,
                    output + (open ? "/open-" : "/close-") + std::to_string(frame) + ".png",
                    260);
            }
        }
        Check(settle(rings), "group turn did not settle");
    }
    /*
     * A manually sized panel must still animate its rows without losing the preference.
     */
    events->Publish(RestorePane{264, PaneAxis::SCENE_HEIGHT});
    state.scene_.rows_[slot].expanded_ = true;
    panel                              = build();
    tick(SceneChevron::Clock::now() + std::chrono::milliseconds(65));
    Check(panel->GetBounds().height() == 264, "fold overwrote manual height");
    Check(view("scene-branch-reveal")->GetBounds().height() > 0, "manual panel lost disclosure");
    Check(settle(rings) && panel->GetBounds().height() == 264, "manual height did not persist");
    events->Publish(RestorePane{0, PaneAxis::SCENE_HEIGHT});
    state.scene_.rows_[slot].expanded_ = false;
    panel                              = build();
    Check(settle(rings), "reset automatic height");

    state.expanded_ = false;
    panel           = build();
    Check(tick(SceneChevron::Clock::now() + std::chrono::milliseconds(70)), "root frame");
    Check(
        panel->GetBounds().height() > 120 && panel->GetBounds().height() < 184,
        "root height snapped");
    Check(down(0) > .99f && settle(0) && std::abs(down(0)) < .001f, "collection turn");
    Check(panel->GetBounds().height() == 120, "root did not close");
    state.expanded_ = true;
    panel           = build();
    Check(tree->GetBounds().height() > 0 && tree->IsVisible(), "unreachable root opening frame");
    Check(panel->GetBounds().height() == 120, "root did not reopen at collapsed height");
    Check(tick(SceneChevron::Clock::now() + std::chrono::milliseconds(60)), "root stopped early");
    Check(panel->GetBounds().height() > 120 && panel->GetBounds().height() < 184, "root opening");
    Check(settle(0) && panel->GetBounds().height() == 184, "root did not open");
    state.expanded_                    = false;
    panel                              = build();
    state.animate_                     = false;
    state.expanded_                    = true;
    state.scene_.rows_[slot].expanded_ = true;
    panel                              = build(288);
    Check(down(0) > .99f && down(rings) > .99f, "reduced motion");
    state.filter_ = 2;
    panel         = build();
    Check(!panel->FindViewById(ArrowId(rings)), "filtered group without visible children");
    Check(bool(arrow(assembly)), "group containing only another group");

    // Recycle through several pages and confirm that the old group arrows disappear.
    state.filter_ = 0;
    for (int i = 4; i < 64; ++i) {
        state.objects_.emplace_back().kind_ = 0;
    }
    state.scene_ = SceneOutline::Flat(64, 0);
    state.selected_objects_.clear();
    panel           = build();
    const auto list = std::dynamic_pointer_cast<UI::ListView>(tree->GetChildren().front());
    Check(list && list->GetRealizedCount() < 20, "virtual list expanded the whole document");
    list->ScrollToIndex(63);
    panel->Layout(SkSize::Make(296, SceneHeight(state)));
    Check(bool(caption(state.scene_.rows_[63].id_)), "last object unreachable");
    Check(!panel->FindViewById(ArrowId(rings)), "stale arrow on recycled row");
    Check(list->GetRealizedCount() < 20, "scroll retained offscreen rows");

    /*
     * Keep a large animated branch bounded, even with repeated reversals. Its last
     * child must remain reachable after virtualization takes over.
     */
    list->ScrollTo(0);
    state.animate_    = true;
    const auto parent = state.scene_.Insert(SceneKind::FOLDER, -1, 0, "大分组");
    for (int i = 1; i < int(state.scene_.rows_.size()); ++i) {
        state.scene_.rows_[i].depth_ = 1;
    }
    Check(state.scene_.Valid(64, 0), "invalid large branch");
    panel = build();
    for (int i = 0; i < 8; ++i) {
        const float oldHeight           = panel->GetBounds().height();
        state.scene_.rows_[0].expanded_ = (i % 2) != 0;
        panel                           = build();
        Check(panel->GetBounds().height() == oldHeight, "large branch reversal jumped");
        tick(SceneChevron::Clock::now() + std::chrono::milliseconds(46));
        auto preview = std::dynamic_pointer_cast<UI::ElementGroup>(view("scene-branch-reveal"));
        Check(preview && preview->GetChildren().size() <= 8, "unbounded animated descendants");
        Check(list->GetRealizedCount() < 20, "unbounded animated list");
    }
    Check(settle(parent) && panel->GetBounds().height() == 296, "large branch completion");
    Check(!panel->FindViewById("scene-branch-reveal"), "preview survived reversal");
    list->ScrollToIndex(64);
    panel->Layout(SkSize::Make(296, 800));
    Check(bool(caption(state.scene_.rows_[64].id_)), "last descendant unreachable");
}
}
}

/** @brief Pass a destination directory to export native reference images. */
int main(int argc, char** argv) {
    using namespace XOS::Sr3d::Detail;
    try {
        Check(SetLanguage("zh"), "Chinese locale");
        XOS::Common::RunLoop loop(32);
        Run(std::make_shared<WindowEvents>(loop.GetTaskRunner()), argc > 1 ? argv[1] : "");
        std::cout << "Scene tree layout and motion checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
