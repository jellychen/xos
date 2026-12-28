/**
 * @file tree-view-tests.cc
 * @brief Verifies visibility indexing and bounded Skia row realization at one million nodes.
 */

#include "ui/builder/layout-builder.h"
#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/container/tree-model.h"
#include "ui/view/controller/container/tree-view.h"
#include "ui/view/model/data-model.h"
#include "common/files/tempfile/tempfile.h"
#include "common/files/util.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <random>

namespace XOS::UI {
namespace {

constexpr std::uint32_t kMillion = 1'000'000;
constexpr std::uint64_t kIdBase  = std::uint64_t{1} << 57;

/**
 * @brief Original 1×1 red PNG for XML-relative icon and fallback checks.
 */
constexpr std::uint8_t kIconPng[]{
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x00, 0x00,
    0x00, 0x90, 0x77, 0x53, 0xde, 0x00, 0x00, 0x00, 0x0c, 0x49, 0x44, 0x41, 0x54, 0x78,
    0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0x00, 0x00, 0x03, 0x01, 0x01, 0x00, 0xc9, 0xfe, 0x92,
    0xef, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

/**
 * @brief Verify XML resource resolution, default file/folder icons and visibility.
 * @return True when the expected icon pixels display and can be hidden.
 */
bool CheckXmlTreeIcons() {
    const auto folder = Common::TempFile::TemporaryDirectory({});
    if (!folder || !Common::WriteFileAtomically(folder.GetValue().Path() / "mark.png", kIconPng)) {
        return false;
    }
    std::string          error;
    const auto           tree    = std::dynamic_pointer_cast<TreeView>(BuildLayoutXml(
        R"(<TreeView row-height="20" file-icon-src="mark.png" folder-icon-src="mark.png" />)",
        {.directory_ = folder.GetValue().Path()},
        error));
    const auto           surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(180, 60));
    constexpr std::array nodes{
        TreeNode{1, 0, true},
        TreeNode{2, 1}
    };
    if (!tree || !surface || !tree->SetNodes(nodes)) {
        std::cerr << error << '\n';
        return false;
    }
    const auto draw = [&] {
        tree->Layout(SkSize::Make(180, 60));
        surface->getCanvas()->clear(SK_ColorWHITE);
        tree->Paint(*surface->getCanvas());
    };
    SkPixmap pixels;
    draw();
    if (!surface->peekPixels(&pixels) || pixels.getColor(30, 10) != SK_ColorRED ||
        pixels.getColor(44, 30) != SK_ColorRED || tree->GetIndent() != 14 || !tree->SetIndent(28) ||
        tree->GetIndent() != 28) {
        return false;
    }
    draw();
    if (!surface->peekPixels(&pixels) || pixels.getColor(30, 10) != SK_ColorRED ||
        pixels.getColor(58, 30) != SK_ColorRED || pixels.getColor(44, 30) == SK_ColorRED ||
        !tree->SetAttribute("show-icons", "false")) {
        return false;
    }
    draw();
    return surface->peekPixels(&pixels) && pixels.getColor(30, 10) != SK_ColorRED &&
           pixels.getColor(58, 30) != SK_ColorRED;
}

/**
 * @brief Compare indexed visibility with a direct parent walk after mixed disclosure changes.
 * @return True when rank and selection match the oracle at every iteration.
 */
bool CheckProjection() {
    std::mt19937          random(4187);
    std::vector<TreeNode> nodes{
        {0, 0, true}
    };
    std::vector<std::uint32_t> parents{0};
    std::vector<std::uint32_t> path{0};
    for (std::uint32_t i = 1; i < 300; ++i) {
        const auto depth = static_cast<std::uint32_t>(random() % (path.size() + 1));
        path.resize(depth);
        parents.push_back(path.empty() ? i : path.back());
        path.push_back(i);
        nodes.push_back({i, depth, random() % 2 == 0});
    }
    const auto model = Detail::TreeModel::Create(nodes);
    if (!model) {
        return false;
    }
    for (int iteration = 0; iteration < 500; ++iteration) {
        std::size_t count        = 0;
        std::size_t enabledCount = 0;
        for (std::uint32_t node = 0; node < nodes.size(); ++node) {
            bool visible = true;
            for (auto child = node; parents[child] != child;) {
                child = parents[child];
                visible &= nodes[child].expanded_;
            }
            const auto rank = model->Rank(node);
            if (visible != rank.has_value() ||
                (visible && (*rank != count || count >= model->VisibleCount() ||
                             model->Select(count++) != node))) {
                return false;
            }
            const auto enabledRank = model->Rank(node, true);
            if ((visible && nodes[node].enabled_) != enabledRank.has_value() ||
                (enabledRank &&
                 (*enabledRank != enabledCount || enabledCount >= model->VisibleCount(true) ||
                  model->Select(enabledCount++, true) != node))) {
                return false;
            }
        }
        if (count != model->VisibleCount() || enabledCount != model->VisibleCount(true)) {
            return false;
        }
        const auto next = static_cast<std::uint32_t>(random() % nodes.size());
        if (iteration % 2 == 0) {
            nodes[next].enabled_ = !nodes[next].enabled_;
            model->SetEnabled(next, nodes[next].enabled_);
        } else if (model->HasChildren(next)) {
            nodes[next].expanded_ = !nodes[next].expanded_;
            model->SetExpanded(next, nodes[next].expanded_);
        }
    }
    return true;
}

/**
 * @brief Exercise a million nested levels without recursion on tree depth.
 * @return True when collapse, hidden disclosure, reopening and lookup are correct.
 */
bool CheckDeepTree() {
    std::vector<TreeNode> nodes;
    nodes.reserve(kMillion);
    for (std::uint32_t i = 0; i < kMillion; ++i) {
        nodes.push_back({kIdBase + i, i, true});
    }
    auto model = Detail::TreeModel::Create(nodes);
    if (!model || model->VisibleCount() != kMillion ||
        model->Select(kMillion - 1) != kMillion - 1) {
        return false;
    }
    model->SetExpanded(0, false);
    model->SetExpanded(kMillion - 3, false);
    if (model->VisibleCount() != 1 || model->Rank(kMillion - 1)) {
        return false;
    }
    model->SetExpanded(0, true);
    if (model->VisibleCount() != kMillion - 2 || model->Rank(kMillion - 2)) {
        return false;
    }
    model->SetExpanded(kMillion - 3, true);
    if (model->VisibleCount() != kMillion || model->Rank(kMillion - 1) != kMillion - 1) {
        return false;
    }
    model.reset();
    for (auto& node : nodes) {
        node.expanded_ = false;
    }
    model = Detail::TreeModel::Create(nodes);
    return model && model->Reveal(kMillion - 1) == 0 && model->VisibleCount() == kMillion &&
           model->Rank(kMillion - 1) == kMillion - 1;
}

/**
 * @brief Search collapsed labels, verify Unicode matching and reveal a deep target in one change.
 * @return True when search, projection, events and viewport APIs agree.
 */
bool CheckTreeSearch() {
    TreeView             tree;
    constexpr std::array nodes{
        TreeNode{10, 0},
        TreeNode{20, 1},
        TreeNode{30, 2},
        TreeNode{40, 0},
        TreeNode{50, 0}
    };
    if (!tree.SetNodes(
            nodes, [](auto id) { return id == 30 ? std::string("Straße") : std::to_string(id); })) {
        return false;
    }
    tree.Layout(SkSize::Make(200, 44));
    if (tree.FindNext("STRASSE") != 30 || tree.FindNext("STRASSE", {.visible_only_ = true}) ||
        tree.FindNext("STRASSE", {.case_sensitive_ = true}) || tree.FindNext("missing") ||
        tree.GetVisibleIndex(30)) {
        return false;
    }
    std::size_t revealed = 0;
    std::size_t found    = 0;
    std::size_t missed   = 0;
    tree.AddEventListener("node-revealed", EventPhase::TARGET, [&](ViewEvent&) { ++revealed; });
    tree.AddEventListener("node-found", EventPhase::TARGET, [&](ViewEvent&) { ++found; });
    tree.AddEventListener("search-miss", EventPhase::TARGET, [&](ViewEvent&) { ++missed; });
    if (tree.SearchAndReveal("strasse") != 30 || !tree.IsExpanded(10) || !tree.IsExpanded(20) ||
        !tree.IsNodeInViewport(30) || !tree.EnsureNodeVisible(30) || tree.GetSelection() != 30 ||
        tree.SearchAndReveal("missing") || revealed != 1 || found != 1 || missed != 1 ||
        tree.EnsureNodeVisible(123456)) {
        return false;
    }
    tree.SetSearchProvider([](std::string_view term, const TreeSearchOptions&) {
        return term == "indexed" ? std::optional<std::uint64_t>{40}
                                 : std::optional<std::uint64_t>{987654};
    });
    return tree.FindNext("indexed") == 40 && !tree.FindNext("wrong") &&
           tree.ScrollToNode(40, {.alignment_ = TreeScrollAlignment::START}) &&
           tree.IsNodeInViewport(40);
}

/**
 * @brief Render sparse windows into a million-node branch and check viewport reconciliation.
 * @return True if labels, selection and anchor survive disclosure and snapshot changes.
 */
bool CheckWideTree() {
    using Clock = std::chrono::steady_clock;
    std::string error;
    const auto  tree = std::dynamic_pointer_cast<TreeView>(
        BuildLayoutXml(R"(<TreeView row-height="20" indent="12" scrollbar="true" />)", {}, error));
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320, 240));
    if (!tree || !surface) {
        std::cerr << error << '\n';
        return false;
    }
    const auto draw = [&] {
        tree->Layout(SkSize::Make(320, 240));
        tree->Paint(*surface->getCanvas());
    };
    draw();
    std::vector<TreeNode> nodes;
    nodes.reserve(kMillion);
    nodes.push_back({kIdBase, 0, false});
    for (std::uint32_t i = 1; i < kMillion - 1; ++i) {
        nodes.push_back({kIdBase + i, 1, false});
    }
    nodes.push_back({kIdBase + kMillion - 1, 0, false});

