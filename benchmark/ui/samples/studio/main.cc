/**
 * @file main.cc
 * @brief Opt-in local inspector and XML editor. It installs no hooks in production windows.
 */
#include "ui/ui.h"
#include "../design/png-proof.h"
#include "ui/backend/unicode.h"
#include "ui/backend/key-event.h"
#include "ui/view/attr/attributes.h"
#include "ui/view/controller/basic/label.h"
#include "ui/view/controller/basic/text-field.h"
#include "ui/view/controller/basic/check-box.h"
#include "ui/builder/view-factory.h"
#include "ui/view/attr/desktop-theme.h"
#include "developer-files.h"
#if !defined(XOS_UI_DISABLE_VIEW_SLIDER)
#include "ui/view/controller/basic/slider.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_COMBO_BOX)
#include "ui/view/controller/basic/combo-box.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SCROLL_VIEW)
#include "ui/view/controller/container/scroll-view.h"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>

namespace {
using namespace XOS::UI;
namespace UI = XOS::UI::Builder;

constexpr auto example = R"(<Column id="card" gap="16" padding="28" background="#ffffff" corner-radius="18">
  <Row id="badge" gap="8" height="20">
    <View id="dot" width="10" height="10" background="@color/accent" corner-radius="5"/>
    <Text id="category" text="WORKSPACE" text-color="@color/accent" font-weight="700"/>
  </Row>
  <Text id="title" text="工作区设置" font-size="26" height="42" text-color="#142132"/>
  <Input id="name" placeholder="工作区名称" height="42" corner-radius="8"/>
  <CheckBox id="notify" text="接收项目更新" height="26" checked="true"/>
  <Button id="save" text="保存设置" height="42" corner-radius="8"
          button-color="@color/accent" text-color="#ffffff" on-click="save"/>
</Column>)";

LayoutNode* ById(LayoutNode& node, std::string_view id) {
    const auto it = node.attributes_.find("id");
    if (it != node.attributes_.end() && it->second == id) return &node;
    for (auto& child : node.children_) {
        if (auto* found = ById(child, id)) return found;
    }
    return nullptr;
}

