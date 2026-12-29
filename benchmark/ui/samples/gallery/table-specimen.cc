#include "table-specimen.h"

#include "common/strings/ascii.h"
#include "ui/intl/localization-manager.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <numeric>

namespace XOS::UI::Sample {
namespace {
bool Chinese() {
    return LocalizationManager::GetInstance().GetLocale().starts_with("zh");
}
}

namespace {
constexpr TreeNode files[] = {
    {0, 0, true},
    {1, 1, true},
    {2, 2},
    {3, 2},
    {4, 1},
    {5, 1},
    {6, 0},
    {7, 1},
    {8, 1},
    {9, 0, true},
    {10, 1},
    {11, 1},
    {12, 0}
};
}

std::shared_ptr<Bindings> MakeTreeTableBindings() {
    using Row         = std::array<std::string, 4>;
    const bool zh     = Chinese();
    const auto folder = zh ? "文件夹" : "Folder";
    auto       rows   = std::make_shared<std::vector<Row>>(std::initializer_list<Row>{
        {         zh ? "视觉设计" : "Design",     folder,      "—", "11:26"},
        {          zh ? "品牌资源" : "Brand",     folder,      "—", "11:20"},
        {       zh ? "标志.svg" : "Mark.svg",      "SVG",  "18 KB", "11:20"},
        {zh ? "色彩规范.pdf" : "Palette.pdf",      "PDF", "1.4 MB", "10:54"},
        {       zh ? "首页.fig" : "Home.fig",    "Figma", "8.6 MB", "10:36"},
        {      zh ? "封面.png" : "Cover.png",      "PNG", "2.1 MB", "09:48"},
        {    zh ? "摄影原片" : "Photography",     folder,      "—", "10:05"},
        {     zh ? "山谷.dng" : "Valley.dng",      "RAW",  "46 MB", "10:05"},
        {      zh ? "海岸.dng" : "Coast.dng",      "RAW",  "38 MB", "09:56"},
        {        zh ? "交付文件" : "Exports",     folder,      "—", "09:40"},
        {  zh ? "发布稿.pdf" : "Release.pdf",      "PDF", "4.3 MB", "09:40"},
        {    zh ? "预览.jpg" : "Preview.jpg",     "JPEG", "840 KB", "09:35"},
        {        zh ? "说明.md" : "Notes.md", "Markdown",   "2 KB", "09:12"}
    });
    const auto read   = [rows](RowId id, std::size_t col) { return rows->at(id).at(col); };
    auto       model  = std::make_shared<DataModel>(
        read, [rows, zh](std::span<const DataModel::CellEdit> edits, std::string& error) {
            for (const auto& edit : edits) {
                if (edit.id_ >= rows->size() || edit.column_ != 0 ||
                    Common::TrimAsciiWhitespace(edit.value_).empty() ||
                    edit.value_.find_first_of("\r\n/") != std::string::npos) {
                    error = zh ? "仅名称可编辑，名称不能为空或包含斜线"
                               : "Edit names only. Enter a name without slashes.";
                    return false;
                }
            }
            for (const auto& edit : edits) {
                (*rows)[edit.id_][0] = edit.value_;
            }
            return true;
        });
    model->SetNodes(files);
    auto index = std::make_shared<DataModel>(read);
    index->ResetRange(rows->size());
    auto scope = std::make_shared<Bindings>();
    scope->AddModel("project-files", model);
    scope->AddModel("project-index", index);
    return scope;
}

void AttachTreeTableDemo(ElementGroup& group, std::shared_ptr<DataModel> index) {
    const auto table  = std::dynamic_pointer_cast<TreeTableView>(group.FindViewById("sample"));
    const auto button = std::dynamic_pointer_cast<Button>(group.FindViewById("fold"));
    const auto count  = std::dynamic_pointer_cast<Label>(group.FindViewById("count"));
    const auto hint   = std::dynamic_pointer_cast<Label>(group.FindViewById("hint"));
    const bool zh     = Chinese();
    if (zh) {
        group.FindViewById("project")->SetAttribute("text", "项目文件");
        table->SetAttribute("columns", "名称|类型|大小|修改时间");
        table->SetAttribute("accessibility-label", "项目文件");
        table->SetAttribute("empty-text", "暂无文件");
    }
    const auto normal = zh ? "左右键展开或折叠目录，双击名称重命名"
                           : "Use arrow keys to navigate · Double-click a name to rename";
    hint->SetText(normal);
    auto refresh = [weak = std::weak_ptr(table), ctrl = std::weak_ptr(button), count, zh] {
        const auto view = weak.lock();
        const auto fold = ctrl.lock();
        if (!view || !fold) {
            return;
        }
        const bool expanded = view->GetVisibleCount() > 4;
        fold->SetAttribute(
            "text",
            expanded ? (zh ? "全部折叠" : "Collapse all") : (zh ? "全部展开" : "Expand all"));
        fold->SetAttribute("icon", expanded ? "up" : "down");
        count->SetText(std::to_string(view->GetVisibleCount()) + (zh ? " 项可见" : " visible"));
    };
    // Rebuild this small fixture in preorder. Sort siblings as groups, preserving each subtree.
    const auto reload = [weak = std::weak_ptr(table), index, refresh](std::optional<bool> expand) {
        auto view = weak.lock();
        if (!view || (view->IsEditing() && !view->CommitEdit())) {
            return;
        }
        const auto            model = view->GetDataModel();
        const auto            sort  = view->GetSort();
        std::vector<TreeNode> order;
        // MSVC 19.33 fails to instantiate the nested generic recursive lambda.
        const std::function<void(std::optional<RowId>)> append = [&](std::optional<RowId> parent) {
            std::vector<TreeNode> group;
            for (const auto& entry : files) {
                if (model->ParentId(entry.id_) == parent) {
                    group.push_back(*model->GetNode(entry.id_));
                }
            }
            if (sort) {
                std::stable_sort(group.begin(), group.end(), [&](const auto& a, const auto& b) {
                    if (a.expandable_ != b.expandable_) {
                        return a.expandable_;
                    }
                    const auto left  = index->TextAt(a.id_, sort->column_);
                    const auto right = index->TextAt(b.id_, sort->column_);
                    if (sort->column_ == 2) {
                        const auto kb = [](const auto& text) {
                            return std::strtod(text.c_str(), nullptr) *
                                   (text.ends_with("MB") ? 1024 : 1);
                        };
                        return sort->descending_ ? kb(left) > kb(right) : kb(left) < kb(right);
                    }
                    return sort->descending_ ? left > right : left < right;
                });
            }
            for (auto node : group) {
                if (expand && node.expandable_) {
                    node.expanded_ = *expand;
                }
                order.push_back(node);
                if (node.expandable_) {
                    append(node.id_);
                }
            }
        };
        append({});
        model->SetNodes(order);
        refresh();
    };
    button->SetOnClick([weak = std::weak_ptr(table), reload] {
        if (auto view = weak.lock()) {
            reload(view->GetVisibleCount() == 4);
        }
    });
    for (auto name : {"node-collapsed", "node-expanded"}) {
        table->AddEventListener(name, [refresh](ViewEvent&) { refresh(); });
    }
    table->AddEventListener("sort-requested", [reload](ViewEvent&) { reload({}); });
    table->AddEventListener("edit-rejected", [hint](ViewEvent& event) {
        hint->SetText(std::get<std::string>(event.GetValue()));
    });
    for (auto name : {"cell-edited", "cells-pasted"}) {
        table->AddEventListener(name, [hint, normal](ViewEvent&) { hint->SetText(normal); });
    }
    table->SelectCell({2, 0});
    table->SelectCell({2, 3}, true);
    refresh();
}

std::shared_ptr<Bindings> MakeTableBindings() {
    using Row        = std::array<std::string, 4>;
    const bool zh    = Chinese();
    auto       rows  = std::make_shared<std::vector<Row>>(std::initializer_list<Row>{
        {          zh ? "海岸初光" : "First light",  "RAW", "6048 × 4024", "10:48"},
        {       zh ? "岬角的灯塔" : "Cape lookout", "TIFF", "4608 × 3072", "10:32"},
        {      zh ? "海湾以西" : "West of the bay", "JPEG", "3840 × 2160", "10:20"},
        {         zh ? "盐沼与白鹭" : "Salt marsh",  "RAW", "6048 × 4024", "10:14"},
        {           zh ? "旧码头" : "The old pier",  "RAW", "6048 × 4024", "09:56"},
        {      zh ? "潮水留下的浮木" : "Driftwood", "TIFF", "4608 × 3072", "09:42"},
        {      zh ? "退潮后的岩池" : "Tidal pools", "JPEG", "3840 × 2160", "09:35"},
        {zh ? "入海口的黄昏" : "Dusk at the inlet", "JPEG", "3840 × 2160", "09:06"},
        {            zh ? "穿过松林" : "The pines",  "RAW", "6048 × 4024", "08:52"},
        {         zh ? "沿海公路" : "Scenic drive", "TIFF", "4608 × 3072", "08:31"},
        {        zh ? "落日航线" : "Ferry at dusk", "JPEG", "3840 × 2160", "08:12"},
        {     zh ? "远处的渔火" : "Fishing lights",  "RAW", "6048 × 4024", "08:04"}
    });
    const auto read  = [rows](RowId id, std::size_t col) { return rows->at(id).at(col); };
    auto       model = std::make_shared<DataModel>(
        read, [rows, zh](std::span<const DataModel::CellEdit> batch, std::string& error) {
            for (auto& edit : batch) {
                if (edit.id_ >= rows->size() || edit.column_ >= 4 || edit.value_.empty() ||
                    edit.value_.find_first_of("\r\n") != std::string::npos) {
                    error = zh ? "请输入非空的单行内容" : "Enter a nonempty, single-line value";
                    return false;
                }
            }
            for (auto& edit : batch) {
                (*rows)[edit.id_][edit.column_] = edit.value_;
            }
            return true;
        });
    model->ResetRange(rows->size());
    auto scope = std::make_shared<Bindings>();
    scope->AddModel("assets", model);
    auto all = std::make_shared<DataModel>(read);
    all->ResetRange(rows->size());
    scope->AddModel("all-photos", all);
    return scope;
}

void AttachTableDemo(ElementGroup& group, std::shared_ptr<DataModel> source) {
    const auto table  = std::dynamic_pointer_cast<TableView>(group.FindViewById("sample"));
    const auto filter = std::dynamic_pointer_cast<TextField>(group.FindViewById("find-file"));
    const auto status = std::dynamic_pointer_cast<Label>(group.FindViewById("table-status"));
    const auto hint   = std::dynamic_pointer_cast<Label>(group.FindViewById("table-hint"));
    const bool zh     = Chinese();
    if (zh) {
        table->SetAttribute("columns", "名称|格式|分辨率|修改时间");
        table->SetAttribute("empty-text", "没有匹配的照片");
        table->SetAttribute("accessibility-label", "海岸线照片");
        filter->SetAttribute("placeholder", "筛选照片");
        filter->SetAttribute("accessibility-label", "筛选照片");
        group.FindViewById("album")->SetAttribute("text", "海岸线");
    }
    const auto normal =
        zh ? "双击编辑，按住 Shift 扩展选区" : "Double-click to edit · Shift to extend";
    hint->SetText(normal);
    // This fixture has twelve rows. Large providers can use BeginRequest / Apply
    // with an independently indexed store instead of sorting in a UI callback.
    const auto reload =
        [weak = std::weak_ptr(table), query = std::weak_ptr(filter), source, status, zh] {
            const auto view  = weak.lock();
            const auto field = query.lock();
            if (!view || !field) {
                return;
            }
            const auto model  = view->GetDataModel();
            const auto needle = Common::ToLowerAscii(Common::TrimAsciiWhitespace(field->GetText()));
            std::vector<RowId> order;
            // Read from the backing data through an independent order so that clearing
            // the query also finds rows absent from the previous filtered result.
            for (std::size_t r = 0; r < source->Count(); ++r) {
                for (std::size_t c = 0; c < 4; ++c) {
                    if (needle.empty() || Common::ToLowerAscii(source->TextAt(r, c)).find(needle) !=
                                              std::string::npos) {
                        order.push_back(r);
                        break;
                    }
                }
            }
            if (auto sort = view->GetSort()) {
                std::stable_sort(order.begin(), order.end(), [&](RowId a, RowId b) {
                    const auto left  = source->TextAt(a, sort->column_),
                               right = source->TextAt(b, sort->column_);
                    return sort->descending_ ? left > right : left < right;
                });
            }
            model->Reset(order);
            view->ScrollTo(0, 0);
            status->SetText(std::to_string(order.size()) + (zh ? " 张照片" : " photos"));
        };
    filter->SetOnTextChanged([reload](TextField&) { reload(); });
    table->AddEventListener("sort-requested", [reload](ViewEvent&) { reload(); });
    table->AddEventListener("edit-rejected", [hint](ViewEvent& e) {
        hint->SetText(std::get<std::string>(e.GetValue()));
    });
    for (auto name : {"cell-edited", "cells-pasted"}) {
        table->AddEventListener(name, [hint, normal, reload](ViewEvent&) {
            hint->SetText(normal);
            reload();
        });
    }
    reload();
    table->SelectCell({2, 0});
    table->SelectCell({2, 3}, true);
}
}
