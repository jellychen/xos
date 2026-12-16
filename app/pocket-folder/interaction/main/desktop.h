/**
 * @file desktop.h
 * @brief Defines the lifetime of one native PocketFolder desktop session.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_MAIN_DESKTOP_H
#define APP_POCKET_FOLDER_INTERACTION_MAIN_DESKTOP_H

#include "../shared/view.h"
#include "../../biz/plugins/plugins.h"
#include "../../biz/license/license.h"
#include "../../biz/storage/disk.h"
#include "../../platform/runtime.h"
#include "../../platform/desktop.h"
#include <components/ui/platform/application.h>
#include <components/ui/view/base/element-host.h>
#include <components/ui/view/container/sliding-pane.h>
#include <components/ui/view/interaction/dialog.h>
#include <components/ui/view/interaction/file-picker-window.h>
#include <chrono>
#include <functional>

namespace XOS::PocketFolder {

class MediaView;

/**
 * @brief Views that can be selected without opening another top-level window.
 */
enum class Page {
    SPACES,
    HISTORY,
    MOUNTS,
    DOCTOR,
    SETTINGS,
    PLANS,
    FILES
};

/**
 * @brief Settings navigation shared by the sidebar and contextual shortcuts.
 */
enum class SettingsTab {
    GENERAL,
    WORKSPACE,
    STORAGE,
    ABOUT
};

/**
 * @brief Active column for workspace ordering in both list and grid modes.
 */
enum class WorkspaceOrder {
    /**
     * @brief Workspace display name.
     */
    NAME,
    /**
     * @brief Unsaved changes relative to the current version.
     */
    CHANGES,
    /**
     * @brief Logical byte count.
     */
    SIZE,
    /**
     * @brief Retained version count.
     */
    VERSIONS,
    /**
     * @brief Most recent save time.
     */
    SAVED
};

/**
 * @brief UI-thread controller, owned outside the native event loop.
 */
class Desktop final {
public:

    /**
     * @brief Bind the services which outlive all callbacks.
     * @param app Event dispatcher.
     * @param runtime Desktop integration.
     * @param plugins Registered extensions.
     * @param license Verified local entitlement.
     * @param preferences Application profile.
     */
    Desktop(
        UI::Application&   app,
        Platform::Runtime& runtime,
        Plugins&           plugins,
        License&           license,
        Preferences&       preferences);

    /**
     * @brief Open and attach the main window.
     * @return True if the event loop can start.
     */
    [[nodiscard]] bool Start();

    /**
     * @brief Switch to a page after the current input event returns.
     * @param page Destination view.
     */
    void Go(Page page);

    /**
     * @brief Schedule a single deferred refresh.
     * @param message Optional status line.
     */
    void Refresh(std::string message = {});

    /**
     * @brief Open a storage file and select its workspace list.
     * @param path Absolute native path.
     * @param create True only from the create form.
     * @return Storage result.
     */
    [[nodiscard]] Status AddDisk(const std::filesystem::path& path, bool create);

    /**
     * @brief Switch disks and discard the previous workspace selection.
     * @param disk Open disk or null.
     */
    void Select(Disk* disk);

    /**
     * @brief Return the most specific window for activation or modal ownership.
     * @return Topmost live native window.
     */
    [[nodiscard]] std::shared_ptr<UI::Window> Owner() const;

    /**
     * @brief Rebuild the visible tree without painting or scheduling I/O on a draw callback.
     * @return Fresh UI root.
     */
    [[nodiscard]] Panel Build();

    /**
     * @brief Update the inactive surface when a native child acquires or returns input.
     */
    void SyncModal();

    /**
     * @brief Visual dimmer confined to the desktop surface under native child windows.
     */
    std::weak_ptr<Group> dimmer_;

    /**
     * @brief Test animation preference and system accessibility settings.
     * @return True if spatial transitions are enabled.
     */
    [[nodiscard]] bool Motion() const;

    /**
     * @brief Desktop event loop.
     */
    UI::Application& app_;

    /**
     * @brief Single-instance and tray integration.
     */
    Platform::Runtime& runtime_;

    /**
     * @brief Explicit XCOM module registry.
     */
    Plugins& plugins_;

    /**
     * @brief Verified entitlement, independent from document access.
     */
    License& license_;

    /**
     * @brief Store for local preferences and the previous open session.
     */
    Preferences& preferences_;

    /**
     * @brief Restore user-selected files and the last workspace.
     */
    void Restore();

    /**
     * @brief Save the current selection only when it actually changes.
     */
    void Remember();

    /**
     * @brief Preserve a first workspace draft across location errors until a disk opens.
     */
    std::string first_name_;