class Studio {
public:
    bool Start(std::string_view source, std::filesystem::path file, std::filesystem::path theme) {
        file_ = std::move(file);
        theme_ = std::move(theme);
        disk_ = source;
        for (const auto& path : {file_, theme_}) {
            std::error_code ec;
            if (!path.empty()) stamps_[path] = std::filesystem::last_write_time(path, ec);
        }
        directory_ = file_.parent_path();
        auto input = [](std::string_view name, std::string_view value) {
            return UI::Input().Id(name).Height(34).Radius(6).Attr("text", value);
        };
        auto action = [](std::string_view text, auto callback) {
            return UI::Button(text).Height(36).Radius(7).Grow(1).OnClick(callback);
        };
        auto state = [this, &action](std::string_view text, std::optional<ElementState> value) {
            return action(text, [this, value] { PreviewState(value); });
        };
        auto tree = UI::Column().Id("tree").Grow(1).Gap(4).Attr("visible", false);
        for (std::size_t i = 0; i < pageSize; ++i) {
            tree.Children(UI::Button("").Id("node-" + std::to_string(i)).Height(30).Radius(6)
                .OnClick([this, i] {
                    const auto row = index_ / pageSize * pageSize + i;
                    if (row < nodes_.size()) {
                        if (auto view = nodes_[row].view.lock()) Inspect(*view);
                    }
                }));
        }
        tree.Children(UI::Row().Gap(6).Children(
            action("<", [this] { StepPage(-1); }), action(">", [this] { StepPage(1); })));
        auto shell = UI::Row().Background("#eef2f7").Children(
            UI::Column().Width(400).Padding(20).Gap(12).Background("#ffffff").Children(
                UI::Text("界面编辑器").Height(28).FontSize(19).Color("#152335"),
                UI::Text("布局 XML").Height(18).Color("#506583"),
                std::move(tree),
                UI::Input().Id("source").Grow(1).Radius(8).Attr("multiline", true)
                    .Attr("vertical-scrollbar", true).Attr("text-vertical-align", "top")
                    .Attr("line-height", "19").Attr("max-length", "8388608")
                    .Attr("text", source),
                UI::Row().Gap(8).Children(
                    action("更新预览", [this] { Apply(false); }).Primary(),
                    action("复制 XML", [this] { Copy(); })),
                UI::Text(theme_.empty() ? "主题色  ·  @color/accent" : "外部主题  ·  文件变化时自动更新")
                    .Height(18).Color("#506583"),
                UI::Row().Gap(8).Children(input("accent", "#315de7").Grow(1).Visible(theme_.empty()),
                    action("应用主题", [this] { Apply(false); }))
            ),
            UI::Column().Grow(1).Padding(18).Gap(8).Children(
                UI::Text("预览   /   点击组件检查属性").Height(24).Color("#435575"),
                UI::Text("").Id("timing").Height(20).Color("#506583").FontSize(12),
                UI::Column().Id("preview").Grow(1).Attr("min-height", "80")
                    .On("capture-pointer-down", [this](ViewEvent& event) { Inspect(event.GetTarget()); }),
                UI::Column().Background("#ffffff").Radius(12).Padding(16).Gap(9).Children(
                    UI::Row().Gap(6).Children(
                        action("上一项", [this] { Step(-1); }),
                        action("下一项", [this] { Step(1); }),
                        action("组件树", [this] { Tree(); })),
                    UI::Text("").Id("path").Height(22).Color("#223556").Attr("text-overflow", "ellipsis"),
                    UI::Text("").Id("geometry").Height(20).Color("#516780"),
                    UI::Row().Gap(5).Children(
                        state("实时", {}), state("常规", ElementState::NORMAL),
                        state("悬停", ElementState::HOVER), state("按下", ElementState::PRESSED),
                        state("焦点", ElementState::FOCUS), state("禁用", ElementState::DISABLED)),
                    UI::Text("").Id("trace").Height(18).FontSize(12).Color("#506583"),
                    UI::Row().Gap(8).Children(input("property", "corner-radius").Width(148),
                        input("value", "12").Grow(1), action("应用属性", [this] { Apply(true); })),
                    UI::Text("").Id("status").Color("#34568c").Height(36).Attr("wrap", true)
                )
            )
        );
        std::string error;
        Theme tools;
        InstallDesktopTheme(tools, {}, DesktopThemePreset::WORKBENCH);
        root_ = std::dynamic_pointer_cast<ElementGroup>(BuildLayout(shell, {.theme_ = &tools}, error));
        if (!root_) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return false;
        }
        preview_ = Find<ElementGroup>("preview");
        for (const auto& name : {"source", "accent", "property", "value"}) {
            fields_[name] = Find<TextField>(name);
            if (!fields_[name]) return false;
        }
        status_ = Find<Label>("status");
        path_ = Find<Label>("path");
        geometry_ = Find<Label>("geometry");
        trace_ = Find<Label>("trace");
        timing_ = Find<Label>("timing");
        if (!status_ || !path_ || !geometry_ || !trace_ || !timing_ || !preview_) return false;
        for (const auto* type : {"click", "text-changed", "checked-changed", "pointer-down"}) {
            for (auto phase : {EventPhase::CAPTURE, EventPhase::BUBBLE}) {
                preview_->AddEventListener(type, phase, [this](ViewEvent& event) {
                    const auto id = std::string(event.GetTarget().GetId());
                    if (event.GetPhase() == EventPhase::CAPTURE) {
                        trace_->SetText("捕获  →  #" + id + "   " + std::string(event.GetType()));
                    } else {
                        trace_->SetText("捕获  →  #" + id + "   " + std::string(event.GetType()) + "  →  冒泡");
                    }
                });
            }
        }
        fields_.at("source")->SetOnTextChanged([this](TextField&) {
            pending_ = Clock::now() + std::chrono::milliseconds(280);
        });
        return Apply(false);
    }

    bool CheckWatch(const std::filesystem::path& directory) {
        std::error_code ec;
        if (!std::filesystem::create_directory(directory, ec)) return false;
        const auto path = directory / "layout.xml";
        auto stamp = std::filesystem::file_time_type::clock::now();
        auto now = Clock::now();
        const auto save = [&](std::string_view xml) {
            std::ofstream out(path, std::ios::binary);
            out << xml;
            out.close();
            if (!out) return false;
            stamp += std::chrono::seconds(4);
            std::filesystem::last_write_time(path, stamp, ec);
            return !ec;
        };
        const auto poll = [&] { Tick(now += std::chrono::seconds(1)); };
        constexpr auto initial = "<Column id='initial'/>";
        constexpr auto local = "<Column id='local'/>";
        constexpr auto incoming = "<Column id='incoming'/>";
        if (!save(initial) || !Start(initial, path, {})) return false;
        checking_ = true;
        auto& source = *fields_.at("source");
        auto original = preview_->GetChildren().front();
        if (!save("<Column>")) return false;
        poll();
        if (source.GetText() != "<Column>" || preview_->GetChildren().front() != original ||
            !save(initial)) return false;
        poll();
        if (source.GetText() != initial || preview_->GetChildren().front() == original ||
            !source.SetText(local) || !Apply(false) || !save(incoming)) return false;
        poll();
        if (source.GetText() != local || !incoming_ || !source.SetText(initial)) return false;
        poll();
        return !incoming_ && source.GetText() == incoming &&
               preview_->GetChildren().front()->GetId() == "incoming";
    }

    bool CheckFocus() {
        auto host = root_->GetElementHost();
        const auto input = [&] { return std::dynamic_pointer_cast<TextField>(preview_->FindViewById("name")); };
        auto edit = input();
        if (!edit || !edit->SetText("abcdef") || !edit->RequestFocus()) return false;
        edit->SetSelection(2, 5);
        if (!Apply(false) || !input() || input() == edit || host->GetFocusedElement() != input() ||
            !host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"X"}) ||
            input()->GetText() != "abXf") return false;
        edit = input();
        if (!host->OnTextInput({.type_ = TextInputEvent::Type::MARK, .text_ = u"Y"}) ||
            !edit->HasMarkedText() || Apply(false) || input() != edit ||
            !host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"Y"})) return false;
        Tick();
        auto source = fields_.at("source");
        return input() && input() != edit && input()->GetText() == "abXYf" &&
               source->RequestFocus() && Apply(false) && host->GetFocusedElement() == source;
    }

    bool Check(bool sample) {
        root_->Layout({1024, 720});
        checking_ = true;
        if (sample) {
            auto edit = std::dynamic_pointer_cast<TextField>(preview_->FindViewById("name"));
            auto toggle = std::dynamic_pointer_cast<CheckBox>(preview_->FindViewById("notify"));
            if (!edit || !toggle || !edit->SetText("preserved")) return false;
            edit->SetSelection(2, 5);
            toggle->SetChecked(false);
            if (!Apply(false)) return false;
            edit = std::dynamic_pointer_cast<TextField>(preview_->FindViewById("name"));
            toggle = std::dynamic_pointer_cast<CheckBox>(preview_->FindViewById("notify"));
            if (!edit || edit->GetText() != "preserved" || edit->GetSelectionAnchor() != 2 ||
                edit->GetSelectionCaret() != 5 || !toggle || toggle->IsChecked()) return false;
            Tree();
            Step(1);
            Tree();
            PreviewState(ElementState::HOVER);
            if (!inspected_.lock() || inspected_.lock()->GetState() != ElementState::HOVER) return false;
            PreviewState({});
            auto title = preview_->FindViewById("title");
            if (!title) return false;
            Inspect(*title);
            if (!fields_.at("property")->SetText("font-size") ||
                !fields_.at("value")->SetText("19") || !Apply(true)) return false;
            auto changed = std::dynamic_pointer_cast<Label>(preview_->FindViewById("title"));
            if (!changed || changed->GetFontSize() != 19 || !fields_.at("value")->SetText("bad") ||
                Apply(true) || preview_->FindViewById("title") != changed) return false;
            if (!fields_.at("accent")->SetText("#e45843") || !Apply(false)) return false;
            edit.reset();
            toggle.reset();
            title.reset();
            changed.reset();
            for (int i = 0; i < 100; ++i) {
                std::weak_ptr<Element> previous = preview_->GetChildren().front();
                if (!Apply(false) || !previous.expired() || preview_->GetChildren().size() != 1) return false;
            }
#if !defined(XOS_UI_DISABLE_VIEW_SLIDER)
            if (!fields_.at("source")->SetText("<Column><Slider id='scale' value='0.5'/></Column>") ||
                !Apply(false)) return false;
            const auto slider = [&] { return std::dynamic_pointer_cast<Slider>(preview_->FindViewById("scale")); };
            if (!slider()) return false;
            slider()->SetValue(.75f);
            if (!Apply(false) || !slider() || slider()->GetValue() != .75f ||
                !fields_.at("source")->SetText("<Column><Slider id='scale' value='0.25'/></Column>") ||
                !Apply(false) || !slider() || slider()->GetValue() != .25f) return false;
#endif
            if (!fields_.at("source")->SetText("<Column><Input id='name' text='new'/></Column>") ||
                !Apply(false)) return false;
            edit = std::dynamic_pointer_cast<TextField>(preview_->FindViewById("name"));
            if (!edit || edit->GetText() != "new") return false;
        }
        auto current = preview_->GetChildren().front();
        return fields_.at("source")->SetText("<Column>") && !Apply(false) &&
               preview_->GetChildren().front() == current;
    }
    const std::shared_ptr<ElementGroup>& Root() const { return root_; }

    bool Shortcut(const KeyEvent& key) {
        if (!key.pressed_ || key.alt_ || !(key.control_ || key.super_)) return false;
        if (key.symbol_ == 'r' || key.symbol_ == 'R') {
            Apply(false);
            return true;
        }
        if (key.shift_ && (key.symbol_ == 'i' || key.symbol_ == 'I')) {
            Tree();
            return true;
        }
        return false;
    }
    bool Composing() const {
        const auto host = root_->GetElementHost();
        auto edit = host ? std::dynamic_pointer_cast<TextField>(host->GetFocusedElement()) : nullptr;
        return fields_.at("source")->HasMarkedText() || (edit && edit->HasMarkedText());
    }

    void Tick(Window::Clock::time_point now = Window::Clock::now()) {
        if (Composing()) return;
        bool refresh = pending_ && now >= *pending_;
        if (!refresh && now < next_poll_) return;
        if (now >= next_poll_) {
            next_poll_ = now + std::chrono::milliseconds(500);
            for (const auto& file : {file_, theme_}) {
                if (file.empty()) continue;
                std::error_code ec;
                const auto stamp = std::filesystem::last_write_time(file, ec);
                if (ec || stamps_[file] == stamp) continue;
                if (file == theme_) {
                    refresh = true;
                } else {
                    std::ifstream stream(file, std::ios::binary);
                    if (!stream) continue;
                    std::string next(std::istreambuf_iterator<char>(stream), {});
                    if (stream.bad() || std::filesystem::last_write_time(file, ec) != stamp || ec) continue;
                    if (next == disk_) incoming_.reset();
                    else incoming_ = std::move(next);
                    conflict_reported_ = false;
                }
                stamps_[file] = stamp;
            }
        }
        auto& editor = *fields_.at("source");
        if (incoming_ && (editor.GetText() == disk_ || editor.GetText() == *incoming_)) {
            if (!editor.SetText(*incoming_)) { Report("无法读入修改后的文件"); incoming_.reset(); return; }
            disk_ = std::move(*incoming_);
            incoming_.reset();
            refresh = true;
        }
        if (refresh) {
            pending_.reset();
            if (!Apply(false)) return;
        }
        if (incoming_ && (refresh || !conflict_reported_)) {
            Report("文件已在外部修改，已保留编辑器中的改动");
            conflict_reported_ = true;
        }
    }

    void Submitted(const FrameSubmission& frame, const ElementDrawTiming* draw) {
        auto tasks = std::exchange(after_layout_, {});
        for (auto& task : tasks) task();
        if (!draw || frame.submitted_ < next_sample_) return;
        next_sample_ = frame.submitted_ + std::chrono::milliseconds(500);
        auto ms = [](auto t) { return std::chrono::duration<double, std::milli>(t).count(); };
        char line[200];
        std::snprintf(line, sizeof(line),
            "%s   Layout %.2f ms   Paint %.2f ms   Submit %.2f ms   %d x %d px   Cache %s",
            frame.render_mode_ == RenderMode::GPU ? "GPU" : "CPU", ms(draw->layout_), ms(draw->paint_),
            ms(frame.submitted_ - frame.draw_finished_), frame.paint_bounds_.width(), frame.paint_bounds_.height(),
            draw->gpu_cache_bytes_ ? (std::to_string(*draw->gpu_cache_bytes_ / 1048576) + " MiB").c_str() : "N/A");
        timing_->SetText(line);
    }

