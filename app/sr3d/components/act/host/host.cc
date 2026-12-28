/**
 * @file host.cc
 * @brief Manage native dialog lifetime separately from window-specific logic.
 */

#include "app/sr3d/event/appearance.h"
#include "host.h"
#include "output-name.h"
#include "components/ui/view/x/file-picker-window.h"
#include "../../module/layout/v.h"
#include "components/ui/view/controller/basic/text-field.h"
#include "components/ui/view/controller/container/scroll-view.h"
#include "components/ui/backend/key-event.h"
#include <iostream>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Carry draft input through a visual update without submitting a form.
 * @param previous Mounted subtree, including input that has not reached the model.
 * @param next Newly declared root.
 */
void RestoreFields(const UI::ElementGroup& previous, UI::ElementGroup& next) {
    for (const auto& child : previous.GetChildren()) {
        const auto* field = dynamic_cast<const UI::TextField*>(child.get());
        if (field && !child->GetId().empty()) {
            if (const auto target = std::dynamic_pointer_cast<UI::TextField>(
                    next.FindViewById(child->GetId()))) {
                static_cast<void>(target->SetText(field->GetText()));
                target->SetSelection(field->GetSelectionAnchor(), field->GetSelectionCaret());
            }
        } else if (const auto* group = dynamic_cast<const UI::ElementGroup*>(child.get())) {
            RestoreFields(*group, next);
        }
    }
}

}

/**
 * @brief Repaint open dialogs on native appearance changes, preserving edits and focus.
 * @param owner Optional parent document event channel.
 */
void Host::ObserveAppearance(const std::shared_ptr<WindowEvents>& owner) {
    if (!owner) {
        return;
    }
    appearance_ = owner->Subscribe<AppearanceChanged>([weak = weak_from_this()](const auto&) {
        const auto self = weak.lock();
        const auto host = self ? self->host_.lock() : nullptr;
        if (!host) {
            return;
        }
        const auto previous = std::dynamic_pointer_cast<UI::ElementGroup>(host->GetRoot());
        const auto next = std::dynamic_pointer_cast<UI::ElementGroup>(self->Create(false));
        if (!previous || !next) {
            return;
        }

        /*
         * Restore input before rebinding live controls to avoid duplicate change events.
         */
        const auto focus  = host->GetFocusedElement();
        const auto scroll = host->Find<UI::ScrollView>("form-body");
        RestoreFields(*previous, *next);
        host->SetRoot(next);
        self->Attached();
        if (scroll) {
            if (const auto body = host->Find<UI::ScrollView>("form-body")) {
                body->ScrollTo(scroll->GetScrollOffset());
            }
        }
        if (focus && !focus->GetId().empty()) {
            if (const auto action = host->Find(focus->GetId())) {
                action->RequestFocus();
            }
        }
    });
}

/**
 * @brief Attach a detached view to a platform modal owned by the caller.
 * @param app Running application.
 * @param options Owner, size and GPU backend.
 * @param route Continuation for opening another window after dismissal.
 */
std::shared_ptr<UI::ElementHost> Host::Open(UI::Application& app, const UI::WindowOptions& options, const Dispatch& route) {
    app_     = &app;
    options_ = options;
    /*
     * Keep the controller alive only while its native owner is valid.
     */
    /*
     * Weak capture avoids a cycle through the host and button event bindings.
     */
    events_   = std::make_shared<WindowEvents>(app.GetTaskRunner());
    commands_ = ListenActions(*events_, [weak = weak_from_this()](Command command, int value) {
        if (auto self = weak.lock()) {
            if (command == Command::CANCEL) {
                self->Close();
            } else {
                self->Handle(command, value);
            }
        }
    });
    auto root = Create(true);
    if (!root) {
        return {};
    }
    auto host = UI::ElementHost::OpenWindow(
        app, options_, std::move(root), [self = shared_from_this(), route]() {
            if (self->next_ != Command::DISMISS) {
                route(self->next_, self->result_);
            }
        });
    if (!host) {
        std::cerr << "Could not attach Sr3D dialog " << options.title_ << '\n';
        return {};
    }
    host_ = host;
    host->SetShortcutHandler([weak = weak_from_this()](const UI::KeyEvent& event) {
        if (event.pressed_ && (event.symbol_ == 27 || event.symbol_ == 0xff1b)) {
            if (auto self = weak.lock()) {
                self->Close();
            }
            return true;
        }
        return false;
    });
    Attached();
    return host;
}

