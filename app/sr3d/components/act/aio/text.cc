/**
 * @file text.cc
 * @brief Generate type on a serial worker. Keep the last valid surface until the next is ready.
 */
#include "c.h"
#include "app/sr3d/event/frame-view.h"
#include "../font/c.h"
#include "../../module/text-properties/v.h"
#include "common/thread/post-task-and-reply.h"
#include "components/system-fonts/system-fonts.h"
#include "components/ui/view/controller/basic/text-field.h"

namespace XOS::Sr3d::Detail {
namespace {
using Version = std::shared_ptr<const MeshVersion>;

std::string FaceKey(int index) {
    if (index < 0) {
        return {};
    }
    auto catalog = SystemFonts::List();
    if (size_t(index) >= catalog.size()) {
        return {};
    }
    const auto& face = catalog[index];
    return face.postscript_name_.empty() ? face.full_name_ : face.postscript_name_;
}

void Feedback(UI::ElementGroup& panel, Key warning, bool busy) {
    auto label = panel.FindViewById("type-warning");
    if (!warning.empty()) {
        label->SetTextContent(Translate(warning));
    }
    label->SetVisible(!warning.empty());
    panel.FindViewById("type-status")->SetTextContent(busy ? Translate("@textBuilding") : "");
    panel.FindViewById("type-convert")->SetEnabled(!busy && warning.empty());
}
}

void AioController::TextAction(Command command, int value) {
    const auto& state = model_.Get();
    if (!state.ObjectReady() || adding_text_) {
        return;
    }
    if (command == Command::ADD_TEXT) {
        TextSpec text;
        text.face_   = FaceKey(font_index_);
        adding_text_ = true;
        if (auto button = view_->FindViewById("add-text")) {
            button->SetEnabled(false);
        }
        GenerateText(std::move(text), {});
        return;
    }
    if (!state.CanEdit()) {
        return;
    }
    const auto current = state.objects_[state.active_].version_;
    if (!current || !current->text_) {
        return;
    }
    auto panel = std::dynamic_pointer_cast<UI::ElementGroup>(view_->FindViewById("type-panel"));
    if (!panel) {
        return;
    }
    if (text_panel_.lock() != panel) {
        text_panel_ = panel;
        text_draft_ = *current->text_;
    }
    if (command == Command::TEXT_PICK) {
        auto options        = options_;
        options.owner_      = host_->GetWindow();
        auto       selected = SystemFonts::Find(text_draft_.face_);
        const int  index    = selected ? int(selected - SystemFonts::List().data()) : -1;
        const auto anchor = options.owner_->GetAccessibilityNode(*panel->FindViewById("type-pick"));
        const auto input =
            std::static_pointer_cast<UI::TextField>(panel->FindViewById("type-content"));
        OpenFontPicker(
            *app_,
            options,
            [send = view_->Publisher(), weak = text_panel_](Command cmd, int face) {
                if (cmd == Command::FONT_SELECTED && !weak.expired()) {
                    send(Command::TEXT_FACE, face);
                }
            },
            index,
            input->GetText(),
            anchor ? anchor->bounds_ : SkRect::MakeEmpty(),
            events_.lock());
        return;
    }
    if (command == Command::TEXT_PROFILE) {
        if (value < 0 || value > 3) {
            return;
        }
        text_draft_.extrude_ = value != 0;
        if (value) {
            text_draft_.rim_ = value - 1;
        }
    }
    if (command == Command::TEXT_FACE) {
        text_draft_.face_ = FaceKey(value);
        font_index_       = value;
    }
    text_delay_.Cancel();
    text_request_.reset();
    if (command != Command::TEXT_EDIT) {
        ShowTextProfile(*panel, text_draft_);
    }
    auto spec = text_draft_;
    if (!ReadTextPanel(*panel, spec)) {
        after_text_.reset();
        Feedback(*panel, "@textInvalid", false);
        return;
    }
    text_draft_ = spec;
    if (spec == *current->text_) {
        Feedback(*panel, {}, false);
        if (auto next = std::exchange(after_text_, {})) {
            Handle(*next);
        }
        return;
    }
    Feedback(*panel, {}, true);
    if (command != Command::TEXT_EDIT) {
        GenerateText(std::move(spec), current);
        return;
    }
    text_request_  = std::make_shared<int>(0);
    const auto due = Common::Deadline::Clock::now() + std::chrono::milliseconds(160);
    text_delay_    = app_->GetTaskRunner().TryPostCancelableAt(
        Common::TaskQueue::Task([this, current, spec] { GenerateText(spec, current); }), due);
    if (!text_delay_) {
        GenerateText(std::move(spec), current);
    }
}

void AioController::GenerateText(TextSpec spec, Version previous) {
    text_delay_.Cancel();
    if (!text_worker_) {
        text_worker_ = std::make_unique<Common::TaskRunner>(1, 8);
    }
    if (!text_request_) {
        text_request_ = std::make_shared<int>(0);
    }
    const auto weak = std::weak_ptr<int>(text_request_);
    auto       job  = Common::PostTaskAndReplyWithResult<Version, Version>(
        *text_worker_,
        app_->GetTaskRunner(),
        Common::OnceCallback<Version()>([weak, adding = !previous, spec = std::move(spec)] {
            if (weak.expired()) {
                return Version{};
            }
            auto result = MakeTextMesh(spec);
            if (!result && adding && !spec.face_.empty() && !weak.expired()) {
                return MakeTextMesh({});
            }
            return result;
        }),
        Common::OnceCallback<void(Version)>([this, weak, previous](Version result) {
            if (weak.lock()) {
                AcceptText(previous, std::move(result));
            }
        }));
    if (!job) {
        AcceptText(previous, {});
    }
}

void AioController::AcceptText(const Version& previous, Version result) {
    text_request_.reset();
    auto       next   = std::exchange(after_text_, {});
    auto       before = model_.Get();
    auto       bus    = events_.lock();
    const bool add    = !previous;
    if (add) {
        adding_text_ = false;
        if (auto button = view_->FindViewById("add-text")) {
            button->SetEnabled(before.ObjectReady());
        }
    }
    if (!bus || !before.ObjectReady()) {
        return;
    }
    auto       state  = before;
    const auto panel  = text_panel_.lock();
    bool       live   = false;
    int        target = state.active_;
    if (!add) {
        auto found = std::ranges::find(state.objects_, previous, &SceneObject::version_);
        if (found == state.objects_.end() || (*found).locked_) {
            return;
        }
        target = int(std::distance(state.objects_.begin(), found));
        live   = panel && panel == view_->FindViewById("type-panel") && state.CanEdit() &&
               target == state.active_;
        if (live) {
            Feedback(*panel, result ? Key{} : "@textMissing", false);
        }
    }
    if (!result) {
        if (!live) {
            state.file_status_ = "@textMissing";
            model_.Restore(std::move(state));
            view_->Update(model_.Get());
        }
        return;
    }
    std::optional<ModelImport> insertion;
    if (add) {
        auto& mesh      = insertion.emplace();
        mesh.geometry_  = result->display_;
        mesh.extents_   = result->size_;
        mesh.name_      = result->text_->content_;
        mesh.vertices_  = result->cage_->points_.size();
        mesh.triangles_ = result->cage_->corners_.size() / 3;
        if (!bus->Publish(PrimitiveAdded{mesh})) {
            return;
        }
        state.solo_objects_.clear();
        state.scene_extra_.clear();
        state.active_light_ = -1;
        target = state.active_ = int(state.objects_.size());
        state.objects_.emplace_back();
        state.scene_.Insert(SceneKind::OBJECT, target);
        state.selected_objects_ = {target};
        state.menu_             = Menu::NONE;
        state.expanded_         = true;
        state.filter_           = 0;
        state.tool_             = ViewportTool::SELECT;
        state.repaired_         = false;
    }
    auto& row = state.objects_[target];
    if (add || row.name_ == previous->text_->content_) {
        row.name_ = result->text_->content_;
    }
    state.vertices_ -= row.vertices_;
    state.triangles_ -= row.triangles_;
    row.version_   = std::move(result);
    row.vertices_  = row.version_->cage_->points_.size();
    row.triangles_ = row.version_->cage_->corners_.size() / 3;
    state.vertices_ += row.vertices_;
    state.triangles_ += row.triangles_;
    model_.Restore(std::move(state));
    Remember(std::move(before), std::move(insertion));
    view_->Update(model_.Get(), live);
    if (add) {
        if (model_.Get().objects_.size() == 1) {
            bus->Publish(FrameView{false, true});
        }
        if (auto field =
                std::dynamic_pointer_cast<UI::TextField>(view_->FindViewById("type-content"))) {
            field->RequestFocus();
            field->SetSelection(0, field->GetText().size());
        }
    }
    if (next) {
        Handle(*next);
    }
}
}
