/**
 * @file c.cc
 * @brief Keep native focus, text editing and scrolling alive across font changes.
 */
#include "c.h"
#include "v.h"
#include "../host/modal.h"
#include "components/ui/backend/screen.h"
#include "row.h"
#include "common/thread/post-task-and-reply.h"
#include "components/ui/backend/key-event.h"
#include "components/ui/intl/localization-manager.h"
#include "components/ui/view/controller/basic/combo-box.h"
#include "components/ui/view/controller/basic/text-field.h"
#include "components/ui/view/controller/container/list-view.h"
#include <cmath>

namespace XOS::Sr3d::Detail {

std::shared_ptr<UI::ElementHost> OpenFontPicker(
    UI::Application&         app,
    const UI::WindowOptions& options,
    const Dispatch&          route,
    int                      initial,
    std::string              specimen,
    SkRect                   anchor,
    const std::shared_ptr<WindowEvents>& owner) {
    auto modal    = ModalOptions(options, app.GetBackend());
    modal.title_  = Translate("@fontPicker");
    modal.width_  = kFontWindowWidth;
    modal.height_ = kFontContentHeight;
    UseWorkspaceFrame(modal, kFontTitleHeight * .5f);
    auto picker = std::make_shared<FontController>(initial, std::move(specimen));
    picker->ObserveAppearance(owner);
    auto host   = picker->Open(app, modal, route);
    if (!host || !modal.owner_) {
        return host;
    }
    // AppKit uses points, Win32 and X11 use pixels. Wayland owns toplevel placement.
    const auto frame   = modal.owner_->GetDesktopClientBounds();
    const auto metrics = modal.owner_->GetMetrics();
    if (!frame || frame->isEmpty() || !metrics.IsDrawable()) {
        return host;
    }
    const float sx    = frame->width() / metrics.GetLogicalWidth();
    const float sy    = frame->height() / metrics.GetLogicalHeight();
    const float right = anchor.isEmpty() ? metrics.GetLogicalWidth() - 18 : anchor.right();
    const float top   = std::min(
        kTitleHeight + kPanelGap, std::max(0.f, metrics.GetLogicalHeight() - modal.height_ - 8));
    const float width = modal.width_ * sx, height = modal.height_ * sy;
    float       x = frame->left() + right * sx - width;
    float       y = frame->top() + top * sy;
    for (const auto& display : app.GetScreens()) {
        const auto work = SkRect::MakeXYWH(display.x_, display.y_, display.width_, display.height_);
        if (work.contains(x + width * .5f, y + height * .5f) && work.width() >= width &&
            work.height() >= height) {
            x = std::clamp(x, work.left(), work.right() - width);
            y = std::clamp(y, work.top(), work.bottom() - height);
            host->GetWindow()->SetDesktopPosition(int(std::round(x)), int(std::round(y)));
            break;
        }
    }
    return host;
}

Node FontController::Describe(const Dispatch& send) const {
    return BuildFontView(send, app_->GetBackend());
}

std::weak_ptr<FontController> FontController::Weak() {
    return std::static_pointer_cast<FontController>(shared_from_this());
}

void FontController::Attached() {
    /*
     * Changing the palette reuses the existing search results and in-flight family jobs.
     */
    const bool rebind = bool(list_);
    auto       host = host_.lock();
    const auto weak = Weak();
    list_           = host->Find<UI::ListView>("font-list");
    query_          = host->Find<UI::TextField>("font-search");
    sample_         = host->Find<UI::TextField>("font-sample");
    styles_         = host->Find<UI::ComboBox>("font-style");
    host->Find("font-clear")->SetVisible(false);
    host->Find("font-confirm")->SetEnabled(false);
    host->Find("font-failed")->SetVisible(false);
    styles_->SetVisible(false);
    sample_->SetVisible(false);
    list_->SetVisible(false);

    const auto window = host->GetWindow();
    if (window->GetBackdropState().transparent_) {
        host->GetRoot()->SetCornerRadius(12);
    }
    // A Wayland compositor can override the requested client decoration.
    if (app_->GetBackend() == UI::BackendKind::WAYLAND) {
        window->SetAppearanceCallback([owner = host_](UI::WindowAppearance appearance) {
            if (auto view = owner.lock()) {
                view->Find("font-title")->SetVisible(appearance.client_title_bar_required_);
            }
        });
    }

    if (!rebind && !specimen_.empty()) {
        custom_ = sample_->SetText(specimen_);
    }
    query_->SetOnTextChanged([weak](auto&) {
        if (auto self = weak.lock()) {
            self->Project();
        }
    });
    styles_->SetOnSelectionChanged([weak](auto index) {
        if (auto self = weak.lock(); self && index && !self->updating_) {
            self->Choose(self->model_.Row(), *index);
        }
    });
    sample_->SetOnTextChanged([weak](auto&) {
        if (auto self = weak.lock()) {
            self->custom_ = true;
            self->Fit();
        }
    });
    sample_->AddEventListener("blur", UI::EventPhase::TARGET, [weak](auto&) {
        if (auto self = weak.lock(); self && self->sample_->GetText().empty()) {
            self->custom_ = false;
            self->Preview();
        }
    });
    for (auto phase : {UI::EventPhase::CAPTURE, UI::EventPhase::TARGET}) {
        host->GetRoot()->AddEventListener("key-command", phase, [weak](UI::ViewEvent& event) {
            if (auto self = weak.lock()) {
                self->Keyboard(event);
            }
        });
    }
    host->SetShortcutHandler([weak](const UI::KeyEvent& event) {
        if (!event.pressed_) {
            return false;
        }
        auto self = weak.lock();
        if (!self || self->styles_->IsOpen() || self->query_->HasMarkedText() ||
            self->sample_->HasMarkedText()) {
            return false;
        }
        if (event.symbol_ == 27 || event.symbol_ == 0xff1b) {
            self->Escape();
            return true;
        }
        if ((event.super_ || event.control_) && (event.symbol_ == 'f' || event.symbol_ == 'F')) {
            self->query_->RequestFocus();
            self->query_->SetSelection(0, self->query_->GetText().size());
            return true;
        }
        return false;
    });
    if (rebind) {
        Project();
        return;
    }
    query_->RequestFocus();
    const auto locale = UI::LocalizationManager::GetInstance().GetLocale();
    auto       job    = Common::PostTaskAndReplyWithResult<FontModel, FontModel>(
        workers_,
        app_->GetTaskRunner(),
        Common::OnceCallback<FontModel()>([locale, initial = initial_] {
            FontModel result;
            result.Build(SystemFonts::List(), locale, initial);
            return result;
        }),
        Common::OnceCallback<void(FontModel)>([weak](FontModel result) {
            if (auto self = weak.lock()) {
                self->ready_ = true;
                self->model_ = std::move(result);
                self->Project();
            }
        }));
    if (!job) {
        host->Find<UI::Label>("font-empty")->SetText(Translate("@fontFailed"));
    }
}

void FontController::Project() {
    auto host = host_.lock();
    if (!host) {
        return;
    }
    const auto text = query_->GetText();
    host->Find("font-clear")->SetVisible(!text.empty());
    if (!ready_) {
        return;
    }
    model_.Search(text);
    const auto count = model_.Count();
    host->Find<UI::Label>("font-count")->SetText(std::to_string(count));
    auto empty = host->Find<UI::Label>("font-empty");
    empty->SetText(Translate("@fontNoResults"));
    empty->SetVisible(!count);
    list_->SetVisible(count != 0);
    styles_->SetVisible(count != 0);
    sample_->SetVisible(count != 0);
    host->Find("font-failed")->SetVisible(false);
    host->Find("font-confirm")->SetEnabled(false);
    if (list_->SetUniformItemCount(count)) {
        list_->RefreshItems(0, count);
    } else if (count) {
        BindList(count);
    }
    if (count) {
        Choose(model_.Row(), model_.Style(), true);
    } else {
        wanted_.clear();
    }
}

void FontController::BindList(std::size_t count) {
    const auto weak     = Weak();
    auto       activate = [weak](std::size_t row) {
        if (auto self = weak.lock(); self && row < self->model_.Count()) {
            self->list_->RequestFocus();
            if (row != self->model_.Row()) {
                self->Choose(row, self->model_.At(row).match_);
            }
        }
    };
    list_->SetAccessibleRows(
        [weak](std::size_t row) {
            auto self = weak.lock();
            return self && row < self->model_.Count() ? self->model_.At(row).name_ : std::string{};
        },
        activate);
    list_->SetItems(
        count,
        [activate] { return std::make_shared<FontRow>(activate); },
        [weak](UI::Element& view, std::size_t row) {
            auto self = weak.lock();
            if (!self || row >= self->model_.Count()) {
                return;
            }
            const auto& model  = self->model_;
            const auto* sample = self->cache_.Find(model.AtFace(row));
            static_cast<FontRow&>(view).Bind(row, model.At(row), row == model.Row(), sample);
            self->Schedule();
        });
}

void FontController::Choose(std::size_t row, std::size_t style, bool center) {
    if (row >= model_.Count()) {
        return;
    }
    const auto old = model_.Row();
    model_.Select(row, style);
    updating_ = true;
    if (old != row || center) {
        std::vector<std::string> names;
        for (auto face : model_.At(row).faces_) {
            names.push_back(face->style_.empty() ? face->full_name_ : face->style_);
        }
        styles_->SetItems(std::move(names));
    }
    styles_->SetSelectedIndex(model_.Style());
    updating_           = false;
    const double top    = row * FontRow::kHeight;
    const double height = std::max(1.f, list_->GetBounds().height());
    const double offset = list_->GetScrollOffset();
    if (center) {
        list_->ScrollTo(std::max(0., top - 3 * FontRow::kHeight));
    } else if (top < offset) {
        list_->ScrollTo(top);
    } else if (top + FontRow::kHeight > offset + height) {
        list_->ScrollTo(top + FontRow::kHeight - height);
    }
    if (old != row) {
        list_->RefreshItem(old);
    }
    list_->RefreshItem(row);
    Preview();
    Schedule();
}

void FontController::Preview() {
    auto       host = host_.lock();
    const auto face = model_.Selected();
    if (!host || !face) {
        return;
    }
    auto       item   = cache_.Find(face);
    const bool failed = item && !item->face_;
    host->Find("font-confirm")->SetEnabled(item && !failed);
    host->Find("font-failed")->SetVisible(failed);
    sample_->SetVisible(!failed);
    if (!custom_) {
        const auto& name    = model_.At(model_.Row()).name_;
        const bool  chinese = std::any_of(
            name.begin(), name.end(), [](unsigned char c) { return c >= 0xe4 && c <= 0xe9; });
        static_cast<void>(sample_->SetText(chinese ? "永和" : "Aa"));
    }
    sample_->SetSingleLineFont(item ? item->face_ : nullptr, true);
    Fit();
}

void FontController::Fit() {
    const auto* item = cache_.Find(model_.Selected());
    if (!item || !item->face_) {
        return;
    }
    auto        text = sample_->GetText();
    SkFont      font(item->face_, 100);
    const float width = font.measureText(text.data(), text.size(), SkTextEncoding::kUTF8);
    // A hidden field has zero bounds until the next layout after an empty filter.
    const float widthInView = sample_->GetBounds().width();
    const float available   = (widthInView > 48 ? widthInView : kSampleWidth) - 48;
    const float size        = std::clamp(available * 100.f / std::max(1.f, width), 9.f, 96.f);
    static_cast<void>(sample_->SetFontSize(size));
}

void FontController::Handle(Command command, int) {
    if (command == Command::FONT_CLEAR) {
        static_cast<void>(query_->SetText(""));
        query_->RequestFocus();
        Project();
    } else if (command == Command::CONFIRM) {
        auto sample = cache_.Find(model_.Selected());
        if (sample && sample->face_) {
            Close(Command::FONT_SELECTED, model_.Result());
        }
    }
}

void FontController::Escape() {
    const auto host = host_.lock();
    if (host && host->GetFocusedElement() == sample_) {
        list_->RequestFocus();
    } else if (!query_->GetText().empty()) {
        Handle(Command::FONT_CLEAR, 0);
    } else {
        Close();
    }
}

void FontController::Keyboard(UI::ViewEvent& event) {
    using KeyCommand = UI::TextCommand;
    const auto* key  = std::get_if<KeyCommand>(&event.GetValue());
    if (!key || styles_->IsOpen() || query_->HasMarkedText() || sample_->HasMarkedText()) {
        return;
    }
    auto* target = &event.GetTarget();
    if (*key == KeyCommand::ESCAPE) {
        event.PreventDefault();
        Escape();
    } else if (
        (*key == KeyCommand::ENTER || *key == KeyCommand::ACTIVATE) &&
        !dynamic_cast<UI::Button*>(target)) {
        event.PreventDefault();
        if (target == sample_.get()) {
            list_->RequestFocus();
        } else {
            Handle(Command::CONFIRM, 0);
        }
    } else if (
        (target == list_.get() || target == query_.get()) && model_.Count() &&
        (*key == KeyCommand::UP || *key == KeyCommand::DOWN)) {
        event.PreventDefault();
        auto row = model_.Row();
        if (*key == KeyCommand::UP && row) {
            --row;
        }
        if (*key == KeyCommand::DOWN && row + 1 < model_.Count()) {
            ++row;
        }
        if (row != model_.Row()) {
            Choose(row, model_.At(row).match_);
        }
    }
}

}