/**
 * @brief Validate widgets and bind them to a weak controller.
 * @param entering Whether to animate first presentation.
 * @return Detached root or null on validation failure.
 */
std::shared_ptr<UI::Element> Host::Create(bool entering) {
    auto        node = Describe(ActionPublisher(events_));
    std::string error;
    auto        view = UI::BuildLayout(
        Fade(std::move(node), entering && !options_.owner_->GetAppearance().reduced_motion_),
        {},
        error);
    if (!view) {
        std::cerr << error << '\n';
    }
    return view;
}

/**
 * @brief Install updated content only if the previous native host still exists.
 */
void Host::Refresh() {
    if (auto host = host_.lock()) {
        if (auto view = Create(false)) {
            host->SetRoot(std::move(view));
        }
    }
}

void Host::FocusInput(Key id) const {
    if (const auto host = host_.lock()) {
        if (const auto field = host->Find<UI::TextField>(id);
            field && field->IsEnabled() && field->RequestFocus()) {
            field->SetSelection(0, field->GetText().size());
        }
    }
}

/**
 * @brief Forward navigation after the native controller is released.
 * @param command Next destination or dismissal.
 */
void Host::Close(Command command, int value) {
    next_   = command;
    result_ = value;
    if (auto host = host_.lock()) {
        host->GetWindow()->Close();
    }
}

/**
 * @brief Copy editable content before replacing this tree.
 * @param id Input identifier.
 * @return Text or empty when absent.
 */
std::string Host::Read(Key id) const {
    if (auto host = host_.lock()) {
        if (auto input = host->Find<UI::TextField>(id)) {
            return input->GetText();
        }
    }
    return {};
}

/**
 * @brief Validate the leaf name and save without replacing an existing file.
 * @param filename UTF-8 name from the current form.
 * @param extension Supported file suffix.
 * @param status Storage on the owning controller model.
 */
void Host::SaveSample(
    const std::string& filename,
    const std::string& extension,
    std::string&       status) {
    const auto source = FindAssets() / "samples" / ("cloud." + extension);
    SaveOutput(filename, extension, status, [source](const auto& path) {
        std::error_code ec;
        return std::filesystem::copy_file(source, path, std::filesystem::copy_options::none, ec);
    });
}

/** @brief Run the selected codec off the application thread. */
void Host::SaveOutput(
    const std::string& filename,
    const std::string& extension,
    std::string&       status,
    Writer             writer) {
    const auto host = host_.lock();
    if (!host) {
        return;
    }
    const std::filesystem::path name(std::u8string(filename.begin(), filename.end()));
    if (name.empty() || name.has_parent_path() || name == "." || name == "..") {
        status = "@badName";
        Refresh();
        FocusInput("filename");
        return;
    }

    UI::FilePickerOptions options;
    options.window_.owner_     = host->GetWindow();
    options.window_.win32_gpu_ = options_.win32_gpu_;
    options.window_.title_     = Translate("@export");
    options.mode_              = UI::FilePickerMode::SAVE_FILE;
    options.extensions_        = {extension};
    options.filename_          = OutputName(name, extension);
    auto picker = UI::FilePickerWindow::Open(
        *app_,
        std::move(options),
        [self = shared_from_this(), writer = std::move(writer), &status](
            UI::FilePickerWindow::Result paths) {
            if (!paths || paths->empty()) {
                return;
            }
            // The picker checked the suffix and requested overwrite approval for this exact path.
            const auto path = paths->front();
            status = "@savingFile";
            self->Refresh();
            self->writer_ = std::jthread([weak   = self->weak_from_this(),
                                          runner = self->app_->GetTaskRunner(),
                                          writer = std::move(writer),
                                          path,
                                          &status](std::stop_token stop) mutable {
                bool ok = false;
                try {
                    ok = writer(path);
                } catch (...) {
                }
                while (!stop.stop_requested() && !weak.expired()) {
                    if (runner.TryPost(Common::TaskQueue::Task([weak, ok, &status] {
                            if (auto self = weak.lock()) {
                                status = ok ? "@fileSaved" : "@saveFailed";
                                self->Refresh();
                            }
                        }))) {
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                }
            });
        });
    if (!picker) {
        status = "@saveFailed";
        Refresh();
    }
}

}