    std::vector<std::uint64_t> labels;
    const auto                 started = Clock::now();
    if (!tree->SetNodes(nodes, [&](std::uint64_t id) {
            labels.push_back(id);
            return "Node " + std::to_string(id);
        })) {
        return false;
    }
    const auto installed = Clock::now();
    draw();
    if (tree->GetNodeCount() != kMillion || tree->GetVisibleCount() != 2 || labels.size() != 2 ||
        !tree->SetExpanded(kIdBase, true) || tree->GetVisibleCount() != kMillion) {
        return false;
    }
    const auto icon = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(8, 8));
    if (!icon) {
        return false;
    }
    icon->getCanvas()->clear(SK_ColorRED);
    const auto  iconImage = icon->makeImageSnapshot();
    std::size_t iconReads = 0;
    tree->SetIconProvider([&](std::uint64_t) {
        ++iconReads;
        return iconImage;
    });
    draw();
    SkPixmap pixels;
    if (iconReads == 0 || iconReads > 18 || !surface->peekPixels(&pixels) ||
        pixels.getColor(30, 10) != SK_ColorRED) {
        return false;
    }
    tree->SetIconProvider({});
    std::vector<double> milliseconds;
    constexpr double    kRowHeight = 20;
    for (std::uint32_t pass = 0; pass < 120; ++pass) {
        const auto row = (pass * 7907) % (kMillion - 25);
        labels.clear();
        const auto before = Clock::now();
        tree->ScrollTo(row * kRowHeight + .5);
        draw();
        milliseconds.push_back(
            std::chrono::duration<double, std::milli>(Clock::now() - before).count());
        if (tree->GetRealizedCount() < 12 || tree->GetRealizedCount() > 18 || labels.size() > 18 ||
            tree->GetVisibleNode(row) != kIdBase + row ||
            tree->GetScrollOffset() != row * kRowHeight + .5) {
            return false;
        }
    }
    std::ranges::sort(milliseconds);

    const auto disabled = kIdBase + kMillion / 2;
    tree->SetMultiSelect(true);
    if (!tree->SetNodeEnabled(disabled, false)) {
        return false;
    }
    auto shared = std::make_shared<DataModel>();
    if (!shared->ResetRange(kMillion,kIdBase) || !tree->BindSelection(shared)) return false;
    labels.clear();
    std::vector<double> projected;
    for (int pass = 0; pass < 120; ++pass) {
        const auto before = Clock::now();
        const auto last = kIdBase + kMillion - 1 - pass % 2;
        if (!shared->Selection().SelectRange(kIdBase,last) ||
            tree->GetSelectedCount() != kMillion - 1 - pass % 2 ||
            !tree->ToggleSelection(kIdBase+8) ||
            shared->Selection().Count() != kMillion - 2 - pass % 2 ||
            shared->Selection().Contains(disabled) || shared->Selection().Contains(kIdBase+8) ||
            tree->GetSelection() != last || tree->GetRealizedCount()>18) return false;
        projected.push_back(std::chrono::duration<double,std::micro>(Clock::now()-before).count());
    }
    std::ranges::sort(projected);
    std::cout << "TreeView: shared million-row range + toggle p95 " << projected[113] << " us\n";
    if (!tree->BindSelection({})) return false;
    labels.clear();
    std::vector<double> ranges;
    ranges.reserve(120);
    for (int pass = 0; pass < 120; ++pass) {
        const auto before = Clock::now();
        if (!tree->SelectRange(kIdBase, kIdBase + kMillion - 1 - pass % 2)) {
            return false;
        }
        ranges.push_back(std::chrono::duration<double, std::micro>(Clock::now() - before).count());
        if (tree->GetSelectedCount() != kMillion - 1 - pass % 2 || tree->IsNodeSelected(disabled) ||
            !labels.empty() || tree->GetRealizedCount() > 18) {
            return false;
        }
    }
    if (!tree->SetNodeEnabled(disabled, true) || tree->IsNodeSelected(disabled) ||
        tree->GetSelectedCount() != kMillion - 2) {
        return false;
    }
    std::size_t visited = 0;
    if (!tree->VisitSelection([&](std::uint64_t) { return ++visited < 3; }) || visited != 3) {
        return false;
    }
    nodes.front().expanded_ = true;
    const auto replaced     = nodes[10].id_;
    const auto active       = tree->GetSelection();
    nodes[10].id_           = kIdBase + kMillion;
    std::swap(nodes[1], nodes[2]);
    if (!tree->SetNodes(nodes) || tree->GetSelectedCount() != kMillion - 3 ||
        tree->GetSelection() != active || !tree->IsNodeSelected(kIdBase + 1) ||
        !tree->IsNodeSelected(kIdBase + 2) || tree->IsNodeSelected(replaced) ||
        tree->IsNodeSelected(kIdBase + kMillion) || tree->IsNodeSelected(disabled)) {
        return false;
    }
    tree->SetMultiSelect(false);
    std::ranges::sort(ranges);
    std::cout << "TreeView: million-row range selection p95 " << ranges[113] << " us\n";

    std::string selected;
    tree->AddEventListener("selection-changed", EventPhase::TARGET, [&](ViewEvent& event) {
        selected = std::get<std::string>(event.GetValue());
    });
    const auto last = nodes.back().id_;
    if (!tree->ScrollToNode(last) || !tree->Select(last) || selected != std::to_string(last) ||
        !tree->SetExpanded(kIdBase, false) || tree->GetVisibleIndex(last) != 1 ||
        tree->GetSelection() != last) {
        return false;
    }
    if (!tree->SetExpanded(kIdBase, true)) {
        return false;
    }

    constexpr auto kAnchor = kMillion / 2;
    tree->ScrollTo(kAnchor * kRowHeight + .5);
    if (!tree->Select(kIdBase + kAnchor) || !tree->SetExpanded(kIdBase, false) ||
        tree->GetSelection() != kIdBase || tree->GetScrollOffset() != 0 ||
        selected != std::to_string(kIdBase)) {
        return false;
    }
    constexpr std::array kDuplicate{
        TreeNode{1, 0},
        TreeNode{1, 0}
    };
    constexpr std::array kInvalidDepth{
        TreeNode{2, 0},
        TreeNode{3, 2}
    };
    if (tree->SetNodes(kDuplicate) || tree->SetNodes(kInvalidDepth) ||
        tree->GetNodeCount() != kMillion) {
        return false;
    }
    constexpr std::array kReplacement{
        TreeNode{kIdBase, 0},
        TreeNode{     33, 0}
    };
    if (!tree->SetNodes(kReplacement) || tree->GetVisibleCount() != 2 ||
        tree->GetSelection() != kIdBase || tree->GetVisibleNode(1) != 33) {
        return false;
    }
    std::cout << "TreeView: 1000000-node snapshot "
              << std::chrono::duration<double, std::milli>(installed - started).count()
              << " ms, 120 scroll + raster frames p95 " << milliseconds[113] << " ms\n";
    return true;
}

