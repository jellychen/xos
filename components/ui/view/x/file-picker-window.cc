/**
 * @file file-picker-window.cc
 * @brief Builds and operates the themed, owner-modal file browser.
 */

#include "file-picker-window.h"
#include "picker-thumbnail.h"

#include "../../assets/assets.h"

#include "file-picker-design.h"
#include "file-picker-model.h"
#include "file-picker-row.h"
#include "window-controls.h"
#include "../attr/attributes.h"
#include "../attr/theme-session.h"
#include "../../builder/layout-builder.h"
#include "../../intl/localization-manager.h"
#include "../../backend/application.h"
#include "../base/element-group.h"
#include "dialog.h"
#include "../controller/container/list-view.h"
#include "../controller/basic/button.h"
#include "../controller/basic/check-box.h"
#include "../controller/basic/combo-box.h"
#include "../controller/basic/text-field.h"

#include "common/thread/post-task-and-reply.h"
#include "common/thread/task-thread.h"

#include "../../renderer/image-asset.h"
#include "include/core/SkImage.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <limits>
#include <ranges>
#include <set>
#include <utility>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace XOS::UI {
namespace {

namespace FS = std::filesystem;
using Detail::PickerPath;
using Detail::PickerPathText;
using Detail::PickerSort;
using Detail::PickerThumbnail;
using namespace std::chrono_literals;

constexpr auto kEmptyDirectory  = "This folder is empty";
constexpr auto kNoMatches       = "No items match the current filters";
constexpr auto kOpen            = "Open";
constexpr auto kSave            = "Save";
constexpr auto kChooseFolder    = "Choose folder";
constexpr auto kReplace         = "Replace";
constexpr auto kPathUnavailable = "Could not open the folder";
constexpr auto kLoading         = "Reading folder…";
constexpr auto kFileRequired    = "Choose an existing file";
constexpr auto kInvalidName     = "Enter a valid file or folder name";
constexpr auto kCreateFailed    = "Could not create the folder";
constexpr auto kConfirmReplace  = "This file exists. Choose Replace to continue.";
constexpr auto kWrongFileType   = "The name does not match the selected file type";
constexpr auto kKeys            = "key-command";
constexpr auto kRecentLimit     = 10u;
constexpr auto kNavigation =
    std::to_array<std::string_view>({"back", "forward", "parent", "reload"});

/**
 * @brief Selection operation for a click or keyboard command.
 */
enum class SelectionAction {
    /**
     * @brief Move selection action for the file picker window.
     */
    MOVE,

    /**
     * @brief Replace selection action for the file picker window.
     */
    REPLACE,

    /**
     * @brief Toggle selection action for the file picker window.
     */
    TOGGLE,

    /**
     * @brief Extend selection action for the file picker window.
     */
    EXTEND
};

/**
 * @brief Select the built-in language for the current dialog.
 * @param options Configuration for this request.
 * @return True when the active locale requests Chinese labels.
 */
bool UsesChinese(const FilePickerOptions& options) {
    const auto locale =
        options.locale_.empty() ? LocalizationManager::GetInstance().GetLocale() : options.locale_;
    return locale == "zh" || locale.starts_with("zh-") || locale.starts_with("zh_") ||
           locale == "ZH" || locale.starts_with("ZH-") || locale.starts_with("ZH_");
}

/**
 * @brief Resolve a built-in caption, leaving caller-provided text untouched.
 * @param english English.
 * @param chinese Whether to use Chinese interface labels.
 * @return A borrowed view of the translate.
 */
std::string_view Translate(std::string_view english, bool chinese) {
    if (chinese) {
        for (const auto& [source, target] : Detail::kPickerCaptions) {
            if (source == english) {
                return target;
            }
        }
    }
    return english;
}

/**
 * @brief Keep the frame caption and visible title in the same language.
 * @param options Configuration for this request.
 * @param chinese Whether to use Chinese interface labels.
 * @return Localized title for this picker mode.
 */
std::string WindowTitle(const FilePickerOptions& options, bool chinese) {
    if (!options.window_.title_.empty() && options.window_.title_ != WindowOptions{}.title_) {
        return options.window_.title_;
    }
    constexpr std::array titles{"Open File", "Open Files", "Choose Folder", "Save File"};
    return std::string(Translate(titles[static_cast<std::size_t>(options.mode_)], chinese));
}

/**
 * @brief Reuse a bounded worker for filesystem snapshots and image decoding.
 * @return The current file picker worker.
 */
Common::TaskThread* GetFilePickerWorker() {
    static const auto worker = Common::TaskThread::Start(32);
    return worker ? worker.GetValue().get() : nullptr;
}

/**
 * @brief Decode a bounded thumbnail outside the event and painting paths.
 * @param path File path or resource identifier.
 * @param miniature Miniature.
 * @return Decoded thumbnail and its associated metadata.
 */
PickerThumbnail ReadPickerThumbnail(const FS::path& path, bool miniature = false) {
    const auto maxBytes =
        miniature ? Detail::FilePickerRow::thumbnail_byte_limit_ : 16u * 1024 * 1024;
    const auto      maxPixels = (miniature ? 8 : 24) * 1024 * 1024;
    std::error_code error;
    const bool      mounted = Assets::IsAsset(path);
    if (!mounted && miniature) {
        /*
         * Browsing must not implicitly follow links or hydrate offline files.
         */

#if defined(_WIN32)
        const auto flags = GetFileAttributesW(path.c_str());
        if (flags == INVALID_FILE_ATTRIBUTES ||
            (flags & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_REPARSE_POINT))) {
            return {};
        }
#endif
        if (!FS::is_regular_file(FS::symlink_status(path, error))) {
            return {};
        }
    } else if (!mounted && !FS::is_regular_file(path, error)) {
        return {};
    }
    auto data = Assets::ReadFile(path, maxBytes);
    if (!data || data.GetValue().empty()) {
        return {};
    }
    const auto&     bytes = data.GetValue();
    PickerThumbnail result;
    result.image_ = Detail::DecodePreview(
        {reinterpret_cast<const char*>(bytes.data()), bytes.size()},
        maxPixels,
        miniature ? 64 : 576,
        &result.dimensions_);
    return result;
}

/**
 * @brief Scan candidate paths off the UI thread, with a fallback on the first open.
 * @param path File path or resource identifier.
 * @param fallback Fallback.
 * @param stop Stop.
 * @return Picker model for the requested directory.
 */
Detail::FilePickerModel ReadDirectory(const FS::path& path, bool fallback, std::stop_token stop) {
    Detail::FilePickerModel model;
    const auto              read = [&](const FS::path& candidate) {
        return !candidate.empty() && !stop.stop_requested() && !model.Read(candidate, stop);
    };
    if (!read(path) && fallback) {
        std::error_code error;
        const auto      working = FS::current_path(error);
        if (working == path || !read(working)) {
            static_cast<void>(read(Detail::PickerHome()));
        }
    }
    return model;
}

/**
 * @brief Owns a browser session. View callbacks hold this state while it weakly references
 * content.
 */
class FilePickerContent final : public std::enable_shared_from_this<FilePickerContent> {
public:

    /**
     * @brief Retain launch options and create the first desktop palette.
     * @param options Configuration for this request.
     * @param completed Completion handler for the request.
     * @param appearance Active system or application appearance.
     * @param origin Origin.
     * @param backend Backend.
     */
    FilePickerContent(
        FilePickerOptions                          options,
        FilePickerWindow::Completion               completed,
        WindowAppearance                           appearance,
        std::optional<Common::SequencedTaskRunner> origin  = {},
        BackendKind                                backend = BackendKind::AUTOMATIC)
        : options_(std::move(options)),
          completed_(std::move(completed)),
          places_(options_.places_ ? options_.places_ : std::make_shared<FilePickerPlaces>()),
          origin_(std::move(origin)),
          backend_(backend),
          chinese_(UsesChinese(options_)),
          dark_(options_.dark_.value_or(appearance.dark_)) {
        appearance.dark_ = dark_;
        Theme theme;
        Detail::InstallFilePickerTheme(theme, appearance);
        theme_ = std::make_shared<ThemeSession>(std::move(theme));
    }

    /**
     * @brief Cancel queued work and stop scanning when a picker is dismissed.
     */
    ~FilePickerContent() {
        StopRead();
        miniature_ticket_.Cancel();
        preview_ticket_.Cancel();
    }

