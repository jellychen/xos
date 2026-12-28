/**
 * @file gallery.h
 * @brief Declares the benchmark component workbench and its inspector.
 */

#ifndef NXR_BENCHMARK_UI_GALLERY_GALLERY_H
#define NXR_BENCHMARK_UI_GALLERY_GALLERY_H

#include "ui/view/views.h"
#include "ui/backend/window-appearance.h"

#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::UI {

class Application;
struct LayoutOptions;

namespace Sample {

struct ModelDemo;
struct CommandDemo;

/**
 * @brief Default logical width of the workbench viewport.
 */
inline constexpr int kGalleryWidth = 1120;

/**
 * @brief Default logical height of the workbench viewport.
 */
inline constexpr int kGalleryHeight = 680;

/**
 * @brief Owns the workbench tree and binds native sample actions to its inspector.
 */
class Gallery final {
public:

    /**
     * @brief Load the workbench and select its first specimen.
     * @param directory Gallery assets under the benchmark sample directory.
     * @param error Receives XML or setup diagnostics.
     * @return True when the shell and initial sample are available.
     */
    bool Load(const std::filesystem::path& directory, std::string& error);

    /**
     * @brief Select a component by its case-sensitive catalog name.
     * @param name Component title.
     * @param error Receives an unknown component or build diagnostic.
     * @return True when the named specimen is displayed.
     */
    bool SelectByName(std::string_view name, std::string& error);

    /**
     * @brief Select the gallery appearance without recreating any view.
     * @param dark Light or dark override, or empty to follow the window.
     * @return True when the palette could be applied.
     */
    bool SetAppearance(std::optional<bool> dark);
    [[nodiscard]] bool IsDark() const noexcept {
        return appearance_override_.value_or(system_appearance_.dark_);
    }

    /**
     * @brief Apply a variant from the Markdown specimen's local theme package.
     * @param variant Variant identifier from the sample manifest.
     * @param error Receives the load or validation failure.
     * @return True when the variant was selected.
     */
    bool SelectMarkdownThemeVariant(std::string_view variant, std::string& error);

    /**
     * @brief Build, resize and lay out every sample with both palettes.
     * @param error Receives the failed specimen and reason.
     * @return True when all specimens are usable under the shared layout contract.
     */
    bool Check(std::string& error);

    // Index zero restores live interaction. Indices 1..5 match the inspector.
    void PreviewState(std::size_t index);

    /**
     * @brief Open the theme menu from the keyboard and resize it while it is visible.
     * @param host Attached host after the first native layout.
     * @return True when the preview click and dropdown opening both ran.
     */
    bool BeginInteractionCheck(ElementHost& host);

    /**
     * @brief Open the selected dropdown or menu fixture for visual inspection.
     * @param host Attached view host after initial layout.
     * @return True when the popup opened.
     */
    bool OpenCurrentPopup(ElementHost& host);

    /** Shared starting directory and selection for the native picker and exported preview. */
    [[nodiscard]] FilePickerOptions PickerSample() const;

    /**
     * @brief Select an option and resize the preview through its native command path.
     * @param host Attached host after the first native layout.
     * @return True when the preview, theme, and resize callbacks all ran.
     */
    bool CheckInteraction(ElementHost& host);

    /**
     * @brief Verify the inspector's new dimensions reached the specimen on a subsequent frame.
     * @return True after the native layout reflects the smoke test's logical size.
     */
    [[nodiscard]] bool HasCheckedSize() const noexcept;

    /**
     * @brief Retain the desktop session for native overlay demonstrations.
     * @param app Application owned by the run loop.
     * @param window Live workbench window.
     */
    void BindWindow(Application& app, const std::shared_ptr<Window>& window);

    /**
     * @brief Retrieve the root for attaching the native host or taking a preview.
     * @return Owned workbench view tree.
     */
    [[nodiscard]] const std::shared_ptr<ElementGroup>& GetRoot() const noexcept;
    [[nodiscard]] std::shared_ptr<Bindings> GetBindings() const noexcept;

    /**
     * @brief Report final logical dimensions and the associated physical scale.
     * @param scale Physical pixels per logical unit.
     */
    void RefreshGeometry(float scale);

    /**
     * @brief Show the backend that actually rendered a native frame.
     * @param mode Render backend reported by the platform.
     */
    void RecordBackend(RenderMode mode);

private:

    /**
     * @brief Find a known inspector view by XML identity.
     * @tparam Type Required component type.
     * @param id Stable XML identity.
     * @return Owned view or null when loading an invalid fixture.
     */
    template <class Type>
    std::shared_ptr<Type> Find(std::string_view id) const;

    /**
     * @brief Rebuild the visible navigation index and reuse its row views.
     * @param query Case-insensitive name, category or alias fragment.
     */
    void Filter(std::string_view query);