/**
 * @brief Verify that disclosure and enablement do not add previously excluded rows.
 * @return True when selection tracks stable IDs across projection changes.
 */
bool CheckSelectionProjection() {
    TreeView tree;
    tree.SetMultiSelect(true);
    constexpr std::array nodes{
        TreeNode{1, 0, true},
        TreeNode{2, 1},
        TreeNode{3, 1, false, false},
        TreeNode{4, 1},
        TreeNode{5, 2},
        TreeNode{6, 0}
    };
    if (!tree.SetNodes(nodes) || !tree.SelectRange(1, 6) || tree.GetSelectedCount() != 4 ||
        !tree.EnsureNodeVisible(5) || tree.IsNodeSelected(5) || !tree.SetNodeEnabled(3, true) ||
        tree.IsNodeSelected(3) || tree.GetSelectedCount() != 4) {
        return false;
    }
    if (!tree.SetExpanded(1, false) || tree.GetSelectedCount() != 2 || !tree.IsNodeSelected(1) ||
        !tree.IsNodeSelected(6) || !tree.SetExpanded(1, true) || tree.IsNodeSelected(2)) {
        return false;
    }
    constexpr std::array exact{std::uint64_t{5}, std::uint64_t{2}, std::uint64_t{5}};
    constexpr std::array replacement{
        TreeNode{6, 0},
        TreeNode{2, 0},
        TreeNode{7, 0}
    };
    return tree.SetSelectedNodes(exact) && tree.GetSelectedCount() == 2 &&
           tree.GetSelection() == 5 && tree.SetNodes(replacement) && tree.GetSelectedCount() == 1 &&
           tree.GetSelection() == 2 && tree.IsNodeSelected(2) && !tree.IsNodeSelected(7);
}

