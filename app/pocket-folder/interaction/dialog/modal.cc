/**
 * @file modal.cc
 * @brief Creates real owner-modal windows and nested desktop file pickers.
 */

#include "modal.h"
#include <cmath>
#include "../shared/motion.h"
#include "../../platform/dialog.h"
#include <components/ui/view/interaction/dialog.h>
#include <components/ui/view/interaction/file-picker-window.h>

namespace XOS::PocketFolder {

namespace {
/**
 * @brief Start editing in the first field, including fields inside a picker row.
 * @param group Container in tab order.
 * @return True if the field accepted focus.
 */
bool FocusInput(Group& group) {
    for (const auto& child : group.GetChildren()) {
        if (auto* field = dynamic_cast<UI::TextField*>(child.get())) {
            return field->RequestFocus();
        }
        if (auto* box = dynamic_cast<Group*>(child.get()); box && FocusInput(*box)) {
            return true;
        }
    }
    return false;
}
}

/**
 * @brief Create an inset form body.
 * @param title Localized dialog heading.
 * @return Unattached modal content.
 */
Panel Form(const std::string& title) {
    auto form = std::make_shared<Group>();
    form->SetSize("100%", "100%");
    form->SetBackground(0xff282828);
    Style(
        *form,
        {
            {"padding-horizontal", "25"},
            {    "padding-bottom", "22"},
            {               "gap", "16"}
    });

    // Restrict dragging to the title, so a close press never begins a native move.
    auto header = Box(*form, 6, true);
    Style(
        *header,
        {
            {            "height",  "59"},
            {       "padding-top",  "18"},
            {"padding-horizontal",  "25"},
            { "margin-horizontal", "-25"}
    });
    auto caption = Line(*header, title, 19, kInk);
    Grow(*caption);
    caption->SetWindowDrag(true);
    return form;
}

/**
 * @brief Identify the object being changed with artwork and optional guidance.
 * @param form Dialog body.
 * @param artwork Bundled SVG path.
 * @param subject Visible object name.
 * @param note Optional secondary line.
 */
void Subject(
    Group&             form,
    std::string_view   artwork,
    const std::string& subject,
    const std::string& note) {
    auto       summary = Box(form, 12, true);
    auto       glyph   = Box(*summary);
    const bool compact = note.empty();
    const bool folder  = artwork.starts_with("images/");
    const int  extent  = compact ? 30 : 44;
    Style(
        *glyph,
        {
            {          "width", std::to_string(extent)},
            {         "height", std::to_string(extent)},
            {    "align-items",               "center"},
            {"justify-content",               "center"},
            {  "corner-radius",   compact ? "8" : "12"}
    });
    if (!folder) {
        glyph->SetBackgroundGradient(90, 0xff303030, 0xff242424);
        glyph->SetPhysicalBorder(1, 0xff3a3a3a);
    }
    Art(*glyph, artwork, folder ? extent : compact ? 16 : 22);
    auto words = Box(*summary, 3);
    Grow(*words);
    Line(*words, subject, compact ? 14 : 15, 0xffeeeeee);
    if (!note.empty()) {
        Paragraph(*words, note);
    }
}

/**
 * @brief Present a form with in-place validation and a native modal owner.
 * @param desktop Current desktop.
 * @param body Detached content.
 * @param title Native window title.
 * @param accept Primary action.
 * @param submit Empty string on success or localized validation failure.
 * @param danger True for irreversible actions.
 * @param width Logical width shared by measurement and native presentation.
 * @return Primary action button.
 */
Button Present(
    Desktop&           desktop,
    const Panel&       body,
    const std::string& title,
    const std::string& accept,
    Submit             submit,
    bool               danger,
    int                width) {
    auto& header = static_cast<Group&>(*body->GetChildren().front());
    auto  close  = Act(header, "", [&desktop] { desktop.modal_->Close(); }, 0xff282828, "X");
    Style(
        *close,
        {
            {                 "id", "dialog-close"},
            {"accessibility-label",  Text("close")},
            {              "width",           "30"},
            {             "height",           "30"},
            {            "padding",            "4"},
            {          "icon-size",           "16"},
            {   "hover-background",      "#393939"}
    });
    auto actions = Box(*body, 8, true);
    actions->SetAttribute("id", "dialog-actions");
    Style(
        *actions,
        {
            {"margin-top",  "8"},
            {    "height", "32"}
    });
    auto error = Paragraph(*actions, "");
    error->SetAttribute("id", "dialog-error");
    error->SetTextColor(kRisk);
    error->SetFontSize(12);
    Grow(*error);

    // Discard a failed submission's message once its input changes, including IME commits.
    auto clear = [error](UI::ViewEvent&) {
        if (!error->GetText().empty()) {
            error->SetText("");
        }
    };
    body->AddEventListener("text-changed", UI::EventPhase::CAPTURE, clear);
    body->AddEventListener("checked-changed", UI::EventPhase::CAPTURE, clear);
    if (accept != Text("done")) {
        auto cancelButton =
            Act(*actions, Text("cancel"), [&desktop] { desktop.modal_->Close(); }, kControl, "X");
        cancelButton->SetAttribute("min-width", "80");
    }
    auto cancel = [&desktop](UI::ViewEvent& event) {
        const auto* field = dynamic_cast<const UI::TextField*>(&event.GetTarget());
        if (std::get<UI::TextCommand>(event.GetValue()) == UI::TextCommand::ESCAPE &&
            (!field || !field->HasMarkedText()) && desktop.modal_ &&
            desktop.Owner() == desktop.modal_) {
            event.PreventDefault();
            desktop.modal_->Close();
        }
    };
    body->AddEventListener("key-command", UI::EventPhase::CAPTURE, cancel);
    body->AddEventListener("key-command", cancel);
    auto commit = [&desktop, error, submit = std::move(submit)] {
        if (!desktop.modal_ || desktop.modal_->IsClosed() || desktop.Owner() != desktop.modal_) {
            return;
        }
        const auto message = submit();
        if (!message.empty()) {
            error->SetText(message);
            if (desktop.Motion()) {
                Enter(*error, 0, 2, .6f);
            }
            return;
        }
        desktop.modal_->Close();
    };
    auto button =
        Act(*actions, accept, commit, danger ? 0xffb94350 : kAccent, danger ? "Danger" : "Check");
    button->SetAttribute("id", "dialog-submit");
    button->SetAttribute("min-width", "80");
    if (danger) {
        Style(
            *button,
            {
                {"hover-background", "#d04f59"},
                {   "pressed-color", "#972e39"},
                {"focus-background", "#c64953"}
        });
    }
    button->SetPhysicalBorder(1, 0x3dffffff);
    // Destructive actions and multiline editors always require an explicit button press.
    if (!danger) {
        body->AddEventListener(
            "key-command",
            UI::EventPhase::CAPTURE,
            [commit, weak = std::weak_ptr(button)](UI::ViewEvent& event) {
                if (std::get<UI::TextCommand>(event.GetValue()) != UI::TextCommand::ENTER) {
                    return;
                }
                auto* field = dynamic_cast<UI::TextField*>(&event.GetTarget());
                if (!field || field->HasMarkedText() || field->GetId() != "dialog-single-line") {
                    return;
                }
                if (auto action = weak.lock(); action && action->IsEnabled()) {
                    event.PreventDefault();
                    commit();
                }
            });
    }

    UI::WindowOptions options;
    options.title_ = title;
    options.width_ = width;
    // Measure with the final width so wrapping, locale and custom editors determine the height.
    body->Layout(SkSize::Make(options.width_, 800));
    const auto footer = actions->GetBounds();
    options.height_   = static_cast<int>(std::ceil(footer.bottom())) + 22;
    // Center AppKit windows on a logical pixel boundary on both 1x and 2x displays.
    options.height_ += (options.height_ & 1);
    options.owner_     = desktop.window_;
    options.resizable_ = false;
    Platform::ConfigureDialog(options, true);
    // Keep a solid backing under AppKit controls throughout the content entrance.
    auto frame = std::make_shared<Group>();
    frame->SetSize("100%", "100%");
    frame->SetBackground(0xff282828);
    frame->AddChild(body);
    if (desktop.Motion()) {
        Enter(*body, 0, -5, .82f);
    }
    desktop.modal_ =
        desktop.open_dialog_(desktop.app_, options, frame, [&desktop] { desktop.SyncModal(); });
    desktop.SyncModal();
    if (desktop.modal_) {
        (void)FocusInput(*body);
    } else {
        desktop.Refresh(Text("error"));
    }
    return button;
}

/**
 * @brief Confirm a sensitive storage operation in its own modal window.
 * @param desktop Current desktop.
 * @param title Localized action.
 * @param subject Affected file or workspace.
 * @param hint Explanation of consequences.
 * @param submit Operation invoked only after confirmation.
 * @param danger Highlight destructive actions.
 */
void Confirm(
    Desktop&           desktop,
    const std::string& title,
    const std::string& subject,
    const std::string& hint,
    Submit             submit,
    bool               danger) {
    auto form = Form(title);
    Subject(*form, danger ? "icons/ShieldCheck.svg" : "icons/HardDrive.svg", subject, hint);
    (void)Present(desktop, form, title, title, std::move(submit), danger);
}

/**
 * @brief Present a native child picker owned by the current form.
 * @param desktop Current desktop.
 * @param mode Open, save or select a folder.
 * @param title Localized title.
 * @param filename Suggested basename.
 * @param action Receives the accepted host path.
 * @param extension Optional file extension without a leading dot.
 */
void Pick(
    Desktop&                     desktop,
    UI::FilePickerMode           mode,
    const std::string&           title,
    const std::filesystem::path& filename,
    PathAction                   action,
    std::string_view             extension) {
    UI::FilePickerOptions options;
    options.window_.owner_ = desktop.Owner();
    options.window_.title_ = title;
    Platform::ConfigureDialog(options.window_);
    options.window_.width_  = 904;
    options.window_.height_ = 558;
    options.locale_         = Language();
    options.filename_       = filename;
    options.mode_           = mode;
    if (!extension.empty()) {
        options.extensions_.emplace_back(extension);
    }
    if (desktop.system_picker_) {
        return;
    }
    auto complete = [&desktop,
                     owner  = std::weak_ptr(options.window_.owner_),
                     action = std::move(action)](UI::FilePickerWindow::Result result) {
        auto window = owner.lock();
        if (!window || window->IsClosed()) {
            return;
        }
        desktop.system_picker_ = false;
        desktop.SyncModal();
        if (result && !result->empty()) {
            action(result->front());
        }
    };
#ifdef __APPLE__
    if (!desktop.open_picker_) {
        desktop.system_picker_ = true;
        if (!Platform::ShowSystemPicker(options, std::move(complete))) {
            desktop.system_picker_ = false;
            desktop.Refresh(Text("error"));
        }
        return;
    }
#endif
    if (!desktop.open_picker_) {
        desktop.open_picker_ = UI::FilePickerWindow::Open;
    }
    desktop.picker_ = desktop.open_picker_(desktop.app_, std::move(options), std::move(complete));
    desktop.SyncModal();
    if (!desktop.picker_) {
        desktop.Refresh(Text("error"));
    }
}

/**
 * @brief Return form validation feedback and schedule the parent only on success.
 * @param desktop Current desktop.
 * @param status Storage result.
 * @return Inline error or an empty success value.
 */
std::string Complete(Desktop& desktop, Status status) {
    if (status != Status::SUCCESS) {
        return Explain(status);
    }
    desktop.Refresh(Text("done"));
    return {};
}

}  // namespace XOS::PocketFolder