    /**
     * @brief Build the layout, populate its initial directory and connect model events.
     * @return Shared element group, or null if unavailable.
     */
    std::shared_ptr<ElementGroup> Build() {
        std::string error;
        auto        root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(
            Detail::kPickerLayout,
            {.on_event_ = [self = shared_from_this()](
                              std::string_view action,
                              ViewEvent&       event) { self->Handle(action, event); },
                    .theme_session_ = theme_},
            error));
        if (!root) {
            return {};
        }
        root_ = root;
        ConfigureWindowControls();
        ApplyCaptions();
        UpdateTitleBar(false, {});
        if (backend_ != BackendKind::AUTOMATIC && !options_.window_.layered_) {
            /*
             * Paint through to the outside pixel. Only the native frame clips the corners.
             */
            static_cast<void>(root->SetCornerRadius(0));
        }
        Find<Element>("recent")->SetVisible(false);
        Find<Element>("no-recent")->SetVisible(false);
        Find<Element>("clear-query")->SetVisible(false);
        caption_art_->SetSymbol(Detail::PickerSymbol::FOLDER);
        for (const auto& art : {preview_art_, empty_art_, caption_art_}) {
            art->SetDark(dark_);
            art->SetAttribute("width", "100%");
            art->SetAttribute("height", "100%");
        }
        const auto captionFrame = Find<ElementGroup>("caption-art");
        captionFrame->SetVisible(!UsesAppKitTitleBar());
        captionFrame->AddChild(caption_art_);
        Find<ElementGroup>("preview-art")->AddChild(preview_art_);
        Find<ElementGroup>("empty-art")->AddChild(empty_art_);
        preview_art_->SetSymbol(Detail::PickerSymbol::BROWSE);
        Find<Element>("preview-details")->SetVisible(false);
        SetLocationEditing(false);
        for (const auto id : {"caption", "status", "selection-summary"}) {
            Find<Label>(id)->SetTextEllipsis(true);
        }
        Find<CheckBox>("hidden")->SetChecked(options_.show_hidden_);
        Find<Element>("folder-form")->SetVisible(false);
        Find<Element>("filename")->SetVisible(!Multi() && !Folders());
        Find<Element>("filename-label")->SetVisible(!Multi() && !Folders());
        Find<Element>("selection-summary")->SetVisible(Multi() || Folders());
        Find<Button>("confirm")->SetText(Text(PrimaryText()));
        static_cast<void>(Find<TextField>("filename")->SetText(PickerPathText(options_.filename_)));
        auto list = Find<ListView>("entries");
        list->SetFocusable(true);
        list->SetRowHeight(Detail::kPickerRowHeight);
        Find<Element>("columns")->EditLayout([](YGNodeRef node) {
            YGNodeStyleSetPadding(node, YGEdgeRight, 12 + ListView::scrollbar_gutter_width_);
        });
        const auto owner = weak_from_this();
        list->SetAccessibleRows(
            [owner](std::size_t index) {
                const auto state = owner.lock();
                return state && index < state->model_.Count() ? state->model_.At(index).name_
                                                              : std::string{};
            },
            [owner](std::size_t index) {
                if (const auto state = owner.lock()) {
                    state->Activate(index);
                }
            });
        auto                     filter = Find<ComboBox>("filter");
        std::vector<std::string> captions;
        for (const auto& option : options_.filters_) {
            captions.push_back(option.label_);
        }
        const bool hasFilters = !captions.empty() && !Folders();
        filter->SetVisible(!Folders() && (hasFilters || !options_.extensions_.empty()));
        filter->SetEnabled(hasFilters);
        if (!hasFilters) {
            captions = {
                std::string(Text(options_.extensions_.empty() ? "All files" : "Allowed files"))};
        }
        {
            static_cast<void>(filter->SetItems(std::move(captions)));
            static_cast<void>(filter->SetSelectedIndex(0));
            filter->SetOnSelectionChanged([owner](auto) {
                if (const auto state = owner.lock()) {
                    state->Project();
                }
            });
        }
        for (const auto phase : {EventPhase::TARGET, EventPhase::CAPTURE}) {
            root->AddEventListener(kKeys, phase, [owner](ViewEvent& event) {
                if (const auto state = owner.lock()) {
                    state->Keyboard(event);
                }
            });
        }
        std::error_code errorCode;
        const auto      working = FS::current_path(errorCode);
        const auto      initial = options_.directory_.empty() ? working : options_.directory_;
        for (const auto id : {"back", "forward", "parent", "reload", "new-folder", "confirm"}) {
            Find<Button>(id)->SetEnabled(false);
        }
        SetIcons();
        BindFieldFocus();
        RebuildLocations();
        RebuildPlaces();
        Navigate(initial, {}, false, true);
        return root;
    }

    /**
     * @brief Update both XML bindings and the recycled Skia rows on a system theme change.
     * @param appearance Active system or application appearance.
     * @param material Material for appearance.
     * @param controls Controls for appearance.
     */
    void SetAppearance(WindowAppearance appearance, bool material, SkRect controls) {
        dark_            = options_.dark_.value_or(appearance.dark_);
        appearance.dark_ = dark_;
        for (const auto& art : {preview_art_, empty_art_, caption_art_}) {
            art->SetDark(dark_);
        }
        Theme theme = theme_->GetTheme();
        Detail::SetDialogColors(theme, appearance, material);
        static_cast<void>(theme_->SetTheme(std::move(theme)));
        UpdateTitleBar(appearance.client_title_bar_required_, controls);
        ApplyStatusTone();
        if (!focused_field_frame_.empty()) {
            SetFieldFocus(focused_field_frame_, true);
        }
        SetIcons();
        RebuildLocations();
        RebuildPlaces();
        RebuildBreadcrumbs();
        RefreshRows();
    }