    /**
     * @brief Search field in the unified title bar, when applicable.
     */
    Field search_;

    /**
     * @brief Clear action shared by the workspace and file filters.
     */
    Button clear_search_;

    /**
     * @brief Route keyboard edits and the clear button through the same filter.
     * @param filter Results updater for the active page.
     * @param reset Optional action in the empty results view.
     */
    void BindSearch(std::function<void(const std::string&)> filter, const Button& reset = {});

    /**
     * @brief Keep the workspace query while changing the presentation or returning from files.
     */
    std::string query_;

    /**
     * @brief Filtered home totals and whether an actionable workspace is visible.
     */
    Label workspace_count_;
    bool  workspace_visible_ = false;

    /**
     * @brief Query scoped to the current directory.
     */
    std::string file_query_;

    /** @brief Rebind visible file rows after external writes, keeping the native edit session. */
    std::function<bool()> update_files_;

    /**
     * @brief Selected basename retained when toggling presentation in this directory.
     */
    std::string file_selection_;

    /**
     * @brief Immutable version title supplied by the active history row.
     */
    std::string file_revision_label_;

    /**
     * @brief Pending preview body, revoked on navigation or a new selection.
     */
    Panel pending_preview_;

    /** @brief Non-owning transport focus for inline and modal playback. */
    std::weak_ptr<MediaView> media_;

    /**
     * @brief Visible entry count and pending state for the file page footer.
     */
    Label file_count_;
    bool  file_changed_ = false;

    /**
     * @brief Retain the version filter while browsing a read-only folder.
     */
    std::string history_query_;

    /**
     * @brief Footer counter owned by the current history page.
     */
    Label history_count_;

    /**
     * @brief Current draft subtitle updated without rebuilding the timeline.
     */
    Label history_draft_;

    /**
     * @brief Maximum retained versions for the current workspace.
     */
    std::int64_t history_limit_ = 0;

    /**
     * @brief Route a platform shortcut to the active page outside any modal form.
     * @param event Native shortcut after editor processing.
     * @return True when consumed.
     */
    bool Shortcut(const UI::KeyEvent& event);

    /**
     * @brief Toggle navigation without reconstructing the page or its scroll views.
     */
    void ToggleSidebar();

    /**
     * @brief Synchronize the detail toggle, close buttons and keyboard shortcut.
     */
    void ToggleDetails();

    /**
     * @brief Non-owning references to the current page's panes and title bar action.
     */
    std::weak_ptr<UI::SlidingPane> sidebar_pane_, inspector_pane_;
    std::weak_ptr<UI::Button>      details_button_;

    /**
     * @brief Whether to include workspace details in the main view.
     */
    bool details_ = true;

    /**
     * @brief Workspace layout and sidebar visibility.
     */
    bool grid_ = false, sidebar_ = true;

    /**
     * @brief Current browser indicator for continuing a slide across a page refresh.
     */
    std::weak_ptr<Group> mode_indicator_;

    /// Use the client-drawn frame layout throughout the lifetime of the current window.
    bool client_frame_ = Platform::kClientFrame;

    /**
     * @brief Previous presentation, used to animate only user-visible changes.
     */
    bool rendered_     = false;
    bool last_grid_    = false;
    bool last_sidebar_ = true;
    bool last_details_ = true;
    Page last_page_    = Page::SPACES;

    /**
     * @brief Action history for the title bar.
     */
    std::vector<Page> previous_, next_;

    /**
     * @brief Navigate to a previous or next section.
     * @param forward True to use the forward stack.
     */
    void Travel(bool forward);

    /**
     * @brief Every open disk owns a distinct directory lease.
     */
    std::vector<std::unique_ptr<Disk>> disks_;

    /**
     * @brief Non-owning selection into disks_.
     */
    Disk* disk_ = nullptr;

    /**
     * @brief Preserve the view order without changing the catalog or folder illustrations.
     */
    WorkspaceOrder order_ = WorkspaceOrder::NAME;

    /**
     * @brief Toggle when the active header is pressed again.
     */
    bool descending_ = false;

    /**
     * @brief Workspace name in the selected catalog.
     */
    std::string selected_;

    /**
     * @brief Names refreshed once per page rebuild.
     */
    std::vector<std::string> names_;

    /**
     * @brief Current route.
     */
    Page page_ = Page::SPACES;

    /**
     * @brief Version selected for browsing, zero selects live files.
     */
    std::int64_t version_ = 0;

    /**
     * @brief Snapshot chosen in the timeline, independent of the browser's read-only state.
     */
    std::int64_t revision_ = 0;

    /**
     * @brief Working directory of the file browser.
     */
    std::string folder_ = "/";