/**
 * @brief Exercise ordered insertion, deletion, replacement, moving and transactional rollback.
 * @return True when preorder and disclosure agree after independent edits.
 */
bool CheckTreeEdits() {
    TreeView             tree;
    constexpr std::array seed{
        TreeNode{1, 0, true},
        TreeNode{2, 1},
        TreeNode{3, 0}
    };
    constexpr std::array inserted{
        TreeNode{4, 0, true},
        TreeNode{5, 1},
        TreeNode{6, 0}
    };
    constexpr std::array replacement{
        TreeNode{2, 0},
        TreeNode{8, 1}
    };
    const std::array edits{
        TreeEdit{
                 .kind_      = TreeEdit::Kind::INSERT,
                 .target_    = 2,
                 .placement_ = TreePlacement::AFTER,
                 .nodes_     = inserted},
        TreeEdit{
                 .kind_          = TreeEdit::Kind::MOVE,
                 .target_        = 3,
                 .source_        = 4,
                 .nodes_         = {},
                 .expand_target_ = true},
        TreeEdit{.kind_ = TreeEdit::Kind::REPLACE, .target_ = 2, .nodes_ = replacement},
        TreeEdit{.kind_ = TreeEdit::Kind::REMOVE, .target_ = 6, .nodes_ = {}},
    };
    if (!tree.SetNodes(seed) || !tree.ApplyEdits(edits) || tree.GetNodeCount() != 6 ||
        tree.GetVisibleCount() != 5 || tree.GetVisibleIndex(5) != 4 || tree.GetVisibleIndex(8)) {
        return false;
    }
    std::vector<std::uint64_t> visited;
    if (!tree.VisitNodes(
            [&](const TreeNode& node) {
                visited.push_back(node.id_);
                return true;
            },
            3) ||
        visited != std::vector<std::uint64_t>{3, 4, 5}) {
        return false;
    }
    const std::array invalid{
        TreeEdit{.kind_ = TreeEdit::Kind::REMOVE, .target_ = 1, .nodes_ = {}},
        TreeEdit{.kind_ = TreeEdit::Kind::MOVE, .target_ = 5, .source_ = 3, .nodes_ = {}},
    };
    if (tree.ApplyEdits(invalid) || tree.GetNodeCount() != 6 || tree.GetVisibleNode(0) != 1) {
        return false;
    }

    constexpr std::size_t kBatch = 4096;
    std::vector<TreeNode> leaves;
    leaves.reserve(kBatch);
    for (std::size_t id = 100; id < 100 + kBatch; ++id) {
        leaves.push_back({id, 0});
    }
    std::vector<TreeEdit> batch;
    for (const auto& leaf : leaves) {
        batch.push_back(
            {.kind_ = TreeEdit::Kind::INSERT, .target_ = 3, .nodes_ = std::span(&leaf, 1)});
    }
    if (!tree.ApplyEdits(batch) || tree.GetNodeCount() != kBatch + 6 ||
        tree.GetVisibleNode(tree.GetVisibleCount() - 1) != leaves.back().id_ || !tree.Select(5) ||
        !tree.ClearChildren(3) || tree.GetNodeCount() != 4 || tree.GetSelection() ||
        tree.GetVisibleIndex(3) != 2 || tree.ClearChildren(999999)) {
        return false;
    }
    if (!tree.Clear() || tree.GetNodeCount() != 0 || tree.GetVisibleCount() != 0) {
        return false;
    }

    constexpr TreeNode lazy{.id_ = 99, .depth_ = 0, .expandable_ = true};
    constexpr TreeNode child{100, 0};
    bool               loaded = false;
    tree.AddEventListener("node-expanded", EventPhase::TARGET, [&](ViewEvent&) {
        loaded = tree.InsertNodes(std::span(&child, 1), 99);
    });
    return tree.SetNodes(std::span(&lazy, 1)) && tree.SetExpanded(99, true) && loaded &&
           tree.GetVisibleNode(1) == 100;
}

}