private:

    /**
     * @brief Use the platform's own caption layout while keeping one shared file browser.
     */
    void ConfigureWindowControls() {
        if (backend_ == BackendKind::WINDOWS) {
            auto toolbar = Find<ElementGroup>("toolbar");
            auto close =
                std::make_shared<CaptionButton>(CaptionButton::Glyph::CLOSE, "close", "Close");
            close->SetAttribute("id", "close");
            close->SetAttribute("align-self", "flex-start");
            toolbar->SetAttribute("padding-right", "0");
            static_cast<void>(toolbar->RemoveChild(*Find<Button>("close")));
            static_cast<void>(toolbar->AddChild(close));
        } else if (backend_ == BackendKind::X11 || backend_ == BackendKind::WAYLAND) {
            Find<Button>("close")->SetCornerRadius(14);
        }
    }

    /**
     * @brief AppKit draws real window controls over the leading inset.
     * @return True when AppKit supplies the title bar.
     */
    bool UsesAppKitTitleBar() const noexcept {
        const auto& frame = options_.window_;
        return backend_ == BackendKind::APPKIT &&
               (frame.custom_title_bar_ || frame.extend_content_into_titlebar_) &&
               !frame.borderless_ && !frame.layered_;
    }

    /**
     * @brief Show exactly one title bar after native decoration negotiation.
     * @param clientRequired True when the compositor delegates the title bar.
     * @param controls Native controls in client coordinates, when available.
     */
    void UpdateTitleBar(bool clientRequired, SkRect controls) {
        const bool nativeControls = UsesAppKitTitleBar();
        if (nativeControls) {
            /*
             * The 11 pt sidebar inset leaves a gap after the native traffic lights.
             */
            const int inset =
                controls.isEmpty() ? 76 : static_cast<int>(std::ceil(controls.right()));
            Find<Element>("titlebar")->SetAttribute("padding-left", std::to_string(inset));
            Find<Element>("caption")->SetAttribute("font-size", "14");
        }
        if (backend_ == BackendKind::WINDOWS) {
            Find<CaptionButton>("close")->Update(dark_, false);
        } else if (backend_ == BackendKind::X11 || backend_ == BackendKind::WAYLAND) {
            const auto& theme = theme_->GetTheme();
            auto        close = Find<Button>("close");
            close->SetAttribute(
                "button-color", theme.Resolve("@color/hover").value_or("transparent"));
            close->SetAttribute(
                "hover-background", theme.Resolve("@color/pressed").value_or("transparent"));
        }
        const bool embedded = backend_ == BackendKind::AUTOMATIC;
        const bool visible  = embedded || options_.window_.borderless_ ||
                             options_.window_.layered_ || nativeControls || clientRequired;
        Find<Element>("titlebar")->SetVisible(visible);
        Find<Element>("sidebar-scroll")->SetAttribute("padding-top", visible ? "0" : "10");
        Find<Element>("close")->SetVisible(
            (embedded || clientRequired) && !nativeControls && options_.window_.closable_);
    }

    /**
     * @brief Retrieve a named widget in the live browser.
     * @param id Stable identifier for the target.
     * @return Matching implementation, or null if unavailable.
     */
    template <class T>
    std::shared_ptr<T> Find(std::string_view id) const {
        const auto root = root_.lock();
        return root ? std::dynamic_pointer_cast<T>(root->FindViewById(id)) : nullptr;
    }

    /**
     * @brief Return whether the dialog accepts multiple regular files.
     * @return True when multiple selections are allowed.
     */
    bool Multi() const noexcept {
        return options_.mode_ == FilePickerMode::OPEN_FILES;
    }

    /**
     * @brief Return whether the dialog accepts directories only.
     * @return True when only directories may be selected.
     */
    bool Folders() const noexcept {
        return options_.mode_ == FilePickerMode::OPEN_DIRECTORY;
    }

    /**
     * @brief Return whether the dialog returns a save destination.
     * @return True when choosing a destination for saving.
     */
    bool Save() const noexcept {
        return options_.mode_ == FilePickerMode::SAVE_FILE;
    }

    /**
     * @brief Caption of the confirmation button before overwrite confirmation.
     * @return A borrowed view of the primary text.
     */
    std::string_view PrimaryText() const noexcept {
        return Save() ? kSave : Folders() ? kChooseFolder : kOpen;
    }

    /**
     * @brief Return the currently selected filter, with no filter for directory mode.
     * @return File filter selected in the picker.
     */
    const FilePickerFilter* Filter() const {
        const auto index = Find<ComboBox>("filter")->GetSelectedIndex();
        return !Folders() && index && *index < options_.filters_.size() ? &options_.filters_[*index]
                                                                        : nullptr;
    }

    /**
     * @brief Validate selected or typed paths against both filter layers.
     * @param path File path or resource identifier.
     * @return True when the requested capability is available.
     */
    bool AllowsFile(const FS::path& path) const {
        if (!Detail::MatchesPickerExtensions(path, options_.extensions_)) {
            return false;
        }
        const auto filter = Filter();
        return !filter || Detail::MatchesPickerExtensions(path, filter->extensions_, true);
    }

    /**
     * @brief Apply the picker's built-in captions without altering real file names.
     * @param english English.
     * @return A borrowed view of the text.
     */
    std::string_view Text(std::string_view english) const {
        return Translate(english, chinese_);
    }

    /**
     * @brief Apply theme-aware, reusable vector icons to buttons and path segments.
     * @param button Button for icon.
     * @param id Stable identifier for the target.
     * @param paint Paint parameters for drawing.
     */
    void SetIcon(Button& button, std::string_view id, std::string_view paint = "@color/muted") {
        const auto glyph = std::ranges::find_if(
            Detail::kPickerIcons, [id](const auto& entry) { return entry.first == id; });
        if (glyph == Detail::kPickerIcons.end()) {
            return;
        }
        const auto color = theme_->GetTheme().Resolve(paint).value_or("#808080");
        static_cast<void>(button.SetSvgIcon(
            "<svg xmlns='http://www.w3.org/2000/svg' width='24' height='24' viewBox='0 0 24 24'>"
            "<path fill='none' stroke='" +
            color + "' stroke-width='1.6' stroke-linecap='round' stroke-linejoin='round' d='" +
            std::string(glyph->second) + "'/></svg>"));
    }

    /**
     * @brief Set navigation glyphs and preserve the current bookmark action.
     */
    void SetIcons() {
        for (const auto& [id, path] : Detail::kPickerIcons) {
            if (id == "toggle-preview" || (id == "close" && backend_ == BackendKind::WINDOWS)) {
                continue;
            }
            if (auto button = Find<Button>(id)) {
                const bool inactive =
                    !button->IsEnabled() && std::ranges::find(kNavigation, id) != kNavigation.end();
                SetIcon(*button, id, inactive ? "@color/inactive-glyph" : "@color/glyph");
            }
        }
        UpdatePreviewButton(true);
    }

    /**
     * @brief The split-pane glyph also discloses the current action to assistive technology.
     * @param refresh Refresh.
     */
    void UpdatePreviewButton(bool refresh = false) {
        const bool available = model_.Count() != 0;
        const bool visible   = show_preview_ && available;
        const auto pane      = Find<Element>("preview-pane");
        const auto button    = Find<Button>("toggle-preview");
        if (!refresh && pane->IsVisible() == visible && button->IsEnabled() == available) {
            return;
        }
        pane->SetVisible(visible);
        button->SetEnabled(available);
        SetIcon(*button, "toggle-preview", visible ? "@color/mark" : "@color/glyph");
        button->SetAttribute(
            "accessibility-label", Text(visible ? "Hide preview" : "Show preview"));
    }

    /**
     * @brief Give composite path and search fields one visible outer focus border.
     */
    void BindFieldFocus() {
        constexpr auto fields = std::to_array<std::pair<std::string_view, std::string_view>>({
            {"location",      "address"},
            {   "query", "search-field"},
        });
        for (const auto& [field, frame] : fields) {
            const auto input = Find<TextField>(field);
            for (const bool focused : {true, false}) {
                input->AddEventListener(
                    focused ? "focus" : "blur",
                    EventPhase::TARGET,
                    [owner = weak_from_this(), frame, focused](ViewEvent&) {
                        if (const auto state = owner.lock()) {
                            state->SetFieldFocus(frame, focused);
                        }
                    });
            }
        }
    }

    /**
     * @brief Change border ink without adding another outline around the editor.
     * @param frame Frame supplied for presentation.
     * @param focused Whether the element has keyboard focus.
     */
    void SetFieldFocus(std::string_view frame, bool focused) {
        if (focused || focused_field_frame_ == frame) {
            focused_field_frame_ = focused ? frame : std::string_view{};
        }
        const auto paint =
            theme_->GetTheme().Resolve(focused ? "@color/focus" : "@color/field-line");
        if (paint) {
            const auto field = Find<Element>(frame);
            field->SetAttribute("border-width", focused ? "1" : "hairline");
            field->SetAttribute("border-color", *paint);
        }
    }

    /**
     * @brief Apply all static and accessible captions for the session language.
     */
    void ApplyCaptions() {
        constexpr auto labels = std::to_array<std::pair<std::string_view, std::string_view>>({
            { "locations-label",                        "Favorites"},
            {   "volumes-label",                        "Locations"},
            {       "no-recent",                "No recent folders"},
            { "bookmarks-label",                        "Bookmarks"},
            {   "recent-toggle",                           "Recent"},
            {      "new-folder",                       "New folder"},
            {   "cancel-folder",                           "Cancel"},
            {   "create-folder",                    "Create folder"},
            {          "hidden",                     "Hidden files"},
            {  "filename-label",                        "File name"},
            {          "cancel",                           "Cancel"},
            {   "preview-label",                          "Preview"},
            {   "preview-empty", "Select a file to see its details"},
            {"dimensions-label",                       "Dimensions"},
            {      "size-label",                        "File size"},
            {  "modified-label",                         "Modified"},
        });
        for (const auto& [id, text] : labels) {
            Find<Label>(id)->SetText(Text(text));
        }
        Find<Label>("caption")->SetText(WindowTitle(options_, chinese_));
        constexpr auto accessibility =
            std::to_array<std::pair<std::string_view, std::string_view>>({
                {       "back",    "Previous folder"},
                {    "forward",        "Next folder"},
                {     "parent",      "Parent folder"},
                {     "reload",            "Refresh"},
                {   "location",        "Folder path"},
                {  "edit-path",      "Edit location"},
                {"search-icon", "Search this folder"},
                {"clear-query",       "Clear search"},
                {      "query", "Search this folder"},
                {"folder-name",        "Folder name"},
                {   "filename",          "File name"},
                {     "filter",          "File type"},
                {      "close",              "Close"},
        });
        for (const auto& [id, text] : accessibility) {
            Find<Element>(id)->SetAttribute("accessibility-label", Text(text));
        }
        for (const auto& id : {"query", "folder-name", "filename"}) {
            const auto name = id == std::string_view("query")         ? "Search"
                              : id == std::string_view("folder-name") ? "Folder name"
                                                                      : "Enter a file name";
            Find<TextField>(id)->SetAttribute("placeholder", Text(name));
        }
    }

    /**
     * @brief Switch between direct path entry and clickable path segments.
     * @param editing Editing for location editing.
     */
    void SetLocationEditing(bool editing) {
        location_editing_   = editing;
        const auto location = Find<TextField>("location");
        location->SetVisible(editing);
        Find<Element>("breadcrumbs")->SetVisible(!editing);
        if (!editing) {
            SetFieldFocus("address", false);
        }
        if (editing) {
            if (const auto root = root_.lock()) {
                root->Layout(SkSize::Make(root->GetBounds().width(), root->GetBounds().height()));
            }
            static_cast<void>(location->RequestFocus());
            location->SetSelection(0, std::numeric_limits<std::size_t>::max());
        }
    }

    /**
     * @brief Discard a path draft on Escape or when a new directory is applied.
     */
    void RestoreLocation() {
        static_cast<void>(Find<TextField>("location")->SetText(PickerPathText(model_.Directory())));
        SetLocationEditing(false);
    }

    /**
     * @brief Rebuild at most three trailing ancestors as clickable path segments.
     */
    void RebuildBreadcrumbs() {
        const auto crumbs = Find<ElementGroup>("breadcrumbs");
        ClearChildren(*crumbs);
        std::vector<FS::path> paths;
        for (auto path = model_.Directory(); !path.empty() && paths.size() < 3;) {
            paths.push_back(path);
            if (!path.has_relative_path()) {
                break;
            }
            path = path.parent_path();
        }
        for (auto index = paths.size(); index > 0; --index) {
            const auto& path = paths[index - 1];
            if (index != paths.size()) {
                if (const auto separator = MakeButton(Detail::kPickerSeparator)) {
                    SetIcon(*separator, "chevron");
                    crumbs->AddChild(separator);
                }
            }
            auto button = MakeButton(Detail::kPickerBreadcrumb);
            if (!button) {
                continue;
            }
            button->SetText(PickerPathText(path.has_filename() ? path.filename() : path));
            button->SetTextEllipsis(true);
            button->SetAttribute("accessibility-label", PickerPathText(path));
            if (index == paths.size()) {
                button->SetAttribute("icon-size", "14");
                SetIcon(*button, "folder");
            }
            if (index == 1) {
                /*
                 * Shorten the ancestors first. Keep the current folder readable at minimum width.
                 */
                button->SetAttribute("flex-shrink", "0");
                button->SetAttribute("max-width", paths.size() == 1 ? "100%" : "50%");
                button->SetAttribute("font-weight", "600");
                button->SetFontSize(14);
            } else {
                if (index == 2 && paths.size() == 3) {
                    button->SetAttribute("max-width", "26%");
                    button->SetAttribute("flex-shrink", "0");
                }
                button->SetAttribute(
                    "text-color", theme_->GetTheme().Resolve("@color/muted").value_or("#808080"));
            }
            button->SetOnClick([owner = weak_from_this(), path] {
                if (const auto state = owner.lock()) {
                    if (path == state->model_.Directory()) {
                        state->SetLocationEditing(true);
                    } else {
                        state->Navigate(path);
                    }
                }
            });
            crumbs->AddChild(button);
        }
    }

    /**
     * @brief Create a button bound to this picker palette.
     * @param xml XML text containing the declaration.
     * @return Shared button, or null if unavailable.
     */
    std::shared_ptr<Button> MakeButton(std::string_view xml) const {
        std::string error;
        return std::dynamic_pointer_cast<Button>(
            BuildLayoutXml(xml, {.theme_session_ = theme_}, error));
    }

    /**
     * @brief Reset a generated list before populating it from the current model.
     * @param group Group.
     */
    static void ClearChildren(ElementGroup& group) {
        while (!group.GetChildren().empty()) {
            static_cast<void>(group.RemoveChild(*group.GetChildren().back()));
        }
    }

    /**
     * @brief Discard the preceding read without blocking the UI thread.
     */
    void StopRead() {
        read_stop_.request_stop();
        read_ticket_.Cancel();
    }

    /**
     * @brief Open a directory without moving history on an unsuccessful read.
     * @param path File path or resource identifier.
     * @param history Command history for undo and redo.
     * @param refresh Refresh.
     * @param initial Initial.
     */
    void Navigate(
        const FS::path&            path,
        std::optional<std::size_t> history = {},
        bool                       refresh = false,
        bool                       initial = false) {
        if (folder_form_) {
            ShowFolderForm(false);
        }
        StopRead();
        read_stop_ = std::stop_source{};
        auto reply = [owner = weak_from_this(), stop = read_stop_.get_token(), history, refresh](
                         Detail::FilePickerModel model) {
            if (const auto state = owner.lock();
                state && !state->finished_ && !stop.stop_requested()) {
                state->ApplyDirectory(std::move(model), history, refresh);
            }
        };
        if (!origin_) {
            reply(ReadDirectory(path, initial, read_stop_.get_token()));
            return;
        }
        if (auto* worker = GetFilePickerWorker()) {
            using Model = Detail::FilePickerModel;
            auto task   = Common::PostTaskAndReplyWithResult<Model, Model>(
                worker->GetTaskRunner(),
                *origin_,
                Common::OnceCallback<Model()>([path, initial, stop = read_stop_.get_token()] {
                    return ReadDirectory(path, initial, stop);
                }),
                Common::OnceCallback<void(Model)>(std::move(reply)));
            if (task) {
                read_ticket_ = std::move(task.GetValue());
                reading_     = true;
                ClearOverwrite();
                UpdateSelection();
                return;
            }
        }
        ApplyDirectory({}, history, refresh);
    }

    /**
     * @brief Publish only the current request, keeping the directory on a failed read.
     * @param model Model supplying the row data.
     * @param history Command history for undo and redo.
     * @param refresh Refresh.
     */
    void ApplyDirectory(
        Detail::FilePickerModel    model,
        std::optional<std::size_t> history,
        bool                       refresh) {
        reading_ = false;
        if (model.Directory().empty()) {
            UpdateSelection();
            Status(kPathUnavailable, true);
            return;
        }
        miniature_ticket_.Cancel();
        ++snapshot_;
        miniature_busy_ = false;
        miniatures_.clear();
        model_ = std::move(model);
        if (history) {
            history_index_ = *history;
        } else if (
            !refresh && (history_.empty() || history_[history_index_] != model_.Directory())) {
            if (!history_.empty()) {
                history_.resize(history_index_ + 1);
            }
            history_.push_back(model_.Directory());
            history_index_ = history_.size() - 1;
        }
        RestoreLocation();
        RebuildBreadcrumbs();
        if (!refresh) {
            static_cast<void>(Find<TextField>("query")->SetText({}));
        }
        Project();
        const std::array navigationEnabled{
            history_index_ > 0,
            history_index_ + 1 < history_.size(),
            model_.Directory().has_relative_path(),
            true};
        for (std::size_t index = 0; index < kNavigation.size(); ++index) {
            const auto id     = kNavigation[index];
            auto       button = Find<Button>(id);
            if (button->IsEnabled() != navigationEnabled[index]) {
                button->SetEnabled(navigationEnabled[index]);
                SetIcon(
                    *button, id, button->IsEnabled() ? "@color/glyph" : "@color/inactive-glyph");
            }
        }
        Find<Button>("new-folder")->SetEnabled(true);
        RebuildPlaces();
    }

    /**
     * @brief Rebuild the virtual projection after filtering, sorting or reading a folder.
     */
    void Project() {
        const auto query = Find<TextField>("query")->GetText();
        Find<Element>("clear-query")->SetVisible(!query.empty());
        model_.Project(
            query,
            Find<CheckBox>("hidden")->IsChecked(),
            Folders(),
            Filter(),
            options_.extensions_,
            sort_,
            reverse_);
        selection_.clear();
        cursor_.reset();
        anchor_.reset();
        last_clicked_.clear();
        if (initial_name_ && !options_.filename_.empty() && !Multi() && !Folders()) {
            for (std::size_t index = 0; index < model_.Count(); ++index) {
                const auto& entry = model_.At(index);
                if (!entry.directory_ && entry.filename_ == options_.filename_) {
                    selection_.insert(entry.filename_);
                    cursor_ = index;
                    break;
                }
            }
        } else if (!Save()) {
            static_cast<void>(Find<TextField>("filename")->SetText({}));
        }
        initial_name_ = false;
        ClearOverwrite();
        auto       list  = Find<ListView>("entries");
        const auto owner = weak_from_this();
        static_cast<void>(list->SetItems(
            model_.Count(),
            [owner] {
                return std::make_shared<Detail::FilePickerRow>(
                    [owner](auto index, bool extend, bool toggle) {
                        if (const auto state = owner.lock()) {
                            state->Click(index, extend, toggle);
                        }
                    });
            },
            [owner](Element& view, std::size_t index) {
                if (const auto state = owner.lock()) {
                    const auto& entry = state->model_.At(index);
                    auto&       row   = static_cast<Detail::FilePickerRow&>(view);
                    row.Bind(
                        index,
                        entry,
                        state->selection_.contains(entry.filename_),
                        state->cursor_ == index,
                        state->theme_->GetTheme(),
                        state->chinese_,
                        state->dark_);
                    state->BindMiniature(row);
                }
            }));

        /*
         * The empty-state overlay keeps the list in the focus chain for parent navigation.
         * Rebind the model before scrolling. A filtered projection may be shorter
         * than the old viewport, even when it is scrolled all the way to the end.
         */
        list->ScrollToIndex(cursor_.value_or(0));
        UpdatePreviewButton();
        auto empty = Find<Label>("empty");
        Find<Element>("empty-state")->SetVisible(model_.Count() == 0);
        if (!model_.Count()) {
            const bool searching = !query.empty();
            empty_art_->SetSymbol(
                searching ? Detail::PickerSymbol::SEARCH : Detail::PickerSymbol::FOLDER);
            empty->SetText(Text(searching ? kNoMatches : kEmptyDirectory));
        }
        UpdateHeader();
        UpdateSelection();
    }

    /**
     * @brief Sort in place without clearing the user's selection, preview or save draft.
     * @param sort Requested column order.
     */
    void Sort(PickerSort sort) {
        const auto* current = cursor_ ? &model_.At(*cursor_) : nullptr;
        const auto* anchor  = anchor_ ? &model_.At(*anchor_) : nullptr;
        reverse_            = sort_ == sort && !reverse_;
        sort_               = sort;
        model_.Sort(sort_, reverse_);
        cursor_.reset();
        anchor_.reset();
        for (std::size_t i = 0; i < model_.Count() && (current || anchor); ++i) {
            const auto* entry = &model_.At(i);
            if (entry == current) {
                cursor_ = i;
                current = nullptr;
            }
            if (entry == anchor) {
                anchor_ = i;
                anchor  = nullptr;
            }
        }
        last_clicked_.clear();
        ClearOverwrite();
        const auto list = Find<ListView>("entries");
        if (cursor_) {
            Reveal(*list, *cursor_);
        } else {
            list->ScrollTo(0);
        }
        RefreshRows();
        UpdateHeader();
        UpdateSelection();
    }

    /**
     * @brief Identify the active column and sort direction in the header.
     */
    void UpdateHeader() {
        constexpr auto columns = std::to_array<std::pair<std::string_view, std::string_view>>({
            {"sort-name",     "Name"},
            {"sort-date", "Modified"},
            {"sort-size",     "Size"}
        });
        for (std::size_t index = 0; index < columns.size(); ++index) {
            const auto& [id, text] = columns[index];
            const auto button      = Find<Button>(id);
            button->SetText(Text(text));
            const bool sorted = index == static_cast<std::size_t>(sort_);
            button->SetAttribute("icon", sorted ? (reverse_ ? "down" : "up") : "none");
        }
    }

    /**
     * @brief Bind only realized rows after a selection, cursor, or palette update.
     */
    void RefreshRows() {
        static_cast<void>(Find<ListView>("entries")->RefreshItems(0, model_.Count()));
    }

    /**
     * @brief Update the status line and the action's descriptive selection count.
     */
    void UpdateSelection() {
        auto count = std::to_string(model_.Count());
        count += chinese_ ? " 项" : model_.Count() == 1 ? " item" : " items";
        std::string selected;
        if (!selection_.empty()) {
            const auto amount = std::to_string(selection_.size());
            selected          = chinese_ ? "已选择 " + amount + " 项" : amount + " selected";
            if (!Multi()) {
                count += "  ·  " + selected;
            }
        }
        if (reading_) {
            Status(kLoading);
        } else {
            Status(count);
        }
        if (Multi()) {
            Find<Label>("selection-summary")
                ->SetText(
                    selection_.empty() ? Text("Select one or more files")
                                       : std::string_view(selected));
        } else if (Folders()) {
            Find<Label>("selection-summary")
                ->SetText(
                    selection_.empty() ? std::string(Text("Use current folder"))
                                       : PickerPathText(*selection_.begin()));
        }
        UpdatePreview();
        const bool hasTarget = Folders() || !selection_.empty() ||
                               (!Multi() && !Find<TextField>("filename")->GetText().empty());
        const auto confirm = Find<Button>("confirm");
        const bool enabled = !reading_ && !model_.Directory().empty() && hasTarget;
        if (confirm->IsEnabled() != enabled) {
            confirm->SetEnabled(enabled);
        }
    }

    /**
     * @brief Cache at most 64 small rasters per snapshot, including failed lookups.
     * @param name Name used for lookup.
     * @param image Image available to the renderer.
     */
    void RememberMiniature(FS::path name, sk_sp<SkImage> image) {
        if (miniatures_.size() == 64) {
            miniatures_.pop_back();
        }
        miniatures_.emplace_front(std::move(name), std::move(image));
    }

    /**
     * @brief One outstanding read. On completion consult the current rows, never a stale queue.
     * @param row Zero-based row position.
     */
    void BindMiniature(Detail::FilePickerRow& row) {
        const auto index = row.PendingThumbnail();
        if (!index || *index >= model_.Count() || finished_) {
            return;
        }
        const auto& name = model_.At(*index).filename_;
        for (const auto& [cached, image] : miniatures_) {
            if (cached == name) {
                row.SetThumbnail(image);
                return;
            }
        }
        if (miniature_busy_) {
            return;
        }
        const auto path = model_.Directory() / name;
        if (!origin_) {
            /*
             * Detached, synchronous content has no UI task runner to receive a reply.
             */
            auto thumb = ReadPickerThumbnail(path, true);
            RememberMiniature(name, thumb.image_);
            row.SetThumbnail(std::move(thumb.image_));
            return;
        }
        auto* worker = GetFilePickerWorker();
        if (!worker) {
            return;
        }
        auto job = Common::PostTaskAndReplyWithResult<PickerThumbnail, PickerThumbnail>(
            worker->GetTaskRunner(),
            *origin_,
            Common::OnceCallback<PickerThumbnail()>(
                [path] { return ReadPickerThumbnail(path, true); }),
            Common::OnceCallback<void(PickerThumbnail)>(
                [owner = weak_from_this(), name, snapshot = snapshot_](PickerThumbnail thumb) {
                    auto state = owner.lock();
                    if (!state || state->finished_ || state->snapshot_ != snapshot) {
                        return;
                    }
                    state->miniature_busy_ = false;
                    state->RememberMiniature(name, std::move(thumb.image_));
                    if (const auto list = state->Find<ListView>("entries")) {
                        for (const auto& item : list->GetChildren()) {
                            if (auto* visible = dynamic_cast<Detail::FilePickerRow*>(item.get())) {
                                state->BindMiniature(*visible);
                            }
                        }
                    }
                }));
        if (job) {
            miniature_busy_   = true;
            miniature_ticket_ = std::move(job.GetValue());
        }
    }

    /**
     * @brief Publish a preview only while its selection still belongs to this session.
     * @param path File path or resource identifier.
     * @param thumbnail Thumbnail.
     */
    void ShowThumbnail(const FS::path& path, PickerThumbnail thumbnail) {
        if (finished_ || path != preview_path_ || !thumbnail.image_) {
            return;
        }
        const auto size = thumbnail.dimensions_;

        /*
         * Preserve the inspector's geometry when the asynchronous image arrives.
         */
        preview_art_->SetPhoto(std::move(thumbnail.image_));
        Find<Label>("dimensions-value")
            ->SetText(std::to_string(size.width()) + " × " + std::to_string(size.height()));
        Find<Element>("preview-dimensions")->SetVisible(true);
    }

    /**
     * @brief Resolve metadata immediately and decode an image after selection.
     */
    void UpdatePreview() {
        const auto path = selection_.size() == 1 && Find<Element>("preview-pane")->IsVisible()
                              ? model_.Directory() / *selection_.begin()
                              : FS::path{};
        if (path.empty()) {
            const bool multiple = selection_.size() > 1;
            preview_art_->SetSymbol(
                multiple ? Detail::PickerSymbol::MULTIPLE : Detail::PickerSymbol::BROWSE);
            const auto message = Find<Label>("preview-empty");
            message->SetText(
                multiple ? Find<Label>("selection-summary")->GetText()
                         : Text("Select a file to see its details"));
        }
        if (path == preview_path_) {
            return;
        }
        preview_path_         = path;
        const auto generation = ++preview_generation_;
        preview_ticket_.Cancel();
        Find<Element>("preview-details")->SetVisible(!path.empty());
        Find<Element>("preview-empty")->SetVisible(path.empty());
        Find<Element>("preview-dimensions")->SetVisible(false);
        if (path.empty()) {
            return;
        }
        const auto* focused = cursor_ && *cursor_ < model_.Count() ? &model_.At(*cursor_) : nullptr;
        const auto* entry   = focused && focused->filename_ == path.filename()
                                  ? focused
                                  : model_.Find(path.filename());
        if (!entry) {
            return;
        }
        const auto symbol = Detail::PickerEntrySymbol(*entry);
        preview_art_->SetSymbol(symbol);
        const auto kind = entry->directory_ ? std::string_view{} : Detail::PickerImageKind(path);
        Find<Label>("preview-name")->SetText(entry->name_);
        Find<Label>("preview-kind")
            ->SetText(
                kind.empty() ? std::string(Text(Detail::PickerSymbolName(symbol)))
                             : std::string(kind) + std::string(Text(" image")));
        Find<Element>("preview-size")->SetVisible(entry->bytes_.has_value());
        Find<Label>("size-value")->SetText(Detail::SizeText(entry->bytes_));
        Find<Element>("preview-modified")->SetVisible(entry->modified_.has_value());
        Find<Label>("modified-value")->SetText(Detail::ModifiedText(entry->modified_, chinese_));
        if (entry->directory_ || kind.empty()) {
            return;
        }
        if (!origin_) {
            ShowThumbnail(path, ReadPickerThumbnail(path));
            return;
        }
        if (auto* worker = GetFilePickerWorker()) {
            auto job = Common::PostTaskAndReplyWithResult<PickerThumbnail, PickerThumbnail>(
                worker->GetTaskRunner(),
                *origin_,
                Common::OnceCallback<PickerThumbnail()>(
                    [path] { return ReadPickerThumbnail(path); }),
                Common::OnceCallback<void(PickerThumbnail)>(
                    [owner = weak_from_this(), path, generation](PickerThumbnail thumb) {
                        if (const auto state = owner.lock();
                            state && state->preview_generation_ == generation) {
                            state->ShowThumbnail(path, std::move(thumb));
                        }
                    }));
            if (job) {
                preview_ticket_ = std::move(job.GetValue());
            }
        }
    }

    /**
     * @brief Apply selection to a projected row and preserve the footer name when browsing
     * folders.
     * @param index Zero-based position in the collection.
     * @param action Action to perform.
     */
    void Select(std::size_t index, SelectionAction action) {
        if (finished_ || reading_ || index >= model_.Count()) {
            return;
        }
        const auto& entry = model_.At(index);
        cursor_           = index;
        ClearOverwrite();
        if (Multi()) {
            if (action == SelectionAction::REPLACE) {
                selection_.clear();
                if (!entry.directory_) {
                    selection_.insert(entry.filename_);
                }
                anchor_ = index;
            } else if (action == SelectionAction::TOGGLE && !entry.directory_) {
                if (selection_.erase(entry.filename_) == 0) {
                    selection_.insert(entry.filename_);
                }
                anchor_ = index;
            } else if (action == SelectionAction::EXTEND) {
                selection_.clear();
                const auto from = anchor_.value_or(index);
                anchor_         = from;
                for (auto row = std::min(from, index); row <= std::max(from, index); ++row) {
                    if (const auto& candidate = model_.At(row); !candidate.directory_) {
                        selection_.insert(candidate.filename_);
                    }
                }
            }
        } else {
            selection_.clear();
            selection_.insert(entry.filename_);
            if (!Folders() && (!entry.directory_ || !Save())) {
                static_cast<void>(
                    Find<TextField>("filename")->SetText(entry.directory_ ? "" : entry.name_));
            }
        }
        RefreshRows();
        UpdateSelection();
    }

    /**
     * @brief Handle desktop range selection, toggling and double-click activation.
     * @param index Zero-based position in the collection.
     * @param extend Whether to retain the current selection anchor.
     * @param toggle Toggle.
     */
    void Click(std::size_t index, bool extend, bool toggle) {
        if (finished_ || reading_ || index >= model_.Count()) {
            return;
        }
        static_cast<void>(Find<ListView>("entries")->RequestFocus());
        if (Multi() && (extend || toggle)) {
            last_clicked_.clear();
            Select(index, extend ? SelectionAction::EXTEND : SelectionAction::TOGGLE);
            return;
        }
        const auto& entry = model_.At(index);
        const auto  now   = Window::Clock::now();
        if (last_clicked_ == entry.filename_ && now - click_time_ <= 450ms) {
            last_clicked_.clear();
            Activate(index);
            return;
        }
        last_clicked_ = entry.filename_;
        click_time_   = now;
        Select(index, SelectionAction::REPLACE);
    }

    /**
     * @brief Open a folder or activate a regular file according to the current mode.
     * @param index Zero-based position in the collection.
     */
    void Activate(std::size_t index) {
        if (finished_ || reading_ || index >= model_.Count()) {
            return;
        }
        const auto& entry = model_.At(index);
        if (entry.directory_) {
            static_cast<void>(Navigate(model_.Directory() / entry.filename_));
        } else {
            if (Multi()) {
                selection_.insert(entry.filename_);
            } else if (Save() && replace_ == model_.Directory() / entry.filename_) {
                Confirm(false);
                return;
            } else {
                Select(index, SelectionAction::REPLACE);
            }
            Confirm(!Save());
        }
    }

    /**
     * @brief Remove the active file name filter.
     */
    void ClearQuery() {
        const auto field = Find<TextField>("query");
        static_cast<void>(field->SetText({}));
        Project();
        static_cast<void>(field->RequestFocus());
    }

    /**
     * @brief Keep keyboard actions local to the list, with Escape available from any control.
     * @param event Input or control event being dispatched.
     */
    void Keyboard(ViewEvent& event) {
        const auto* command = std::get_if<TextCommand>(&event.GetValue());
        if (!command) {
            return;
        }
        const bool search = event.GetTarget().GetId() == "query";
        if (auto* input = dynamic_cast<TextField*>(&event.GetTarget());
            input && input->HasMarkedText()) {
            return;
        }
        if (*command == TextCommand::ESCAPE) {
            event.PreventDefault();
            if (auto filter = Find<ComboBox>("filter"); filter->IsOpen()) {
                filter->CloseOptions();
            } else if (folder_form_) {
                ShowFolderForm(false);
            } else if (location_editing_) {
                RestoreLocation();
                static_cast<void>(Find<Button>("edit-path")->RequestFocus());
            } else if (
                (search || event.GetTarget().GetId() == "entries") &&
                !Find<TextField>("query")->GetText().empty()) {
                ClearQuery();
            } else if (replace_) {
                ClearOverwrite();
                UpdateSelection();
            } else {
                Complete(std::nullopt);
            }
            return;
        }
        if (reading_) {
            return;
        }
        auto list = Find<ListView>("entries");
        if (&event.GetTarget() == list.get() && *command == TextCommand::LEFT) {
            event.PreventDefault();
            GoParent();
            return;
        }
        if (model_.Count() == 0) {
            return;
        }
        if (search && *command == TextCommand::DOWN) {
            event.PreventDefault();
            if (list->RequestFocus()) {
                list->ScrollTo(0);
                Select(0, SelectionAction::MOVE);
            }
            return;
        }
        if (&event.GetTarget() != list.get()) {
            return;
        }
        auto index = cursor_.value_or(0);
        switch (*command) {
        case TextCommand::UP:
            if (!index && !Find<TextField>("query")->GetText().empty()) {
                event.PreventDefault();
                static_cast<void>(Find<TextField>("query")->RequestFocus());
                return;
            }
            index -= index != 0;
            break;
        case TextCommand::DOWN:
            index = cursor_ ? std::min(index + 1, model_.Count() - 1) : 0;
            break;
        case TextCommand::HOME: index = 0; break;
        case TextCommand::END:  index = model_.Count() - 1; break;
        case TextCommand::RIGHT:
            if (cursor_ && model_.At(index).directory_) {
                event.PreventDefault();
                Activate(index);
            }
            return;
        case TextCommand::ACTIVATE:
            event.PreventDefault();
            if (Multi() && !model_.At(index).directory_) {
                Select(index, SelectionAction::TOGGLE);
            } else {
                Activate(index);
            }
            return;
        case TextCommand::ENTER:
            event.PreventDefault();
            if (Multi() && !model_.At(index).directory_ && !selection_.empty()) {
                Confirm();
            } else {
                Activate(index);
            }
            return;
        default: return;
        }
        event.PreventDefault();
        Select(index, SelectionAction::MOVE);
        Reveal(*list, index);
    }

    /**
     * @brief Scroll only as far as necessary to see the active row.
     * @param list List.
     * @param index Zero-based position in the collection.
     */
    static void Reveal(ListView& list, std::size_t index) {
        const auto top    = static_cast<double>(index) * Detail::kPickerRowHeight;
        const auto offset = list.GetScrollOffset();
        if (top < offset) {
            list.ScrollTo(top);
        } else if (top + Detail::kPickerRowHeight > offset + list.GetBounds().height()) {
            list.ScrollTo(top + Detail::kPickerRowHeight - list.GetBounds().height());
        }
    }

    /**
     * @brief Translate a user-entered absolute or relative path into the current directory.
     * @param text Text supplied by the caller.
     * @return Native path resolved against the current directory.
     */
    FS::path ResolvePath(std::string_view text) const {
        if (text.empty() || text.find('\0') != std::string_view::npos) {
            return {};
        }
        auto path = PickerPath(text);
        if (path.is_absolute()) {
            return path;
        }

        /*
         * Drive-relative Windows names are ambiguous outside the process's per-drive CWD.
         */
        if (path.empty() || path.has_root_name()) {
            return {};
        }
        return model_.Directory() / path;
    }

    /**
     * @brief Verify that the caller can use the selected path in this picker mode.
     * @param immediateFile Immediate file.
     */
    void Confirm(bool immediateFile = false) {
        namespace fs = std::filesystem;
        if (reading_ || model_.Directory().empty()) {
            return;
        }
        if (Multi()) {
            std::vector<fs::path> result;
            for (std::size_t index = 0; index < model_.Count(); ++index) {
                const auto& entry = model_.At(index);
                if (selection_.contains(entry.filename_)) {
                    auto            path = model_.Directory() / entry.filename_;
                    std::error_code error;
                    if (!fs::is_regular_file(path, error) || !AllowsFile(path)) {
                        Status(kFileRequired, true);
                        return;
                    }
                    result.push_back(std::move(path));
                }
            }
            if (!result.empty()) {
                Complete(std::move(result));
            }
            return;
        }
        auto path = Folders() ? (selection_.empty() ? model_.Directory()
                                                    : model_.Directory() / *selection_.begin())
                              : ResolvePath(Find<TextField>("filename")->GetText());
        if (path.empty() && !Save() && !selection_.empty()) {
            path = model_.Directory() / *selection_.begin();
        }
        if (path.empty()) {
            Status(kInvalidName, true);
            return;
        }
        std::error_code error;
        if (fs::is_directory(path, error)) {
            if (Folders()) {
                auto directory = fs::canonical(path, error);
                if (!error) {
                    Complete(std::vector<fs::path>{std::move(directory)});
                    return;
                }
            } else if (!immediateFile) {
                static_cast<void>(Navigate(path));
                return;
            }
        }
        if (Folders()) {
            Status(kPathUnavailable, true);
            return;
        }
        if (Save()) {
            ConfirmSave(std::move(path));
            return;
        }
        if (!fs::is_regular_file(path, error)) {
            Status(kFileRequired, true);
            return;
        }
        if (!AllowsFile(path)) {
            Status(kWrongFileType, true);
            return;
        }
        Complete(std::vector<fs::path>{std::move(path)});
    }

    /**
     * @brief Validate a save destination and require deliberate confirmation before replacing.
     * @param path File path or resource identifier.
     */
    void ConfirmSave(FS::path path) {
        const auto leaf = path.filename();
        if (!Detail::IsPickerLeaf(leaf)) {
            Status(kInvalidName, true);
            return;
        }
        if (!path.has_extension()) {
            const auto  filter   = Filter();
            const auto& suffixes = filter && filter->extensions_.size() == 1 ? filter->extensions_
                                                                             : options_.extensions_;
            if (suffixes.size() == 1) {
                auto suffix = suffixes.front();
                if (suffix.starts_with('*')) {
                    suffix.erase(0, 1);
                }
                if (!suffix.empty()) {
                    if (!suffix.starts_with('.')) {
                        suffix.insert(0, 1, '.');
                    }
                    if (suffix.find_first_of("/\\") == std::string::npos) {
                        path += PickerPath(suffix);
                    }
                }
            }
        }
        if (!Detail::IsPickerLeaf(path.filename())) {
            Status(kInvalidName, true);
            return;
        }
        if (!AllowsFile(path)) {
            Status(kWrongFileType, true);
            return;
        }
        std::error_code error;
        if (!FS::is_directory(path.parent_path(), error)) {
            Status(kPathUnavailable, true);
            return;
        }
        const auto status = FS::status(path, error);
        if (error && error != std::errc::no_such_file_or_directory) {
            Status(kFileRequired, true);
            return;
        }
        if (FS::exists(status)) {
            if (!FS::is_regular_file(status)) {
                Status(kFileRequired, true);
                return;
            }
            if (replace_ != path) {
                replace_ = path;
                Find<Button>("confirm")->SetText(Text(kReplace));
                Status(kConfirmReplace, true);
                return;
            }
        } else if (FS::is_symlink(FS::symlink_status(path, error))) {
            /*
             * A dangling symbolic link must not be presented as an unused destination.
             */
            Status(kFileRequired, true);
            return;
        }
        Complete(std::vector<FS::path>{std::move(path)});
    }

    /**
     * @brief Clear the second-step overwrite prompt after any unrelated change.
     */
    void ClearOverwrite() {
        if (replace_) {
            replace_.reset();
            Find<Button>("confirm")->SetText(Text(PrimaryText()));
        }
    }

    /**
     * @brief Publish a status or recoverable filesystem error.
     * @param text Text supplied by the caller.
     * @param needsAttention Needs attention.
     */
    void Status(std::string_view text, bool needsAttention = false) {
        status_needs_attention_ = needsAttention;
        Find<Label>("status")->SetText(Text(text));

        /*
         * Keep recoverable errors readable even at the minimum dialog width.
         */
        Find<Element>("hidden")->SetVisible(!needsAttention);
        ApplyStatusTone();
    }

    /**
     * @brief Distinguish a recoverable error or overwrite prompt from item counts.
     */
    void ApplyStatusTone() {
        const auto paint =
            theme_->GetTheme().Resolve(status_needs_attention_ ? "@color/error" : "@color/muted");
        if (paint) {
            Find<Label>("status")->SetAttribute("text-color", *paint);
        }
    }

    /**
     * @brief Open or dismiss the inline new-folder form.
     * @param show Show.
     */
    void ShowFolderForm(bool show) {
        folder_form_ = show;
        Find<Element>("folder-form")->SetVisible(show);
        auto field = Find<TextField>("folder-name");
        static_cast<void>(field->SetText({}));
        if (show) {
            /*
             * Lay out the previously hidden field before requesting focus.
             */
            if (const auto root = root_.lock()) {
                root->Layout(SkSize::Make(root->GetBounds().width(), root->GetBounds().height()));
            }
            static_cast<void>(field->RequestFocus());
        }
    }

    /**
     * @brief Explicitly create a single child folder under the visible directory.
     */
    void CreateFolder() {
        const auto name = Find<TextField>("folder-name")->GetText();
        const auto leaf = PickerPath(name);
        if (reading_) {
            return;
        }
        if (model_.Directory().empty() || name.find('\0') != std::string::npos ||
            !Detail::IsPickerLeaf(leaf)) {
            Status(kInvalidName, true);
            return;
        }
        const auto      path = model_.Directory() / leaf;
        std::error_code error;
        if (!FS::create_directory(path, error)) {
            Status(kCreateFailed, true);
            return;
        }
        ShowFolderForm(false);
        static_cast<void>(Navigate(path));
    }

    /**
     * @brief Navigate up one directory without manufacturing a parent above the root.
     */
    void GoParent() {
        if (model_.Directory().has_relative_path()) {
            static_cast<void>(Navigate(model_.Directory().parent_path()));
        }
    }

    /**
     * @brief Populate common places from available system folders and visible volume roots.
     */
    void RebuildLocations() {
        shortcuts_.clear();
        ClearChildren(*Find<ElementGroup>("locations"));
        ClearChildren(*Find<ElementGroup>("volumes"));
        constexpr auto icons = std::to_array<std::pair<std::string_view, std::string_view>>({
            {  "Desktop",   "desktop"},
            {"Documents", "documents"},
            {"Downloads", "downloads"},
            {     "Home",      "home"},
        });
        for (const auto& [name, path] : Detail::PickerUserDirectories()) {
            const auto it =
                std::ranges::find_if(icons, [&](const auto& icon) { return icon.first == name; });
            AddPlace("locations", path, Text(name), it == icons.end() ? "folder" : it->second);
        }
#if defined(_WIN32)
        const auto drives = GetLogicalDrives();
        for (unsigned index = 0; index < 26; ++index) {
            if ((drives & (1u << index)) != 0) {
                const std::wstring label{static_cast<wchar_t>(L'A' + index), L':', L'\\'};
                const FS::path     drive(label);
                AddPlace("volumes", drive, PickerPathText(drive), "disk");
            }
        }
#else
        AddPlace("volumes", FS::path("/"), Text("Filesystem"), "disk");
#if defined(__APPLE__)
        std::error_code              error;
        const FS::directory_iterator end;
        for (FS::directory_iterator disk("/Volumes", error); !error && disk != end;
             disk.increment(error)) {
            AddPlace("volumes", disk->path(), PickerPathText(disk->path().filename()), "disk");
        }
#endif
#endif
        const auto count = Find<ElementGroup>("volumes")->GetChildren().size();
        Find<Element>("volumes-section")->SetVisible(count > 0);
    }

    /**
     * @brief Add a directory shortcut without probing filesystems from the UI thread.
     * @param group Group.
     * @param path File path or resource identifier.
     * @param label Label.
     * @param icon Icon.
     */
    void AddPlace(
        std::string_view group,
        const FS::path&  path,
        std::string_view label,
        std::string_view icon = "folder") {
        if (path.empty()) {
            return;
        }
        auto button = MakeButton(Detail::kPickerPlace);
        if (!button) {
            return;
        }
        SetIcon(*button, icon, "@color/glyph");
        button->SetText(label);
        button->SetTextEllipsis(true);
        button->SetAttribute("accessibility-label", PickerPathText(path));
        shortcuts_.push_back({button, path, icon, group});
        button->SetOnClick([owner = weak_from_this(), path] {
            if (const auto state = owner.lock()) {
                state->Navigate(path);
            }
        });
        Find<ElementGroup>(group)->AddChild(button);
    }

    /**
     * @brief Highlight only the closest visible ancestor, even with nested bookmarks.
     */
    void UpdateShortcutSelection() {
        const auto& directory = model_.Directory();
        const bool  recent    = Find<Element>("recent")->IsVisible();
        Shortcut*   selected  = nullptr;
        for (auto& item : shortcuts_) {
            if (item.group_ == "recent" && !recent) {
                continue;
            }
            if (selected && item.path_.native().size() <= selected->path_.native().size() &&
                !(selected->group_ == "recent" && item.path_ == selected->path_)) {
                continue;
            }
            if (std::ranges::mismatch(item.path_, directory).in1 == item.path_.end()) {
                selected = &item;
            }
        }
        const auto& theme = theme_->GetTheme();
        for (auto& item : shortcuts_) {
            const bool active = selected == &item;
            if (active == item.active_) {
                continue;
            }
            item.active_ = active;
            if (const auto button = item.button_.lock()) {
                SetIcon(*button, item.icon_, active ? "@color/mark" : "@color/glyph");
                button->SetAttribute(
                    "button-color",
                    active ? theme.Resolve("@color/place").value_or("#252525") : "transparent");
                button->SetAttribute(
                    "text-color",
                    theme.Resolve(active ? "@color/mark" : "@color/ink").value_or("#808080"));
                button->SetAttribute("font-weight", active ? "600" : "400");
            }
        }
    }

    /**
     * @brief Keep the existing shortcut buttons when navigation only changes the selection.
     */
    void RebuildPlaces() {
        const auto show = [&](std::string_view id, const auto& paths) {
            const auto matches = [id](const Shortcut& item) { return item.group_ == id; };
            auto       items   = shortcuts_ | std::views::filter(matches);
            if (std::ranges::equal(items, paths, {}, &Shortcut::path_)) {
                return;
            }
            std::erase_if(shortcuts_, matches);
            ClearChildren(*Find<ElementGroup>(id));
            for (const auto& path : paths) {
                AddPlace(id, path, PickerPathText(path.has_filename() ? path.filename() : path));
            }
        };
        show("bookmarks", places_->bookmarks_);
        show("recent", places_->recent_);
        UpdateShortcutSelection();
        Find<Element>("no-recent")
            ->SetVisible(places_->recent_.empty() && Find<Element>("recent")->IsVisible());
        const bool empty = places_->bookmarks_.empty();
        Find<Element>("bookmarks-label")->SetVisible(!empty);
        auto bookmark = Find<Button>("bookmark");
        bookmark->SetEnabled(!model_.Directory().empty());
        bookmark->SetAttribute("width", empty ? "100%" : "26");
        bookmark->SetAttribute("height", empty ? "30" : "26");
        bookmark->SetAttribute("padding-horizontal", empty ? "10" : "0");
        bookmark->SetAttribute("icon-gap", "8");
        bookmark->SetAttribute("font-size", "12");
        bookmark->SetAttribute("text-align", empty ? "left" : "center");
        bookmark->SetText(empty ? Text("Pin this folder") : "");
        const bool exists =
            std::ranges::find(places_->bookmarks_, model_.Directory()) != places_->bookmarks_.end();
        SetIcon(
            *bookmark,
            empty    ? "star"
            : exists ? "minus"
                     : "plus",
            empty ? "@color/mark" : "@color/muted");
        bookmark->SetAttribute(
            "accessibility-label", Text(exists ? "Remove bookmark" : "Bookmark this folder"));
    }

    /**
     * @brief Toggle the current folder as a bookmark.
     */
    void ToggleBookmark() {
        if (model_.Directory().empty()) {
            return;
        }
        if (std::erase(places_->bookmarks_, model_.Directory()) == 0) {
            places_->bookmarks_.push_back(model_.Directory());
        }
        RebuildPlaces();
    }

    /**
     * @brief Run a completed result once and update recent destinations.
     * @param result Receives the result of the operation.
     */
    void Complete(FilePickerWindow::Result result) {
        if (finished_) {
            return;
        }
        finished_ = true;
        StopRead();
        miniature_ticket_.Cancel();
        preview_ticket_.Cancel();
        if (result && !result->empty()) {
            const auto directory = Folders() ? result->front() : result->front().parent_path();
            std::erase(places_->recent_, directory);
            places_->recent_.insert(places_->recent_.begin(), directory);
            if (places_->recent_.size() > kRecentLimit) {
                places_->recent_.resize(kRecentLimit);
            }
        }
        if (auto receiver = std::exchange(completed_, {})) {
            receiver(std::move(result));
        }
    }

    /**
     * @brief Apply an XML action raised by the browser's controls.
     * @param action Action to perform.
     * @param event Input or control event being dispatched.
     */
    void Handle(std::string_view action, ViewEvent& event) {
        if (finished_) {
            return;
        }
        if (event.GetType() == kKeys) {
            /*
             * An IME confirmation belongs to the editor, never to a file or folder action.
             */
            if (auto* input = dynamic_cast<TextField*>(&event.GetTarget());
                input && input->HasMarkedText()) {
                return;
            }
            const auto command = std::get_if<TextCommand>(&event.GetValue());
            if (!command || *command != TextCommand::ENTER) {
                return;
            }
            event.PreventDefault();
        }
        if (action == "location") {
            static_cast<void>(Navigate(ResolvePath(Find<TextField>("location")->GetText())));
        } else if (action == "edit-path") {
            SetLocationEditing(!location_editing_);
        } else if (action == "focus-query") {
            static_cast<void>(Find<TextField>("query")->RequestFocus());
        } else if (action == "clear-query") {
            ClearQuery();
        } else if (action == "toggle-preview") {
            show_preview_ = !show_preview_;
            UpdatePreviewButton();
            UpdatePreview();
        } else if (action == "recent-toggle") {
            auto recent = Find<Element>("recent");
            recent->SetVisible(!recent->IsVisible());
            UpdateShortcutSelection();
            Find<Element>("no-recent")->SetVisible(recent->IsVisible() && places_->recent_.empty());
        } else if (action == "back" && history_index_ > 0) {
            static_cast<void>(Navigate(history_[history_index_ - 1], history_index_ - 1));
        } else if (action == "forward" && history_index_ + 1 < history_.size()) {
            static_cast<void>(Navigate(history_[history_index_ + 1], history_index_ + 1));
        } else if (action == "parent") {
            GoParent();
        } else if (action == "reload") {
            static_cast<void>(Navigate(model_.Directory(), {}, true));
        } else if (action == "new-folder") {
            ShowFolderForm(true);
        } else if (action == "hide-folder-form") {
            ShowFolderForm(false);
        } else if (action == "create-folder") {
            CreateFolder();
        } else if (action == "bookmark") {
            ToggleBookmark();
        } else if (action == "query" || action == "hidden") {
            Project();
        } else if (action == "sort-name") {
            Sort(PickerSort::NAME);
        } else if (action == "sort-date") {
            Sort(PickerSort::MODIFIED);
        } else if (action == "sort-size") {
            Sort(PickerSort::SIZE);
        } else if (action == "filename") {
            ClearOverwrite();
            selection_.clear();
            RefreshRows();
            UpdateSelection();
        } else if (action == "confirm") {
            Confirm();
        } else if (action == "cancel") {
            Complete(std::nullopt);
        }
    }

    /**
     * @brief Caller-supplied launch configuration.
     */
    FilePickerOptions options_;

    /**
     * @brief Handler retained until dismissal.
     */
    FilePickerWindow::Completion completed_;

    /**
     * @brief Bookmarks and recent destinations.
     */
    std::shared_ptr<FilePickerPlaces> places_;

    /**
     * @brief Sidebar buttons use static icon and group identifiers from the picker layout.
     */
    struct Shortcut {
        /**
         * @brief Weak reference to the button so the file picker window does not extend its
         * lifetime.
         */
        std::weak_ptr<Button> button_;

        /**
         * @brief Path retained for subsequent lookup or drawing.
         */
        FS::path path_;

        /**
         * @brief Icon drawn next to the corresponding label.
         */
        std::string_view icon_;

        /**
         * @brief Container for related navigation controls.
         */
        std::string_view group_;

        /**
         * @brief Whether this entry represents the current directory.
         */
        bool active_ = false;
    };

    /**
     * @brief Navigation entries for commonly used folders.
     */
    std::vector<Shortcut> shortcuts_;

    /**
     * @brief Native UI sequence receiving filesystem snapshots.
     */
    std::optional<Common::SequencedTaskRunner> origin_;

    /**
     * @brief Platform responsible for caption input, or automatic for embedded previews.
     */
    BackendKind backend_;

    /**
     * @brief Cancellation signal shared across the scan and its UI reply.
     */
    std::stop_source read_stop_;

    /**
     * @brief Ticket for discarding a read before the worker claims it.
     */
    Common::TaskTicket read_ticket_;

    /**
     * @brief Whether a pending read owns the next directory update.
     */
    bool reading_ = false;

    /**
     * @brief True when displaying Simplified Chinese captions.
     */
    bool chinese_ = false;

    /**
     * @brief True when the dark appearance palette is in use.
     */
    bool dark_ = false;

    /**
     * @brief Whether the editable path field is displayed instead of breadcrumbs.
     */
    bool location_editing_ = false;

    /**
     * @brief Frame whose embedded text field owns keyboard focus.
     */
    std::string_view focused_field_frame_;

    /**
     * @brief True when the status line shows a recovery or confirmation message.
     */
    bool status_needs_attention_ = false;

    /**
     * @brief Preserve the requested inspector state while a filter temporarily hides all rows.
     */
    bool show_preview_ = true;

    /**
     * @brief Shared caption art retained while the file picker window needs it.
     */
    std::shared_ptr<Detail::PickerArt> caption_art_ = std::make_shared<Detail::PickerArt>();

    /**
     * @brief Shared preview art retained while the file picker window needs it.
     */
    std::shared_ptr<Detail::PickerArt> preview_art_ = std::make_shared<Detail::PickerArt>();

    /**
     * @brief Shared empty art retained while the file picker window needs it.
     */
    std::shared_ptr<Detail::PickerArt> empty_art_ = std::make_shared<Detail::PickerArt>();

    /**
     * @brief Last file whose preview was requested.
     */
    FS::path preview_path_;

    /**
     * @brief Only the UI sequence touches the current folder's thumbnail cache.
     */
    std::deque<std::pair<FS::path, sk_sp<SkImage>>> miniatures_;

    /**
     * @brief Request identity used to discard obsolete thumbnails.
     */
    Common::TaskTicket miniature_ticket_;

    /**
     * @brief Directory contents retained for asynchronous operations.
     */
    std::uint64_t snapshot_ = 0;

    /**
     * @brief Whether a thumbnail request is in flight.
     */
    bool miniature_busy_ = false;

    /**
     * @brief Allows a replaced preview request to be discarded before decoding.
     */
    Common::TaskTicket preview_ticket_;

    /**
     * @brief Version of the currently selected thumbnail, including repeated selections.
     */
    std::uint64_t preview_generation_ = 0;

    /**
     * @brief Theme session shared by the root and shortcut buttons.
     */
    std::shared_ptr<ThemeSession> theme_;

    /**
     * @brief Attached content, held weakly to avoid a callback cycle.
     */
    std::weak_ptr<ElementGroup> root_;

    /**
     * @brief Current directory data and its visible rows.
     */
    Detail::FilePickerModel model_;

    /**
     * @brief Successful navigation history.
     */
    std::vector<FS::path> history_;

    /**
     * @brief Active position in the history.
     */
    std::size_t history_index_ = 0;

    /**
     * @brief Selected filenames relative to the current directory.
     */
    std::set<FS::path> selection_;

    /**
     * @brief Keyboard cursor within the projection.
     */
    std::optional<std::size_t> cursor_;

    /**
     * @brief Starting row for contiguous multi-selection.
     */
    std::optional<std::size_t> anchor_;

    /**
     * @brief Candidate awaiting the second overwrite confirmation.
     */
    std::optional<FS::path> replace_;

    /**
     * @brief Name used to recognize consecutive clicks.
     */
    FS::path last_clicked_;

    /**
     * @brief Previous primary click time.
     */
    Window::Clock::time_point click_time_{};

    /**
     * @brief Active details column.
     */
    PickerSort sort_ = PickerSort::NAME;

    /**
     * @brief Whether the active column sorts in descending order.
     */
    bool reverse_ = false;

    /**
     * @brief Whether the inline create-folder form is open.
     */
    bool folder_form_ = false;

    /**
     * @brief Preserve an initial filename through the first projection update.
     */
    bool initial_name_ = true;

    /**
     * @brief Prevent more than one completion from the same dialog.
     */
    bool finished_ = false;
};

}