    /**
     * @brief Replace the preview with one complete XML sample.
     * @param index Index into the unfiltered catalog.
     * @param resetSize Whether to discard the last override and use the specimen dimensions.
     * @param error Receives the component name and diagnostic on failure.
     * @return True when the selected sample was installed.
     */
    bool Select(std::size_t index, bool resetSize, std::string& error);

    /**
     * @brief Provide the selected theme, asset root and event callback to an XML build.
     * @return Build options whose borrowed theme lives as long as the workbench.
     */
    [[nodiscard]] LayoutOptions MakeOptions();

    /**
     * @brief Resolve a gallery palette resource for programmatically realized views.
     * @param resource Full color resource identifier.
     * @return Color for the current appearance.
     */
    [[nodiscard]] SkColor Color(std::string_view resource) const;

    /**
     * @brief Populate fixtures that need application data or custom Skia drawing.
     * @param target The sample's primary resizable element.
     * @param specimen Catalog entry whose data is being built.
     * @return True when the sample model was installed.
     */
    bool ConfigureSample(Element& root, Element& target, std::string_view specimen);

    /**
     * @brief Apply both width and height together and surface malformed settings.
     */
    void ApplySize();

    /**
     * @brief Run native or sample actions or log an ordinary semantic event.
     * @param action XML callback identity.
     * @param event Borrowed semantic event.
     */
    void Handle(std::string_view action, ViewEvent& event);

    /**
     * @brief Open the overlay fixture with the live host and log its result.
     * @param action Popup, dialog or message-box fixture.
     * @param anchor Trigger within the preview tree.
     * @return True when the overlay opened.
     */
    bool OpenOverlay(std::string_view action, Element& anchor);

    /**
     * @brief Append an event while keeping inspector memory and text layout bounded.
     * @param message Event name and optional human-readable value.
     */
    void Log(std::string message);

    /**
     * @brief Display newest events first in a bounded multiline label.
     */
    void UpdateLog();

    /**
     * @brief Folder used as the base of relative specimen assets.
     */
    std::filesystem::path directory_;

    /**
     * @brief Live palette shared by the workbench and its XML specimens.
     */
    std::shared_ptr<ThemeSession> theme_session_;
    std::shared_ptr<ModelDemo> demo_;
    std::shared_ptr<CommandDemo> commands_;
    SkColor fill_color_ = 0xFFED623F;

    /**
     * @brief Current inherited window appearance.
     */
    WindowAppearance system_appearance_;

    /**
     * @brief Root of the native gallery tree.
     */
    std::shared_ptr<ElementGroup> root_;

    /**
     * @brief Insertion point for the current preview inside the scrolling region.
     */
    std::shared_ptr<ElementGroup> stage_;

    /**
     * @brief Searchable virtual navigation list.
     */
    std::shared_ptr<ListView> navigation_;

    /**
     * @brief Measurement readout refreshed after native layout.
     */
    std::shared_ptr<Label> geometry_;

    /**
     * @brief Actual GPU or CPU submission mode.
     */
    std::shared_ptr<Label> renderer_;

    /**
     * @brief Current preview subtree mounted in the stage.
     */
    std::shared_ptr<Element> preview_;

    /**
     * @brief Primary component targeted by the size inspector.
     */
    std::shared_ptr<Element> target_;

    struct Workspace {
        std::string name = "Field notes";
        std::size_t renderer = 0;
        float scale = .5f;
        bool live = true;
        bool include = false;
        bool operator==(const Workspace&) const = default;
    };
    Workspace saved_;
    bool restoring_ = false;
    void UpdateWorkspace(std::string_view action);

    /**
     * @brief Navigation mapping from visible rows to catalog indexes.
     */
    std::vector<std::size_t> visible_;

    /**
     * @brief Most recent events, newest first.
     */
    std::deque<std::string> messages_;

    /**
     * @brief Last successfully applied width and height tokens.
     */
    std::optional<std::pair<std::string, std::string>> requested_size_;

    /**
     * @brief Most recently reported logical dimensions.
     */
    SkSize measured_ = SkSize::Make(-1, -1);

    /**
     * @brief Most recently reported display scale.
     */
    float measured_scale_ = 0;

    /**
     * @brief Index of the active specimen in the unfiltered catalog.
     */
    std::size_t selected_ = 0;

    /**
     * @brief Live desktop application borrowed for sample modal windows.
     */
    Application* app_ = nullptr;

    /**
     * @brief Native owner of the workbench dialogs.
     */
    std::shared_ptr<Window> window_;

    /**
     * @brief Last native renderer, reused by the workbench dialog samples.
     */
    RenderMode render_mode_ = RenderMode::GPU;

    /**
     * @brief User override for the palette, or empty to follow the desktop.
     */
    std::optional<bool> appearance_override_;

    /**
     * @brief Running state of the controllable activity-indicator fixture.
     */
    bool indicator_running_ = true;
};

}
}

#endif