private:
    using Clock = Window::Clock;
    struct Node {
        std::weak_ptr<Element> view;
        std::string tag;
        std::size_t line;
        std::vector<std::size_t> address;
    };
    static LayoutNode* Follow(LayoutNode& root, const Node& item) {
        auto* node = &root;
        for (auto index : item.address) {
            if (node->children_.size() <= index) return nullptr;
            node = &node->children_[index];
        }
        return node->name_ == item.tag ? node : nullptr;
    }
    void Tree() {
        auto tree = Find<ElementGroup>("tree");
        const bool visible = !tree->IsVisible();
        if (visible) RefreshTree();
        tree->SetVisible(visible);
        fields_.at("source")->SetVisible(!visible);
    }
    static constexpr std::size_t pageSize = 12;
    void StepPage(int delta) {
        if (nodes_.empty()) return;
        const auto pages = int((nodes_.size() + pageSize - 1) / pageSize);
        const auto page = (int(index_ / pageSize) + pages + delta) % pages;
        if (auto item = nodes_[page * pageSize].view.lock()) Inspect(*item);
    }
    void RefreshTree() {
        for (std::size_t i = 0; i < pageSize; ++i) {
            const auto row = index_ / pageSize * pageSize + i;
            auto item = Find<Label>("node-" + std::to_string(i));
            item->SetVisible(row < nodes_.size());
            if (row >= nodes_.size()) continue;
            auto& node = nodes_[row];
            auto view = node.view.lock();
            if (!view) continue;
            std::string text = row == index_ ? "> " : "  ";
            text += std::string(node.address.size() * 2, ' ') + node.tag;
            if (!view->GetId().empty()) text += "  #" + std::string(view->GetId());
            item->SetText(text + "   L" + std::to_string(node.line));
        }
    }
    void Step(int delta) {
        if (nodes_.empty()) return;
        const auto count = int(nodes_.size());
        const auto i = (int(index_) + count + delta) % count;
        if (auto item = nodes_[i].view.lock()) Inspect(*item);
    }
    void PreviewState(std::optional<ElementState> state) {
        if (auto target = inspected_.lock()) target->SetStatePreview(state);
    }
    void Preserve(Element& before, Element& after, LayoutNode& prev, LayoutNode& next) {
        if (prev.name_ != next.name_ || typeid(before) != typeid(after)) return;
        const auto unchanged = [&](const char* key) {
            const auto a = prev.attributes_.find(key), b = next.attributes_.find(key);
            return a == prev.attributes_.end() ? b == next.attributes_.end()
                : b != next.attributes_.end() && a->second == b->second;
        };
        if (auto* edit = dynamic_cast<TextField*>(&before); edit && unchanged("text")) {
            auto& out = static_cast<TextField&>(after);
            if (edit->GetInputType() == TextField::InputType::PASSWORD ||
                edit->GetInputType() != out.GetInputType() || edit->HasMarkedText()) return;
            if (out.SetText(edit->GetText())) {
                out.SetSelection(edit->GetSelectionAnchor(), edit->GetSelectionCaret());
            }
        }
#if !defined(XOS_UI_DISABLE_VIEW_SLIDER)
        if (auto* slider = dynamic_cast<Slider*>(&before); slider && unchanged("value")) {
            static_cast<Slider&>(after).SetValue(slider->GetValue());
        }
#endif
        if (auto* toggle = dynamic_cast<CheckBox*>(&before); toggle && unchanged("checked")) {
            static_cast<CheckBox&>(after).SetChecked(toggle->IsChecked());
        }
#if !defined(XOS_UI_DISABLE_VIEW_COMBO_BOX)
        if (auto* box = dynamic_cast<ComboBox*>(&before); box && unchanged("selected-index") &&
            unchanged("items")) {
            static_cast<void>(static_cast<ComboBox&>(after).SetSelectedIndex(box->GetSelectedIndex()));
        }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SCROLL_VIEW)
        if (auto* scroll = dynamic_cast<ScrollView*>(&before)) {
            after_layout_.push_back([weak = after.weak_from_this(), offset = scroll->GetScrollOffset()] {
                if (auto view = weak.lock()) static_cast<ScrollView&>(*view).ScrollTo(offset);
            });
        }
