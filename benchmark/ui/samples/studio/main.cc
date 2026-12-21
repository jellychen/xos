/**
 * @file main.cc
 * @brief Opt-in local inspector and XML editor. It installs no hooks in production windows.
 */
#include "ui/ui.h"
#include "../design/png-proof.h"
#include "ui/backend/unicode.h"
#include "ui/view/attr/attributes.h"
#include "ui/view/controller/basic/label.h"
#include "ui/view/controller/basic/text-field.h"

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
    bool Start(std::string_view source, std::filesystem::path directory) {
        directory_ = std::move(directory);
        auto input = [](std::string_view name, std::string_view value) {
            return UI::Input().Id(name).Height(34).Radius(6).Attr("text", value);
        };
        auto action = [](std::string_view text, auto callback) {
            return UI::Button(text).Height(36).Radius(7).Grow(1).OnClick(callback);
        };
        auto shell = UI::Row().Background("#eef2f7").Children(
            UI::Column().Width(400).Padding(20).Gap(12).Background("#ffffff").Children(
                UI::Text("界面编辑器").Height(28).FontSize(19).Color("#152335"),
                UI::Text("布局 XML").Height(18).Color("#506583"),
                UI::Input().Id("source").Grow(1).Radius(8).Attr("multiline", true)
                    .Attr("vertical-scrollbar", true).Attr("text-vertical-align", "top")
                    .Attr("line-height", "19").Attr("max-length", "8388608")
                    .Attr("text", source),
                UI::Row().Gap(8).Children(
                    action("更新预览", [this] { Apply(false); }).Primary(),
                    action("复制 XML", [this] { Copy(); })),
                UI::Text("主题色  ·  @color/accent").Height(18).Color("#506583"),
                UI::Row().Gap(8).Children(input("accent", "#315de7").Grow(1),
                    action("应用主题", [this] { Apply(false); }))
            ),
            UI::Column().Grow(1).Padding(24).Gap(12).Children(
                UI::Text("预览   /   点击组件检查属性").Height(24).Color("#435575"),
                UI::Column().Id("preview").Grow(1).Attr("min-height", "80")
                    .On("capture-pointer-down", [this](ViewEvent& event) { Inspect(event.GetTarget()); }),
                UI::Column().Background("#ffffff").Radius(12).Padding(16).Gap(9).Children(
                    UI::Text("").Id("path").Height(22).Color("#223556").Attr("text-overflow", "ellipsis"),
                    UI::Text("").Id("geometry").Height(20).Color("#516780"),
                    UI::Row().Gap(8).Children(input("property", "corner-radius").Width(148),
                        input("value", "12").Grow(1), action("应用属性", [this] { Apply(true); })),
                    UI::Text("").Id("status").Color("#34568c").Height(36).Attr("wrap", true)
                )
            )
        );
        std::string error;
        root_ = std::dynamic_pointer_cast<ElementGroup>(BuildLayout(shell, {}, error));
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
        return status_ && path_ && geometry_ && preview_ && Apply(false);
    }

    bool Check(bool sample) {
        root_->Layout({1024, 720});
        checking_ = true;
        if (sample) {
            auto title = preview_->FindViewById("title");
            if (!title) return false;
            Inspect(*title);
            if (!fields_.at("property")->SetText("font-size") ||
                !fields_.at("value")->SetText("19") || !Apply(true)) return false;
            auto changed = std::dynamic_pointer_cast<Label>(preview_->FindViewById("title"));
            if (!changed || changed->GetFontSize() != 19 || !fields_.at("value")->SetText("bad") ||
                Apply(true) || preview_->FindViewById("title") != changed) return false;
            if (!fields_.at("accent")->SetText("#e45843") || !Apply(false)) return false;
        }
        auto current = preview_->GetChildren().front();
        return fields_.at("source")->SetText("<Column>") && !Apply(false) &&
               preview_->GetChildren().front() == current;
    }
    const std::shared_ptr<ElementGroup>& Root() const { return root_; }