    /**
     * @brief Refresh only the visible inspection labels between native input events.
     */
    std::function<void(const Strata::Dev::DoctorReport&)> update_inspection_;

    /**
     * @brief Application motion preference.
     */
    bool motion_ = true;

    /**
     * @brief Hiding the last window is safe only after the native tray is available.
     */
    bool tray_ready_ = false;

    /**
     * @brief Current settings category.
     */
    SettingsTab settings_tab_ = SettingsTab::WORKSPACE;

    /**
     * @brief Avoid nested mounts across all open disks, including registrations in flight.
     * @param path Canonical absolute folder or host drive.
     * @return True when the selected location is already served by PocketFolder.
     */
    [[nodiscard]] bool InsideMount(const std::filesystem::path& path) const;

    /**
     * @brief Main window and currently presented native children.
     */
    std::shared_ptr<UI::Window> window_, modal_, picker_;

    /**
     * @brief Identity awaiting one-click access after the native creation form closes.
     */
    std::string open_after_create_;

    /**
     * @brief Resume a guarded restore only after the OS has released the disk.
     */
    std::function<void()> after_disconnect_;

    /**
     * @brief Host forms in native owner windows or a display-independent rendering harness.
     */
    std::function<decltype(UI::Dialog::Open)> open_dialog_ = UI::Dialog::Open;

    /**
     * @brief Select an external file without coupling storage operations to a native picker.
     */
    std::function<decltype(UI::FilePickerWindow::Open)> open_picker_;

    /** @brief A native sheet owns input until AppKit delivers its completion. */
    bool system_picker_ = false;

    /**
     * @brief Deliver ready directories to the host file manager on the UI thread.
     */
    std::function<decltype(Platform::ShowFolder)> show_folder_ = Platform::ShowFolder;

    /**
     * @brief Default location for workspace folders, replaceable in integration tests.
     */
    std::filesystem::path desktop_directory_ = Platform::DesktopDirectory();

    /**
     * @brief Throttle checks for external edits while the workspace list is visible.
     */
    std::chrono::steady_clock::time_point check_changes_{};

    /**
     * @brief Host owns the active retained tree.
     */
    std::shared_ptr<UI::ElementHost> host_;

    /**
     * @brief Message displayed in the bottom status bar.
     */
    std::string message_;

    /**
     * @brief Check the application-wide offline inspection limit.
     * @return True while any disk has an outstanding inspection.
     */
    [[nodiscard]] bool Checking() const noexcept;

private:

    /**
     * @brief Pump native tray actions, completed services and doctor results.
     */
    void Tick();

    /**
     * @brief Publish the localized tray actions for the currently mounted folders.
     */
    void Tray();

    /**
     * @brief Refuse shutdown until storage can be closed safely.
     * @return True after every directory has shut down.
     */
    [[nodiscard]] bool CanClose();

    /** @brief Offer normal ejection, or a separate destructive action after a busy result.
     * @param force True only for an occupied, previously refused mount.
     */
    void ConfirmExit(bool force);

    /**
     * @brief Block new application work while existing mount workers drain.
     * @param force Whether external handles may be revoked.
     * @return Empty on admission or a validation error.
     */
    [[nodiscard]] std::string StartExit(bool force);

    /** @brief Poll outstanding eject requests before closing the workspace volumes. */
    void PollExit();

    /** @brief One in-flight quit request per desktop session. */
    bool exiting_ = false;
    /** @brief Pending application work precedes any native disconnect confirmation. */
    bool draining_ = false;
    /** @brief Never offer another destructive retry after an unsuccessful forced eject. */
    bool forcing_ = false;
    /** @brief Hold the first failure until all ejection workers have returned. */
    Status exit_status_ = Status::SUCCESS;

    /**
     * @brief Coalesce requests before touching the retained tree.
     */
    bool pending_ = false;

    /**
     * @brief Last successfully stored session record.
     */
    std::string session_;

    /**
     * @brief Pending profile record and quiet period for rapid selection changes.
     */
    std::string                           pending_session_;
    std::chrono::steady_clock::time_point save_after_{};

    /**
     * @brief Write a pending profile record after navigation settles or before closing.
     */
    void SaveSession();

    /**
     * @brief Poll only the visible directory at frame cadence while a scan is running.
     */
    void CheckDirectory();

    /**
     * @brief At most one fast directory callback can be outstanding.
     */
    bool checking_directory_ = false;

    /**
     * @brief Previous registration states to detect startup completion.
     */
    std::vector<std::string> targets_;

    /**
     * @brief Current activity frame.
     */
    unsigned frame_ = 0;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_MAIN_DESKTOP_H