#endif
    }
    template<class T> std::shared_ptr<T> Find(std::string_view id) const {
        return std::dynamic_pointer_cast<T>(root_->FindViewById(id));
    }
    bool Diagnostic(const std::string& error) {
        if (file_.empty()) return Report(error);
        const auto path = file_.u8string();
        return Report(std::string(path.begin(), path.end()) + ": " + error);
    }
    bool Report(std::string_view message, bool ok = false) {
        status_->SetTextColor(ok ? 0xff165c4c : 0xffab352a);
        status_->SetText(message);
        if (!ok && !checking_) std::fprintf(stderr, "%.*s\n", int(message.size()), message.data());
        return ok;
    }
    void Inspect(Element& view) {
        auto* target = &view;
        while (target && target != preview_.get()) {
            const auto it = std::ranges::find_if(nodes_, [&](auto& n) { return n.view.lock().get() == target; });
            if (it != nodes_.end()) {
                index_ = std::size_t(it - nodes_.begin());
                break;
            }
            target = target->GetParent();
        }
        if (!target || target == preview_.get()) return;
        if (inspected_.lock().get() != target) PreviewState({});
        inspected_ = target->weak_from_this();
        if (Find<ElementGroup>("tree")->IsVisible()) RefreshTree();
        selected_ = target->GetId();
        std::string path;
        for (auto* p = target; p && p != preview_.get(); p = p->GetParent()) {
            const auto id = p->GetId();
            if (!id.empty()) path = "#" + std::string(id) + (path.empty() ? "" : "  /  " + path);
        }
        path_->SetText(nodes_[index_].tag + "  L" + std::to_string(nodes_[index_].line) + "   " + path);
        const auto b = target->GetBounds();
        char line[192];
        std::snprintf(line, sizeof(line), "x %.1f   y %.1f     %.1f × %.1f     透明度 %.2f     绘制版本 %llu",
                      b.x(), b.y(), b.width(), b.height(), target->GetOpacity(),
                      static_cast<unsigned long long>(target->GetPaintRevision()));
        geometry_->SetText(line);
        const auto node = Follow(current_, nodes_[index_]);
        if (node) {
            const auto found = node->attributes_.find(fields_.at("property")->GetText());
            static_cast<void>(fields_.at("value")->SetText(
                found != node->attributes_.end() ? std::string_view(found->second) : std::string_view{}));
        }
    }
    bool Apply(bool change) {
        if (Composing()) {
            if (!change) pending_ = Clock::now();
            return false;
        }
        std::string error;
        auto parsed = ParseLayoutXml(fields_.at("source")->GetText(), error);
        if (!parsed) return Diagnostic(error);
        const auto accent = fields_.at("accent")->GetText();
        if (theme_.empty() && !Detail::ParseColor(accent)) return Report("请输入有效的主题颜色，例如 #315de7");
        std::optional<std::string> replacement;
        if (change) {
            auto* node = selected_.empty() ? (nodes_.empty() ? nullptr : Follow(*parsed, nodes_[index_]))
                                           : ById(*parsed, selected_);
            if (!node) return Report("所选节点已改变，请更新预览后重新选择");
            const auto key = fields_.at("property")->GetText();
            if (key.empty()) return Report("请先填写属性名称");
            node->Attr(key, fields_.at("value")->GetText());
            replacement = SerializeLayoutXml(*parsed, error);
            if (!replacement) return Report(error);
            parsed = ParseLayoutXml(*replacement, error);
            if (!parsed) return Report(error);
        }
        Theme theme;
        if (!theme_.empty()) {
            auto loaded = LoadThemeFile(theme_, error);
            if (!loaded) return Report(error);
            theme = std::move(*loaded);
        } else theme.SetResource("color/accent", accent);
        LayoutOptions options;
        std::map<const LayoutNode*, std::weak_ptr<Element>> targets;
        options.inspect_ = [&](const LayoutNode& node, Element& view) { targets[&node] = view.weak_from_this(); };
        options.theme_ = &theme;
        options.directory_ = directory_;
        options.on_event_ = [this](std::string_view name, ViewEvent& e) {
            Report(std::string(e.GetType()) + "  →  " + std::string(name), true);
        };
        auto next = BuildLayout(*parsed, options, error);
        if (!next) return Diagnostic(error);
        std::vector<Node> built;
        std::vector<std::size_t> address;
        const auto collect = [&](auto&& self, LayoutNode& node) -> void {
            const auto found = targets.find(&node);
            if (found == targets.end()) return;
            built.push_back({found->second, node.name_, node.line_, address});
            for (std::size_t i = 0; i < node.children_.size(); ++i) {
                address.push_back(i);
                self(self, node.children_[i]);
                address.pop_back();
            }
        };
        collect(collect, *parsed);
        if (built.empty()) return Report("未找到组件");
        const auto old = preview_->GetChildren().empty() ? nullptr : preview_->GetChildren().front();
        if (!preview_->AddChild(next)) return Report("预览挂载失败");
        if (replacement && !fields_.at("source")->SetText(*replacement)) {
            static_cast<void>(preview_->RemoveChild(*next));
            return Report("编辑器不能保存这次变更");
        }
        after_layout_.clear();
        if (old) {
            const auto host = root_->GetElementHost();
            const auto focus = host ? host->GetFocusedElement() : nullptr;
            std::shared_ptr<Element> restore;
            std::map<std::string, Node*, std::less<>> prior;
            for (auto& node : nodes_) {
                if (auto view = node.view.lock(); view && !view->GetId().empty())
                    prior.emplace(view->GetId(), &node);
            }
            for (auto& node : built) {
                auto view = node.view.lock();
                if (!view) continue;
                const auto it = prior.find(view->GetId());
                if (it == prior.end()) continue;
                auto before = it->second->view.lock();
                auto* a = Follow(current_, *it->second);
                auto* b = Follow(*parsed, node);
                if (!before || !a || !b) continue;
                Preserve(*before, *view, *a, *b);
                if (before == focus && a->name_ == b->name_ && typeid(*before) == typeid(*view))
                    restore = view;
            }
            static_cast<void>(preview_->RemoveChild(*old));
            if (restore && (!host->GetFocusedElement() || host->GetFocusedElement() == focus))
                static_cast<void>(restore->RequestFocus());
        }
        current_ = std::move(*parsed);
        nodes_ = std::move(built);
        if (!change || index_ >= nodes_.size()) index_ = 0;
        auto target = selected_.empty() ? nullptr : preview_->FindViewById(selected_);
        if (!target) target = nodes_[index_].view.lock();
        if (target) Inspect(*target);
        geometry_->SetText("点击预览，可查看实际布局尺寸");
        if (!target) selected_.clear();
        return Report("已更新预览", true);
    }
    void Copy() {
        const auto host = root_->GetElementHost();
        const bool copied = host && host->GetWindow()->SetClipboardText(
            Detail::ToUtf16(fields_.at("source")->GetText()));
        Report(copied ? "已复制布局 XML" : "无法写入剪贴板", copied);
    }

    bool checking_ = false;
    std::vector<Node> nodes_;
    std::size_t index_ = 0;
    std::weak_ptr<Element> inspected_;
    std::vector<std::function<void()>> after_layout_;
    std::shared_ptr<Label> trace_, timing_;
    std::optional<Clock::time_point> pending_;
    Clock::time_point next_poll_{}, next_sample_{};
    std::filesystem::path file_, theme_;
    std::map<std::filesystem::path, std::filesystem::file_time_type> stamps_;
    std::string disk_;
    std::optional<std::string> incoming_;
    bool conflict_reported_ = false;
    std::filesystem::path directory_;
    std::shared_ptr<ElementGroup> root_, preview_;
    std::map<std::string, std::shared_ptr<TextField>> fields_;
    std::shared_ptr<Label> path_, geometry_, status_;
    std::string selected_;
    LayoutNode current_;
};
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--schema")
        return StudioFiles::WriteSchema(argv[2]) ? 0 : 1;
    if (argc == 3 && std::string_view(argv[1]) == "--new")
        return StudioFiles::NewApp(argv[2]) ? 0 : 1;
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::puts("ui_studio [layout.xml] [--theme theme.xml] [--cpu] [--check|--smoke|--snapshot file.png]\n"
                  "ui_studio --schema layout.xsd | --new directory");
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--check-watch")
        return Studio{}.CheckWatch(argv[2]) ? 0 : 1;
    BackendKind backend = BackendKind::AUTOMATIC;
    bool check = false, smoke = false;
    auto mode = UI::GPU;
    std::filesystem::path file, snapshot, theme;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--cpu") mode = UI::CPU;
        else if (arg == "--x11") backend = BackendKind::X11;
        else if (arg == "--wayland") backend = BackendKind::WAYLAND;
        else if (arg == "--theme" && i + 1 < argc) theme = argv[++i];
        else if (arg == "--snapshot" && i + 1 < argc) snapshot = argv[++i];
        else if (arg == "--check") check = true;
        else if (arg == "--smoke") smoke = true;
        else if (arg.starts_with("--") || !file.empty()) return 2;
        else file = argv[i];
    }
    std::string xml = example;
    if (!file.empty()) {
        std::ifstream stream(file, std::ios::binary);
        if (!stream) return 2;
        xml.assign(std::istreambuf_iterator<char>(stream), {});
    }
    Studio studio;
    if (!studio.Start(xml, file, theme)) return 1;
    if (!snapshot.empty()) {
        return Sample::WriteProof(*studio.Root(), 1060, 760, 1, snapshot, {}, {}, 0);
    }
    if (check) {
        if (!studio.Check(file.empty())) return 1;
        std::puts("PASS studio preview and error recovery");
        return 0;
    }
    auto app = Application::Create(backend);
    if (!app) return 1;
    const auto host = ElementHost::OpenWindow(*app,
        {.title_ = "UI Studio", .width_ = 1060, .height_ = 760, .min_width_ = 960,
         .min_height_ = 700, .render_mode_ = mode}, studio.Root());
    if (!host) return 1;
    host->SetShortcutHandler([&](const KeyEvent& key) { return studio.Shortcut(key); });
    host->SetDrawTimingEnabled(true);
    host->GetWindow()->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        studio.Submitted(frame, host->GetLastDrawTiming());
    });
    const auto watch = app->StartTimer(std::chrono::milliseconds(100), true, [&] { studio.Tick(); });
    if (!watch) return 1;
    bool passed = true;
    if (smoke) {
        for (int i = 0; i < 30; ++i) {
            if (!app->Pump(std::chrono::milliseconds(15))) return 1;
        }
        passed = !file.empty() || studio.CheckFocus();
        host->GetWindow()->Close();
        if (!passed) std::fprintf(stderr, "Studio focus recovery failed\n");
    } else app->Run();
    app->CancelTimer(watch);
    host->SetShortcutHandler({});
    host->GetWindow()->SetFrameSubmissionCallback({});
    return passed ? 0 : 1;
}
