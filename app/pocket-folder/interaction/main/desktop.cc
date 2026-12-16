/**
 * @file desktop.cc
 * @brief Coordinates the main event loop, storage shutdown and system tray.
 */

#include "desktop.h"
#include "pages.h"
#include "sliding-pane.h"
#include "../../biz/settings/files.h"
#include "../../platform/indicator.h"
#include <algorithm>
#include "../dialog/modal-shade.h"
#include <components/ui/platform/key-event.h>
#include <limits>
#include <chrono>
#include <iomanip>
#include <sstream>

namespace XOS::PocketFolder {

using namespace std::chrono_literals;

/**
 * @brief Bind the services which outlive all callbacks.
 * @param app Event dispatcher.
 * @param runtime Desktop integration.
 * @param plugins Registered extensions.
 * @param license Verified local entitlement.
 * @param preferences Application profile.
 */
Desktop::Desktop(
    UI::Application&   app,
    Platform::Runtime& runtime,
    Plugins&           plugins,
    License&           license,
    Preferences&       preferences)
    : app_(app),
      runtime_(runtime),
      plugins_(plugins),
      license_(license),
      preferences_(preferences) {
    motion_ = preferences.Get("motion") != "off";
}

/**
 * @brief Open and attach the main window.
 * @return True if the event loop can start.
 */
bool Desktop::Start() {
    UI::WindowOptions options;
    options.title_      = Text("app");
    options.width_      = 1060;
    options.height_     = 670;
    options.min_width_  = 950;
    options.min_height_ = 612;
    /*
     * Only the main surface requests acceleration. Dialogs and pickers keep
     * their own CPU surfaces in Platform::ConfigureDialog.
     */
    options.render_mode_ = UI::RenderMode::GPU;
    Platform::Configure(options);
    window_ = app_.OpenWindow(options);
    if (!window_) {
        return false;
    }
    window_->SetCloseHandler([this] {
        if (!exiting_ && !system_picker_ && tray_ready_ && preferences_.Get("keepOpen") == "on" &&
            Owner() == window_ && Platform::HideToTray(*window_)) {
            SaveSession();
            return false;
        }
        return CanClose();
    });
    Tray();
    host_ = UI::ElementHost::Attach(window_, Build());
    if (!host_) {
        return false;
    }
    host_->SetShortcutHandler([this](const UI::KeyEvent& event) { return Shortcut(event); });
    return app_.StartTimer(200ms, true, [this] { Tick(); }) != 0;
}

/**
 * @brief Switch to a page after the current input event returns.
 * @param page Destination view.
 */
void Desktop::Go(Page page) {
    if (!disk_ && page == Page::SETTINGS && settings_tab_ != SettingsTab::ABOUT) {
        settings_tab_ = SettingsTab::GENERAL;
    }
    if (disk_ && !disk_->Online() && page != Page::SETTINGS && page != Page::PLANS) {
        page = Page::DOCTOR;
    }
    if (page != Page::FILES && disk_ && !disk_->directory_.Loading()) {
        (void)disk_->directory_.Close();
    }
    if (page == Page::HISTORY && page_ != Page::FILES && page_ != Page::HISTORY) {
        history_query_.clear();
    }
    if (page_ != page) {
        after_disconnect_ = {};
        if (page_ != Page::FILES) {
            previous_.push_back(page_);
        }
        next_.clear();
    }
    page_ = page;
    Refresh();
}

/**
 * @brief Schedule a single deferred refresh.
 * @param message Optional status line.
 */
void Desktop::Refresh(std::string message) {
    message_ = std::move(message);
    if (pending_ || !host_ || window_->IsClosed()) {
        return;
    }
    pending_ = true;
    (void)app_.StartTimer(1ms, false, [this] {
        pending_ = false;
        if (!exiting_ && !window_->IsClosed()) {
            if (page_ == Page::FILES && disk_ && disk_->directory_.Loading()) {
                (void)disk_->directory_.Poll();
                CheckDirectory();
            }
            if (page_ == Page::FILES && !version_ && disk_ && disk_->directory_.TakeRefresh() &&
                message_.empty() && update_files_ && update_files_()) {
                return;
            }
            window_->SetTitle(Text("app"));
            Tray();
            (void)host_->SetRoot(Build());
        }
    });
}

/**
 * @brief Poll only the visible directory at frame cadence while a scan is running.
 */
void Desktop::CheckDirectory() {
    if (checking_directory_ || !disk_ || page_ != Page::FILES || !disk_->directory_.Loading()) {
        return;
    }
    checking_directory_ = app_.StartTimer(8ms, false, [this] {
        checking_directory_ = false;
        if (exiting_ || window_->IsClosed() || !disk_ || page_ != Page::FILES) {
            return;
        }
        if (disk_->directory_.Poll()) {
            Refresh();
        } else {
            CheckDirectory();
        }
    }) != 0;
}

/**
 * @brief Open a storage file and select its workspace list.
 * @param path Absolute native path.
 * @param create True only from the create form.
 * @return Storage result.
 */
Status Desktop::AddDisk(const std::filesystem::path& path, bool create) {
    for (const auto& disk : disks_) {
        std::error_code error;
        if (disk->Path() == path || std::filesystem::equivalent(path, disk->Path(), error)) {
            if (create) {
                return Status::ALREADY_EXISTS;
            }
            Select(disk.get());
            return Status::SUCCESS;
        }
    }
    auto       disk   = std::make_unique<Disk>(&preferences_);
    const auto status = disk->Open(path, create);
    if (status == Status::SUCCESS || (!create && status == Status::NEEDS_REPAIR)) {
        disks_.push_back(std::move(disk));
        Select(disks_.back().get());
    }
    return status;
}

/**
 * @brief Avoid nested mounts across all open disks, including registrations in flight.
 * @param path Canonical absolute folder or host drive.
 * @return True when the selected location is already served by PocketFolder.
 */
bool Desktop::InsideMount(const std::filesystem::path& path) const {
    return std::any_of(
        disks_.begin(), disks_.end(), [&path](const auto& disk) { return disk->Covers(path); });
}

/**
 * @brief Switch disks and discard the previous workspace selection.
 * @param disk Open disk or null.
 */
void Desktop::Select(Disk* disk) {
    after_disconnect_ = {};
    if (disk_ && !disk_->directory_.Loading()) {
        (void)disk_->directory_.Close();
    }
    if (disk) {
        first_name_.clear();
    }
    disk_     = disk;
    revision_ = 0;
    query_.clear();
    history_query_.clear();
    selected_.clear();
    folder_  = "/";
    version_ = 0;
    Go(disk_ && !disk_->Online() ? Page::DOCTOR : Page::SPACES);
    previous_.clear();
    next_.clear();
}

/**
 * @brief Return the most specific window for activation or modal ownership.
 * @return Topmost live native window.
 */
std::shared_ptr<UI::Window> Desktop::Owner() const {
    if (picker_ && !picker_->IsClosed()) {
        return picker_;
    }
    if (modal_ && !modal_->IsClosed()) {
        return modal_;
    }
    return window_;
}

/**
 * @brief Rebuild the visible tree without painting or scheduling I/O on a draw callback.
 * @return Fresh UI root.
 */
Panel Desktop::Build() {
    names_.clear();
    if (disk_ && disk_->Online()) {
        const auto result = disk_->List(names_);
        if (result != Status::SUCCESS) {
            message_ = Explain(result);
        }
        if (std::find(names_.begin(), names_.end(), selected_) == names_.end()) {
            selected_ = names_.empty() ? "" : names_.front();
        }
    }
    if (disk_ && !disk_->Online() && page_ != Page::SETTINGS && page_ != Page::PLANS) {
        page_ = Page::DOCTOR;
    }
    Remember();
    const auto navigation = sidebar_pane_.lock();
    const auto inspector  = inspector_pane_.lock();
    sidebar_pane_.reset();
    inspector_pane_.reset();
    details_button_.reset();
    search_.reset();
    clear_search_.reset();
    update_inspection_ = {};
    update_files_      = {};
    workspace_count_.reset();
    workspace_visible_ = false;
    history_count_.reset();
    history_draft_.reset();
    file_count_.reset();
    pending_preview_.reset();
    file_changed_ = false;
    auto root     = std::make_shared<Group>();
    root->SetSize("100%", "100%");
    root->SetBackground(kCanvas);
    if (client_frame_) {
        Platform::ClientCaption(
            *root, *window_, disk_ ? DisplayPath(disk_->Path().filename()) : Text("app"));
    }
    Shell(*this, *root);
    if (rendered_ && last_page_ == page_ && Motion()) {
        if (auto pane = sidebar_pane_.lock(); pane && navigation) {
            pane->Resume(*navigation);
        }
        if (auto pane = inspector_pane_.lock(); pane && inspector) {
            pane->Resume(*inspector);
        }
    }
    rendered_     = true;
    last_grid_    = grid_;
    last_sidebar_ = sidebar_;
    last_details_ = details_;
    last_page_    = page_;
    auto shade    = std::make_shared<ModalShade>();
    root->AddChild(shade);
    Style(
        *shade,
        {
            {"position", "absolute"},
            {    "left",        "0"},
            {   "right",        "0"},
            {     "top",        "0"},
            {  "bottom",        "0"}
    });
    shade->SetVisible(window_->IsInputBlocked());
    dimmer_ = shade;
    return root;
}

/**
 * @brief Route keyboard edits and the clear button through the same filter.
 * @param filter Results updater for the active page.
 * @param reset Optional action in the empty results view.
 */
void Desktop::BindSearch(std::function<void(const std::string&)> filter, const Button& reset) {
    search_->SetOnTextChanged([filter](UI::TextField& field) { filter(field.GetText()); });
    auto clear = [input = std::weak_ptr(search_), filter = std::move(filter)] {
        if (auto field = input.lock()) {
            (void)field->RequestFocus();
            (void)field->SetText("");
            filter("");
        }
    };
    if (reset) {
        reset->SetOnClick(clear);
    }
    clear_search_->SetOnClick(std::move(clear));
}

/**
 * @brief Match the backing shade to native input ownership, including nested pickers.
 */
void Desktop::SyncModal() {
    if (!open_after_create_.empty() && !window_->IsInputBlocked() && Owner() == window_) {
        const auto scope = std::move(open_after_create_);
        open_after_create_.clear();
        if (!window_->IsClosed() && disk_ && disk_->Online() && !selected_.empty() &&
            disk_->Scope(selected_) == scope) {
            OpenFolder(*this, selected_);
        }
    }
    if (auto shade = dimmer_.lock()) {
        const bool blocked = window_->IsInputBlocked();
        // Blur the owner once. Only the smaller foreground window animates during entry.
        shade->SetVisible(blocked);
    }
}

/**
 * @brief Test animation preference and system accessibility settings.
 * @return True if spatial transitions are enabled.
 */
bool Desktop::Motion() const {
    return motion_ && window_ && !window_->GetAppearance().reduced_motion_;
}

/**
 * @brief Publish the localized tray actions for the currently mounted folders.
 */
void Desktop::Tray() {
    using Platform::Action;
    std::vector<Platform::Command> entries{
        {Action::SHOW, Text("show")}
    };
    targets_.clear();
    for (const auto& disk : disks_) {
        for (const auto& target : disk->Targets()) {
            entries.push_back({Action::FOLDER, Text("openFolder") + "   " + target, target});
            targets_.push_back(target);
        }
    }
    if (targets_.empty()) {
        entries.push_back({Action::FOLDER, Text("openFolder")});
    }
    entries.push_back({Action::EXIT, Text("exit")});
    tray_ready_ = runtime_.Publish(entries);
    if (!tray_ready_ && message_.empty()) {
        message_ = Text("trayFail");
    }
}

/**
 * @brief Pump native tray actions, completed services and doctor results.
 */
void Desktop::Tick() {
    if (window_->IsClosed()) {
        return;
    }
    if (exiting_) {
        PollExit();
        return;
    }
    if (!pending_session_.empty() && std::chrono::steady_clock::now() >= save_after_) {
        SaveSession();
    }
    const auto command = runtime_.Tick(Motion() ? frame_++ % Platform::kFrames : 0);
    using Platform::Action;
    if (command.action_ != Action::NONE) {
        auto top = Owner();
        if (system_picker_ || top != window_ || command.action_ == Action::SHOW) {
            Platform::Raise(*top);
        } else if (command.action_ == Action::EXIT) {
            if (CanClose()) {
                window_->Close();
            }
            return;
        } else if (command.path_.empty()) {
            Platform::Raise(*window_);
            Go(Page::MOUNTS);
        } else if (!show_folder_(command.path_)) {
            Refresh(Text("error"));
        }
    }
    Status                   status  = Status::SUCCESS;
    bool                     changed = false;
    std::string              imported;
    std::vector<std::string> targets;
    for (const auto& disk : disks_) {
        if (disk->PollMaintenance() && disk.get() == disk_ &&
            (page_ == Page::DOCTOR || page_ == Page::MOUNTS ||
             (page_ == Page::SETTINGS && settings_tab_ == SettingsTab::STORAGE))) {
            changed = true;
        }
        changed = disk->inspection_.Poll() || changed;
        changed = disk->Poll(status) || changed;
        if (auto* connection = disk->Connection()) {
            if (auto original = connection->TakeOriginal(); !original.empty()) {
                imported = Text("desktopOriginal") + " · " + original;
            }
            const auto path = connection->TakeReveal();
            if (!path.empty() && !show_folder_(path)) {
                status  = Status::IO_ERROR;
                changed = true;
            }
        }
        const bool preview = page_ == Page::HISTORY && (pending_preview_ || Owner() != window_);
        if ((disk.get() != disk_ || (page_ != Page::FILES && !preview)) &&
            !disk->directory_.Loading()) {
            if (disk.get() == disk_ && page_ == Page::HISTORY && disk->directory_.Find(selected_) &&
                status == Status::SUCCESS) {
                status = disk->directory_.TransferResult();
            }
            (void)disk->directory_.Close();
        }
        for (const auto& target : disk->Targets()) {
            targets.push_back(target);
        }
    }
    if (!pending_ && page_ == Page::DOCTOR && disk_ && disk_->inspection_.Active() &&
        update_inspection_) {
        update_inspection_(disk_->inspection_.Report());
    }
    const auto now = std::chrono::steady_clock::now();
    if (disk_ && disk_->MountCount() && now >= check_changes_ && Owner() == window_ &&
        !system_picker_ && !pending_ && (!search_ || !search_->HasMarkedText())) {
        check_changes_ = now + std::chrono::milliseconds(700);
        if (page_ == Page::SPACES) {
            changed = disk_->PollEdits(names_) || changed;
        } else if (
            !selected_.empty() && !disk_->directory_.Loading() &&
            (page_ == Page::HISTORY || (page_ == Page::FILES && !version_))) {
            std::int64_t differences = -1;
            if (page_ == Page::FILES && !changed &&
                disk_->directory_.CheckChanges(
                    disk_->Catalog(), *disk_->Connection(), selected_, folder_)) {
                CheckDirectory();
            } else {
                changed = disk_->EditsChanged(selected_, file_changed_, differences) || changed;
            }
            if (!changed && history_draft_ && differences >= 0) {
                history_draft_->SetText(DraftSubtitle(differences));
            }
        }
    }
    if (after_disconnect_) {
        if (status != Status::SUCCESS || !disk_ || page_ != Page::HISTORY) {
            after_disconnect_ = {};
        } else if (!disk_->Connection() && Owner() == window_ && !window_->IsInputBlocked()) {
            auto resume = std::exchange(after_disconnect_, {});
            Refresh();
            resume();
            return;
        }
    }
    if (changed || targets != targets_) {
        Refresh(status != Status::SUCCESS ? Explain(status) : std::move(imported));
    }
}

/**
 * @brief Check the application-wide offline inspection limit.
 * @return True while any disk has an outstanding inspection.
 */
bool Desktop::Checking() const noexcept {
    return std::any_of(
        disks_.begin(), disks_.end(), [](const auto& disk) { return disk->inspection_.Active(); });
}

/**
 * @brief Refuse shutdown until storage can be closed safely.
 * @return True after every directory has shut down.
 */
bool Desktop::CanClose() {
    if (exiting_) {
        return false;
    }
    if (system_picker_ || Owner() != window_ || window_->IsInputBlocked()) {
        Platform::Raise(*Owner());
        return false;
    }
    if (std::any_of(
            disks_.begin(), disks_.end(), [](const auto& disk) { return disk->Working(); })) {
        Platform::Raise(*window_);
        after_disconnect_ = {};
        draining_         = true;
        exiting_          = true;
        exit_status_      = Status::SUCCESS;
        host_->GetRoot()->SetEnabled(false);
        window_->SetTitle(Text("exitWaiting"));
        return false;
    }
    if (std::any_of(disks_.begin(), disks_.end(), [](const auto& disk) {
            return disk->Connection() != nullptr;
        })) {
        Platform::Raise(*window_);
        if (preferences_.Get("confirmUnmount") == "off") {
            const auto error = StartExit(false);
            if (!error.empty()) {
                Refresh(error);
            }
        } else {
            ConfirmExit(false);
        }
        return false;
    }
    SaveSession();
    for (auto& disk : disks_) {
        const auto status = disk->Close();
        if (status != Status::SUCCESS) {
            Refresh(Explain(status));
            return false;
        }
    }
    return true;
}

/**
 * @brief Restore user-selected files and the last workspace.
 */
void Desktop::Restore() {
    session_ = preferences_.Get("session.v1");
    std::istringstream in(session_);
    std::string        active, name, entry;
    if (!(in >> std::quoted(active) >> std::quoted(name))) {
        return;
    }
    while (in >> std::quoted(entry)) {
        const auto path = HostPath(entry);
        if (path.is_absolute()) {
            (void)AddDisk(path, false);
        }
    }
    for (const auto& disk : disks_) {
        if (disk->Path() == HostPath(active)) {
            Select(disk.get());
            selected_ = name;
            break;
        }
    }
}

/**
 * @brief Save the current selection only when it actually changes.
 */
void Desktop::Remember() {
    std::ostringstream output;
    output << std::quoted(disk_ ? DisplayPath(disk_->Path()) : std::string{}) << ' '
           << std::quoted(selected_);
    for (const auto& disk : disks_) {
        output << ' ' << std::quoted(DisplayPath(disk->Path()));
    }
    auto record = output.str();
    if (record == session_) {
        pending_session_.clear();
    } else if (record != pending_session_) {
        pending_session_ = std::move(record);
        save_after_      = std::chrono::steady_clock::now() + 180ms;
    }
}

/**
 * @brief Persist only the last selection in a burst. This does not defer storage operations.
 */
void Desktop::SaveSession() {
    if (pending_session_.empty()) {
        return;
    }
    if (preferences_.Put("session.v1", pending_session_)) {
        session_ = std::move(pending_session_);
    } else {
        message_ = Text("writeError");
    }
    pending_session_.clear();
}

/**
 * @brief Navigate to a previous or next section.
 * @param forward True to use the forward stack.
 */
void Desktop::Travel(bool forward) {
    auto& steps   = forward ? next_ : previous_;
    auto& reverse = forward ? previous_ : next_;
    if (steps.empty()) {
        return;
    }
    if (page_ == Page::FILES && disk_) {
        (void)disk_->directory_.Close();
    } else {
        reverse.push_back(page_);
    }
    page_ = steps.back();
    steps.pop_back();
    Refresh();
}

/**
 * @brief Route a platform shortcut to the active page outside any modal form.
 * @param event Native shortcut after editor processing.
 * @return True when consumed.
 */
bool Desktop::Shortcut(const UI::KeyEvent& event) {
#ifdef __APPLE__
    const bool command = event.super_;
#else
    const bool command = event.control_;
#endif
    if (exiting_ || system_picker_ || !command || !event.pressed_ || event.alt_ || event.shift_ ||
        Owner() != window_ || (search_ && search_->HasMarkedText())) {
        return false;
    }
    switch (event.symbol_) {
#ifdef __APPLE__
    case 'q':
    case 'Q':
        if (CanClose()) {
            window_->Close();
        }
        return true;
#endif
    case 's':
    case 'S':
        if (!disk_ || !disk_->Online() || selected_.empty() ||
            (page_ == Page::SPACES && !workspace_visible_) ||
            (page_ != Page::SPACES && page_ != Page::HISTORY &&
             (page_ != Page::FILES || version_))) {
            return false;
        }
        VersionDialog(*this);
        return true;
    case 'f':
    case 'F':
        if (!search_ || !search_->RequestFocus()) {
            return false;
        }
        search_->SetSelection(0, std::numeric_limits<std::size_t>::max());
        return true;
    case 'b':
    case 'B':
        if (sidebar_pane_.expired()) {
            return false;
        }
        ToggleSidebar();
        return true;
    case 'i':
    case 'I':
        if (!search_ || page_ == Page::MOUNTS || page_ == Page::HISTORY) {
            return false;
        }
        ToggleDetails();
        return true;
    case '1':
    case '2':
        if (!search_ || (page_ != Page::SPACES && page_ != Page::FILES)) {
            return false;
        }
        grid_ = event.symbol_ == '1';
        break;
    case '[':
    case ']': Travel(event.symbol_ == ']'); return true;
    case ',': Go(Page::SETTINGS); return true;
    default:  return false;
    }
    Refresh();
    return true;
}

}  // namespace XOS::PocketFolder