/**
 * @brief Build standalone browser content with a callable completion.
 * @param options Configuration for this request.
 * @param completed Completion handler for the request.
 * @param appearance Active system or application appearance.
 * @return Shared element group, or null if unavailable.
 */
std::shared_ptr<ElementGroup> FilePickerWindow::CreateContent(
    FilePickerOptions options,
    Completion        completed,
    WindowAppearance  appearance) {
    return std::make_shared<FilePickerContent>(std::move(options), std::move(completed), appearance)
        ->Build();
}

/**
 * @brief Use the shared dialog lifecycle to restore owner input before forwarding the result.
 * @param app Application responsible for dispatching window events.
 * @param options Configuration for this request.
 * @param completed Completion handler for the request.
 * @return Shared window, or null if unavailable.
 */
std::shared_ptr<Window>
FilePickerWindow::Open(Application& app, FilePickerOptions options, Completion completed) {
    /*
     * Explicit frameless, layered and utility windows keep their own decoration policy.
     */
    auto& frame = options.window_;
    if (frame.borderless_ || frame.layered_ || frame.tool_window_ || frame.hide_titlebar_buttons_) {
        frame.custom_title_bar_ = false;
    }
    if (options.dark_.has_value()) {
        frame.frame_dark_ = options.dark_;
    } else {
        options.dark_ = frame.frame_dark_;
    }
    auto windowOptions = frame;
    if (!windowOptions.owner_ || windowOptions.owner_->IsClosed()) {
        return {};
    }
    windowOptions.title_ = WindowTitle(options, UsesChinese(options));
    if (app.GetBackend() == BackendKind::WINDOWS) {
        /*
         * Retain a draggable title while the action row provides Cancel.
         */
        options.window_.borderless_ = true;
    }
    auto       result = std::make_shared<Result>();
    auto       native = std::make_shared<std::weak_ptr<Window>>();
    const auto state  = std::make_shared<FilePickerContent>(
        std::move(options),
        [result, native](Result selected) {
            if (const auto window = native->lock(); window && !window->IsClosed()) {
                *result = std::move(selected);
                window->Close();
            }
        },
        windowOptions.owner_->GetAppearance(),
        app.GetTaskRunner(),
        app.GetBackend());
    const auto content = state->Build();
    if (!content) {
        return {};
    }
    auto window =
        Dialog::Open(app, windowOptions, content, [result, receiver = std::move(completed)] {
            if (receiver) {
                receiver(std::move(*result));
            }
        });
    if (window) {
        *native = window;
        window->SetAppearanceCallback(
            [owner = std::weak_ptr(state), native](WindowAppearance appearance) {
                const auto host = native->lock();
                if (const auto model = owner.lock(); model && host) {
                    model->SetAppearance(
                        appearance,
                        host->GetBackdropState().effective_ != WindowBackdrop::NONE,
                        host->GetTitleBarButtonsBounds());
                }
            });
        const auto metrics = window->GetMetrics();
        content->Layout(
            SkSize::Make(
                metrics.pixel_width_ > 0 ? metrics.GetLogicalWidth() : windowOptions.width_,
                metrics.pixel_height_ > 0 ? metrics.GetLogicalHeight() : windowOptions.height_));
    }
    return window;
}

/**
 * @brief Open a modal picker that accepts one or more files of the specified types.
 * @param app Application owning the parent window.
 * @param owner Parent window whose input is blocked while the picker is open.
 * @param extensions Accepted suffixes. An empty list accepts any file type.
 * @param completed Called once on confirmation, cancel, Escape or window close.
 * @param directory Optional starting directory. Empty uses the working directory.
 * @return Open dialog, or null when the modal could not be opened.
 */
std::shared_ptr<Window> FilePickerWindow::OpenFiles(
    Application&             app,
    std::shared_ptr<Window>  owner,
    std::vector<std::string> extensions,
    Completion               completed,
    FS::path                 directory) {
    FilePickerOptions options;
    options.window_.owner_ = std::move(owner);
    options.mode_          = FilePickerMode::OPEN_FILES;
    options.extensions_    = std::move(extensions);
    options.directory_     = std::move(directory);
    return Open(app, std::move(options), std::move(completed));
}

}