private:
    template<class T> std::shared_ptr<T> Find(std::string_view id) const {
        return std::dynamic_pointer_cast<T>(root_->FindViewById(id));
    }
    bool Report(std::string_view message, bool ok = false) {
        status_->SetTextColor(ok ? 0xff165c4c : 0xffab352a);
        status_->SetText(message);
        if (!ok && !checking_) std::fprintf(stderr, "%.*s\n", int(message.size()), message.data());
        return ok;
    }
    void Inspect(Element& view) {
        auto* target = &view;
        while (target && target != preview_.get() && target->GetId().empty() &&
               target->GetParent() != preview_.get()) target = target->GetParent();
        if (!target || target == preview_.get()) return;
        selected_ = target->GetId();
        std::string path;
        for (auto* p = target; p && p != preview_.get(); p = p->GetParent()) {
            const auto id = p->GetId();
            if (!id.empty()) path = "#" + std::string(id) + (path.empty() ? "" : "  /  " + path);
        }
        path_->SetText(path.empty() ? "根组件" : path);
        const auto b = target->GetBounds();
        char line[192];
        std::snprintf(line, sizeof(line), "x %.1f   y %.1f     %.1f × %.1f     透明度 %.2f     绘制版本 %llu",
                      b.x(), b.y(), b.width(), b.height(), target->GetOpacity(),
                      static_cast<unsigned long long>(target->GetPaintRevision()));
        geometry_->SetText(line);
        const auto node = selected_.empty() ? &current_ : ById(current_, selected_);
        if (node) {
            const auto found = node->attributes_.find(fields_.at("property")->GetText());
            if (found != node->attributes_.end()) {
                static_cast<void>(fields_.at("value")->SetText(found->second));
            }
        }
    }
    bool Apply(bool change) {
        std::string error;
        auto parsed = ParseLayoutXml(fields_.at("source")->GetText(), error);
        if (!parsed) return Report(error);
        const auto accent = fields_.at("accent")->GetText();
        if (!Detail::ParseColor(accent)) return Report("请输入有效的主题颜色，例如 #315de7");
        std::optional<std::string> replacement;
        if (change) {
            auto* node = selected_.empty() ? &*parsed : ById(*parsed, selected_);
            if (!node) return Report("所选节点已改变，请更新预览后重新选择");
            const auto key = fields_.at("property")->GetText();
            if (key.empty()) return Report("请先填写属性名称");
            node->Attr(key, fields_.at("value")->GetText());
            replacement = SerializeLayoutXml(*parsed, error);
            if (!replacement) return Report(error);
        }
        Theme theme;
        theme.SetResource("color/accent", accent);
        LayoutOptions options;
        options.theme_ = &theme;
        options.directory_ = directory_;
        options.on_event_ = [this](std::string_view name, ViewEvent& e) {
            Report(std::string(e.GetType()) + "  →  " + std::string(name), true);
        };
        auto next = BuildLayout(*parsed, options, error);
        if (!next) return Report(error);
        const auto old = preview_->GetChildren().empty() ? nullptr : preview_->GetChildren().front();
        if (!preview_->AddChild(next)) return Report("预览挂载失败");
        if (replacement && !fields_.at("source")->SetText(*replacement)) {
            static_cast<void>(preview_->RemoveChild(*next));
            return Report("编辑器不能保存这次变更");
        }
        if (old) static_cast<void>(preview_->RemoveChild(*old));
        current_ = std::move(*parsed);
        if (!change) selected_.clear();
        auto target = selected_.empty() ? nullptr : preview_->FindViewById(selected_);
        path_->SetText(target ? "#" + selected_ : "根组件");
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
    std::filesystem::path directory_;
    std::shared_ptr<ElementGroup> root_, preview_;
    std::map<std::string, std::shared_ptr<TextField>> fields_;
    std::shared_ptr<Label> path_, geometry_, status_;
    std::string selected_;
    LayoutNode current_;
};
}

int main(int argc, char** argv) {
    bool check = false, smoke = false;
    auto mode = UI::GPU;
    std::filesystem::path file, snapshot;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--cpu") mode = UI::CPU;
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
    if (!studio.Start(xml, file.parent_path())) return 1;
    if (!snapshot.empty()) {
        return Sample::WriteProof(*studio.Root(), 1060, 760, 1, snapshot, {}, {}, 0);
    }
    if (check) {
        if (!studio.Check(file.empty())) return 1;
        std::puts("PASS studio preview and error recovery");
        return 0;
    }
    auto app = Application::Create();
    if (!app) return 1;
    const auto host = ElementHost::OpenWindow(*app,
        {.title_ = "UI Studio", .width_ = 1060, .height_ = 760, .render_mode_ = mode}, studio.Root());
    if (!host) return 1;
    if (smoke) {
        for (int i = 0; i < 30; ++i) {
            if (!app->Pump(std::chrono::milliseconds(15))) return 1;
        }
        host->GetWindow()->Close();
        return 0;
    }
    app->Run();
}