/**
 * @brief Run correctness and scale checks independent of a native desktop session.
 * @return True when all tree checks pass.
 */
bool CheckTreeView() {
    if (!CheckXmlTreeIcons()) {
        std::cerr << "Tree XML icon configuration failed.\n";
        return false;
    }
    if (!CheckProjection()) {
        std::cerr << "Tree visibility disagrees with the preorder oracle.\n";
        return false;
    }
    if (!CheckDeepTree()) {
        std::cerr << "Tree disclosure failed at one million nesting levels.\n";
        return false;
    }
    if (!CheckWideTree()) {
        std::cerr << "Tree row realization or viewport reconciliation failed.\n";
        return false;
    }
    if (!CheckTreeSearch()) {
        std::cerr << "Tree search, ancestor reveal or viewport queries failed.\n";
        return false;
    }
    if (!CheckSelectionProjection()) {
        std::cerr << "Tree selection did not survive projection changes by stable ID.\n";
        return false;
    }
    if (!CheckTreeEdits()) {
        std::cerr << "Tree batch edits or rollback produced invalid topology.\n";
        return false;
    }
    return true;
}

/**
 * @brief Exercise a million-row tree on the requested native renderer and display clock.
 * @param kind Desktop backend.
 * @param mode Expected CPU or GPU render mode.
 * @return True when all paced frames use the requested renderer and a bounded row pool.
 */
