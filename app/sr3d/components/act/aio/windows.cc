/**
 * @file windows.cc
 * @brief Mount just the visible project under each native host. Background jobs stay with the page.
 */
#include "app/sr3d/event/appearance.h"
#include "app/sr3d/ai/presentation.h"
#include "windows.h"
#include "app/sr3d/platform/theme.h"
#include "../../module/tool-hint/v.h"
#include "../../module/surface/navigation.h"
#include "../../module/mode-label/v.h"
#include "app/sr3d/event/action.h"
#include "components/ui/backend/key-event.h"
#include <algorithm>
#include <iostream>

namespace XOS::Sr3d::Detail {

int AioWindows::Frame::Index(TabId id) const {
    const auto found = std::ranges::find(pages_, id, &AioController::id_);
    return found == pages_.end() ? -1 : int(found - pages_.begin());
}

AioWindows::Frame* AioWindows::Locate(TabId id) {
    for (auto& frame : frames_) {
        if (frame->Index(id) >= 0) {
            return frame.get();
        }
    }
    return nullptr;
}

bool AioWindows::Run(UI::Application& app, const UI::WindowOptions& options) {
    app_      = &app;
    options_  = options;
    /*
     * The first native callback resolves system mode before creating the first document.
     */
    ApplyPalette(ReadTheme(ThemePath()), true);
    auto main = CreateFrame();
    if (!main) {
        return false;
    }
    Create(*main, true);
    // Validate the initial GPU backend before drawing further documents.
    main->Window()->SetFrameSubmissionCallback(
        [this, weak = std::weak_ptr<Frame>(main), attempts = 0](
            const UI::FrameSubmission& frame) mutable {
            auto owner = weak.lock();
            if (!owner || !owner->current_) {
                return;
            }
            std::string error;
            if (frame.render_mode_ == UI::RenderMode::GPU &&
                owner->current_->view_->CheckFrame(error)) {
                owner->Window()->SetFrameSubmissionCallback({});
            } else if (++attempts < 4) {
                owner->root_->Invalidate();
            } else {
                std::cerr << error << '\n';
                failed_ = true;
                app_->Quit();
            }
        });
    main.reset();
    app.Run();
    auto frames = std::move(frames_);
    for (auto& frame : frames) {
        frame->Window()->Close();
    }
    return !failed_;
}

/**
 * @brief Change all visible workspaces on the UI thread, including detached tabs.
 * @param mode Preference to resolve.
 * @param systemDark Native desktop appearance.
 * @param sender Source document, which recomposes once when closing its menu.
 */
void AioWindows::SetTheme(ThemeMode mode, bool systemDark, TabId sender) {
    const bool previous = CurrentPalette().light_;
    if (!ApplyPalette(mode, systemDark)) {
        return;
    }
    if (sender && !SaveTheme(ThemePath(), mode)) {
        std::cerr << "Could not save the Sr3D appearance preference.\n";
    }
    const bool recolor = previous != CurrentPalette().light_;

    /*
     * Dormant pages resolve the latest palette on reattachment. A window's tab
     * strip and the attached page always repaint in the same native frame.
     */
    for (const auto& frame : frames_) {
        frame->root_->SetBackground(CurrentPalette().frame_);
        if (recolor && frame->current_ && frame->current_->id_ != sender) {
            frame->current_->view_->RefreshAppearance();
        }
        if (recolor && frame->current_) {
            if (const auto events = frame->current_->events_.lock()) {
                events->Publish(AppearanceChanged{});
            }
        }
        Present(*frame, true);
        frame->root_->Invalidate();
    }
}

AioWindows::Owner AioWindows::CreateFrame(bool floating, UI::WindowMetrics source) {
    auto                       frame = std::make_shared<Frame>();
    const std::weak_ptr<Frame> weak  = frame;
    frame->root_->SetSize("100%", "100%");
    frame->root_->SetBackground(CurrentPalette().frame_);
    auto options                     = options_;
    options.show_without_activation_ = floating;
    if (source.IsDrawable()) {
        options.width_  = int(source.GetLogicalWidth());
        options.height_ = int(source.GetLogicalHeight());
    }
    frame->host_ = UI::ElementHost::OpenWindow(*app_, options, frame->root_, [weak, this] {
        if (auto owner = weak.lock()) {
            if (owner->current_) {
                static_cast<void>(owner->root_->RemoveChild(*owner->current_->view_));
                owner->current_ = nullptr;
            }
            std::erase(frames_, owner);
        }
    });
    if (!frame->host_) {
        return {};
    }
    const auto window = frame->Window();
    window->SetAppearanceCallback([this, weak](UI::WindowAppearance appearance) {
        if (weak.lock() && CurrentPalette().mode_ == ThemeMode::SYSTEM) {
            SetTheme(ThemeMode::SYSTEM, appearance.dark_);
        }
    });
    frame->root_->SetBackground(CurrentPalette().frame_);
    auto       events = std::make_shared<WindowEvents>(app_->GetTaskRunner());
    frame->events_    = events;
    frame->tabs_      = std::make_shared<TabsView>(window, events);
    frame->root_->AddChild(frame->tabs_);
    frame->requests_ = events->Subscribe<TabIntent>([weak, this](const TabIntent& action) {
        if (auto owner = weak.lock()) {
            Handle(*owner, action);
        }
    });
    frame->drag_     = events->Subscribe<TabDrag>([weak, this](const TabDrag& drag) {
        if (auto owner = weak.lock()) {
            Drag(*owner, drag, false);
        }
    });
    frame->surface_ = events->Subscribe<SurfaceDrop>([weak, this](const SurfaceDrop& event) {
        if (auto owner = weak.lock()) {
            ReceiveDrop(*owner, event);
        }
    });
    frame->actions_  = ListenActions(*events, [weak](Command command, int value) {
        if (auto owner = weak.lock(); owner && owner->current_) {
            owner->current_->view_->Publisher()(command, value);
        }
    });
    window->SetCloseHandler([this, weak] {
        const auto owner = weak.lock();
        if (!owner) {
            return true;
        }
        RequestClose(*owner);
        return !owner->closing_;
    });
    window->SetPointerHandler(
        [weak, hint = ToolHint(frame->host_)](
            UI::Window::PointerPhase phase, const UI::PointerEvent& event) mutable {
            if (auto owner = weak.lock(); owner && owner->current_) {
                owner->tabs_->Hover(phase, event);
                hint.Pointer(phase, event);
                owner->current_->view_->ViewWheel().Pointer(phase, event);
                owner->current_->view_->Adjust().Pointer(phase, event);
            }
        });
    frame->host_->SetShortcutCancelHandler([weak] {
        if (auto owner = weak.lock(); owner && owner->current_) {
            owner->current_->CancelShortcut();
        }
    });
    frame->host_->SetShortcutHandler([weak](const UI::KeyEvent& key) {
        const auto owner = weak.lock();
        if (!owner || !owner->current_) {
            return false;
        }
        const bool cadNumber = owner->current_->model_.Get().SurfaceEditing() &&
                               SurfaceNumberChord(key);
        if (owner->tabs_->Shortcut(key, cadNumber)) {
            return true;
        }
        return owner->current_->Shortcut(key);
    });
    frames_.push_back(frame);
    return frame;
}

void AioWindows::Create(Frame& frame, bool sample) {
    auto       page = std::make_unique<AioController>();
    const auto id = page->id_ = ++next_;
    page->blank_number_       = sample ? 0 : ++untitled_;
    page->Initialize(*app_, options_, frame.host_, sample);
    auto bus = page->events_.lock();
    page->subscriptions_.push_back(
        bus->Subscribe<ViewportPreview>([document = page.get()](const ViewportPreview& preview) {
            if (preview.primary_) {
                document->tab_preview_ = preview;
            }
        }));
    page->subscriptions_.push_back(bus->Subscribe<DocumentChanged>([this, id](const auto&) {
        if (auto* host = Locate(id)) {
            Present(*host);
        }
    }));
    page->subscriptions_.push_back(
        bus->Subscribe<CloseSavedTab>([this, id](const CloseSavedTab& event) {
            if (auto* frame = Locate(id)) {
                const int index = frame->Index(id);
                if (!frame->pages_[index]->model_.Get().project_dirty_) {
                    frame->closing_ = event.window_;
                    Remove(*frame, index);
                }
            }
        }));
    page->subscriptions_.push_back(bus->Subscribe<ThemeRequest>([this, id](ThemeRequest request) {
        if (auto* owner = Locate(id)) {
            SetTheme(request.mode_, owner->Window()->GetAppearance().dark_, id);
        }
    }));
    page->subscriptions_.push_back(bus->Subscribe<LocaleChanged>([this, id](const auto&) {
        for (auto& owner : frames_) {
            for (auto& tab : owner->pages_) {
                if (tab->id_ != id) {
                    tab->view_->Update(tab->model_.Get());
                }
            }
            Present(*owner, true);
        }
    }));
    page->subscriptions_.push_back(bus->Subscribe<OpenInTab>([this, id](const OpenInTab& file) {
        if (auto* owner = Locate(id)) {
            for (auto& other : frames_) {
                for (const auto& tab : other->pages_) {
                    if (tab->project_path_ == file.path_) {
                        Activate(*other, tab.get());
                        static_cast<void>(other->Window()->BringToTop());
                        return;
                    }
                }
            }
            Create(*owner);
            owner->current_->ProjectFile(file.command_, file.path_);
        }
    }));
    frame.pages_.push_back(std::move(page));
    Activate(frame, frame.pages_.back().get());
}

void AioWindows::Present(Frame& frame, bool force) {
    TabList list;
    for (const auto& page : frame.pages_) {
        const auto& state = page->model_.Get();
        const auto name = page->DocumentTitle();
        const bool automatic =
            page->alias_.empty() && state.project_name_.empty() && state.filename_.empty();
        list.items_.push_back(
            {page->id_,
             name,
             state.project_dirty_,
             automatic ? page->blank_number_ : 0,
             ModeTitle(state.mode_),
             ModeIcon(state.mode_),
             state.triangles_,
             page->tab_preview_});
        if (page.get() == frame.current_) {
            list.active_ = page->id_;
            list.assistant_ = page->view_->AssistantOpen();
            frame.Window()->SetTitle(name + " — Sr3D");
        }
    }
    frame.tabs_->Present(std::move(list), force);
}

void AioWindows::Activate(Frame& frame, AioController* page) {
    if (frame.current_ != page) {
        if (auto* old = frame.current_) {
            old->CancelShortcut();
            if (old->model_.Get().menu_ != Menu::NONE) {
                old->model_.Apply(Command::DISMISS, 0);
                old->view_->Update(old->model_.Get());
            }
            /*
             * Only switching away leaves a dormant page in this window. A closed or
             * transferred document must never export the old device's texture.
             */
            if (page) {
                if (auto events = old->events_.lock()) {
                    events->Publish(ViewportHidden{});
                }
            }
            static_cast<void>(frame.root_->RemoveChild(*old->view_));
        }
        frame.current_ = page;
        if (page) {
            if (page->host_ != frame.host_) {
                page->tab_preview_ = {};
            }
            page->host_ = frame.host_;
            page->view_->Reparent(frame.Window());
            frame.root_->InsertChild(0, page->view_);
            page->view_->RefreshAppearance();
            if (auto events = page->events_.lock()) {
                events->Publish(ViewportVisible{});
            }
            frame.root_->Invalidate();
        }
    }
    if (page) {
        Present(frame);
    }
}

void AioWindows::RequestClose(Frame& frame) {
    for (const auto& page : frame.pages_) {
        const auto& state = page->model_.Get();
        if (state.project_dirty_ || state.project_busy_ || state.mesh_busy_ || state.importing_) {
            frame.closing_ = true;
            Activate(frame, page.get());
            frame.tabs_->Confirm(page->id_);
            return;
        }
    }
    frame.closing_ = false;
}

void AioWindows::Remove(Frame& frame, int index) {
    const bool current = frame.current_ == frame.pages_[index].get();
    if (current) {
        Activate(frame, nullptr);
    }
    frame.pages_.erase(frame.pages_.begin() + index);
    if (frame.pages_.empty()) {
        frame.Window()->Close();
        return;
    }
    if (current) {
        Activate(frame, frame.pages_[std::min(index, int(frame.pages_.size()) - 1)].get());
    } else {
        Present(frame);
    }
    if (frame.closing_) {
        static_cast<void>(frame.Window()->RequestClose());
    }
}

void AioWindows::Handle(Frame& frame, const TabIntent& action) {
    using Kind      = TabIntent::Kind;
    const auto kind = action.kind_;
    if (frame.tabs_->Confirming() && kind != Kind::CANCEL && kind != Kind::DISCARD &&
        kind != Kind::SAVE) {
        return;
    }
    frame.tabs_->Dismiss();
    if (kind == Kind::CANCEL) {
        frame.closing_ = false;
        return;
    }
    if (kind == Kind::NEW) {
        Create(frame);
        return;
    }
    if (kind == Kind::LIST) {
        frame.tabs_->ShowList(frames_.size() > 1);
        return;
    }
    if (kind == Kind::DROP) {
        Drag(frame, {action.id_, action.point_, action.grip_}, true);
        return;
    }
    const int index = frame.Index(action.id_);
    if (index < 0) {
        return;
    }
    auto* page = frame.pages_[index].get();
    switch (kind) {
    case Kind::ASSISTANT:
        if (page == frame.current_) {
            if (auto events = page->events_.lock()) {
                events->Publish(AssistantAction::TOGGLE);
            }
        }
        break;
    case Kind::SELECT: Activate(frame, page); break;
    case Kind::RENAME:
        Activate(frame, page);
        if (action.name_.empty()) {
            frame.tabs_->Rename(action.id_);
        } else {
            page->alias_ = action.name_;
            Present(frame);
        }
        break;
    case Kind::CLOSE: {
        const auto& state = page->model_.Get();
        if (state.project_dirty_ || state.project_busy_ || state.mesh_busy_ || state.importing_) {
            Activate(frame, page);
            frame.tabs_->Confirm(action.id_);
        } else {
            Remove(frame, index);
        }
        break;
    }
    case Kind::DISCARD: Remove(frame, index); break;
    case Kind::SAVE:
        Activate(frame, page);
        page->ChooseProject(
            Command::PROJECT_SAVE,
            frame.closing_ ? AioController::AfterSave::CLOSE_WINDOW
                           : AioController::AfterSave::CLOSE_TAB);
        frame.closing_ = false;
        break;
    case Kind::TRANSFER:
        for (auto& other : frames_) {
            if (other.get() != &frame && !other->Window()->IsInputBlocked() &&
                !other->tabs_->Confirming()) {
                Transfer(frame, index, *other, int(other->pages_.size()));
                return;
            }
        }
        break;
    case Kind::DETACH:
        if (frame.pages_.size() > 1) {
            if (auto target = CreateFrame()) {
                Transfer(frame, index, *target, 0);
            }
        }
        break;
    default: break;
    }
}

}