bool CheckNativeTreeView(BackendKind kind, RenderMode mode) {
    using namespace std::chrono_literals;
    auto app = Application::Create(kind);
    if (!app) {
        return false;
    }
    const auto window = app->OpenWindow(
        {.title_ = "Virtual tree playback", .width_ = 360, .height_ = 260, .render_mode_ = mode});
    const auto            tree = std::make_shared<TreeView>();
    std::vector<TreeNode> nodes;
    nodes.reserve(kMillion);
    nodes.push_back({0, 0, true});
    for (std::uint32_t id = 1; id < kMillion; ++id) {
        nodes.push_back({id, 1});
    }
    if (!window || !tree->SetNodes(nodes, [](auto id) { return "File " + std::to_string(id); })) {
        return false;
    }
    const auto host = ElementHost::Attach(window, tree);
    if (!host) {
        return false;
    }

    std::vector<double> drawTimes;
    drawTimes.reserve(90);
    Window::Clock::time_point first{};
    Window::Clock::time_point last{};
    bool                      scheduled = false;
    bool                      valid     = true;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        valid &= frame.render_mode_ == mode && frame.gpu_readback_ == Window::Clock::duration{} &&
                 tree->GetRealizedCount() > 0 && tree->GetRealizedCount() <= 24;
        if (scheduled && frame.display_paced_) {
            if (drawTimes.empty()) {
                first = frame.submitted_;
            }
            last = frame.submitted_;
            drawTimes.push_back(std::chrono::duration<double, std::milli>(
                                    frame.draw_finished_ - frame.draw_started_)
                                    .count());
        }
        if (valid && drawTimes.size() < 90 && (!scheduled || frame.display_paced_)) {
            scheduled = window->RequestVSync([&](Window::Clock::time_point) {
                const auto row = (drawTimes.size() + 1) * 9949;
                tree->ScrollTo(static_cast<double>(row) * 22 + .5);
            });
            valid &= scheduled;
        }
    });
    const auto deadline = Window::Clock::now() + 8s;
    while (valid && drawTimes.size() < 90 && Window::Clock::now() < deadline && app->Pump(16ms)) {
    }
    window->SetFrameSubmissionCallback({});
    if (!valid || drawTimes.size() != 90 || last <= first) {
        std::cerr << "Native tree renderer or pacing failed after " << drawTimes.size()
                  << " frames.\n";
        return false;
    }
    std::size_t started   = 0;
    std::size_t finished  = 0;
    std::size_t cancelled = 0;
    tree->AddEventListener(
        "scroll-animation-started", EventPhase::TARGET, [&](ViewEvent&) { ++started; });
    tree->AddEventListener(
        "scroll-animation-finished", EventPhase::TARGET, [&](ViewEvent&) { ++finished; });
    tree->AddEventListener(
        "scroll-animation-cancelled", EventPhase::TARGET, [&](ViewEvent&) { ++cancelled; });
    const auto animated = !window->GetAppearance().reduced_motion_;
    if (animated) {
        if (!tree->ScrollToNode(20, {.duration_ = 300ms}) || !tree->IsScrollAnimating()) {
            return false;
        }
        tree->CancelScrollAnimation();
        if (tree->IsScrollAnimating() || started != 1 || cancelled != 1 || finished != 0) {
            return false;
        }
    }
    constexpr std::uint64_t kDestination = 500;
    const auto              from         = tree->GetScrollOffset();
    if (!tree->EnsureNodeVisible(
            kDestination, {.alignment_ = TreeScrollAlignment::CENTER, .duration_ = 220ms})) {
        return false;
    }
    bool       moved          = false;
    const auto scrollDeadline = Window::Clock::now() + 4s;
    while (tree->IsScrollAnimating() && Window::Clock::now() < scrollDeadline && app->Pump(8ms)) {
        moved |= !tree->IsNodeInViewport(kDestination) && tree->GetScrollOffset() < from;
    }
    if (tree->IsScrollAnimating() || !tree->IsNodeInViewport(kDestination) ||
        (animated && (!moved || started != 2 || finished != 1)) ||
        (!animated && (started != 0 || finished != 0))) {
        std::cerr << "Native tree reveal did not settle at its destination.\n";
        return false;
    }
    window->Close();
    app->Pump(0ms);
    std::ranges::sort(drawTimes);
    std::cout << "Native TreeView: " << (mode == RenderMode::GPU ? "GPU" : "CPU") << ", "
              << (drawTimes.size() - 1) / std::chrono::duration<double>(last - first).count()
              << " submissions/s, draw p95 " << drawTimes[85] << " ms\n";
    return true;
}

}
