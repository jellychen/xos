/**
 * @file main.cc
 * @brief Tests the native controls, profile database and real version boundaries.
 */

#include "test-window.h"
#include "mounted.h"
#include <components/ui/view/controller/basic/combo-box.h>
#include <components/ui/view/controller/basic/svg.h>
#include <components/ui/view/controller/container/list-view.h>
#include <app/pocket-folder/biz/storage/entries.h>
#include <app/pocket-folder/biz/storage/cache-policy.h>
#include <components/ui/backend/frame-submission.h>
#include <app/pocket-folder/biz/storage/preview.h>
#include <app/pocket-folder/interaction/shared/preview-image.h>
#ifdef __APPLE__
#include <app/pocket-folder/interaction/main/pages.h>
#include <components/ui/view/controller/basic/slider.h>
#include <components/ui/view/controller/ext/markdown-view.h>
#include <app/pocket-folder/interaction/main/sliding-pane.h>
#include <cstring>
#include <app/pocket-folder/interaction/dialog/modal.h>
#include "native-window.h"
#include <ImageIO/ImageIO.h>
#include <sys/mount.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#endif
#include <app/pocket-folder/interaction/shared/hairline.h>
#include <app/pocket-folder/interaction/shared/workspace-art.h>
#include <app/pocket-folder/interaction/shared/version-rail.h>
#include <components/ui/view/controller/basic/scroll-bar.h>
#include <components/ui/backend/key-event.h>
#include <thread>
#include <algorithm>
#include <app/pocket-folder/biz/history/version-log.h>
#include <app/pocket-folder/biz/history/restore.h>
#include <app/pocket-folder/biz/history/retention.h>
#include <app/pocket-folder/biz/settings/files.h>
#include <app/pocket-folder/biz/settings/preferences.h>
#include <app/pocket-folder/biz/license/license.h>
#include <app/pocket-folder/biz/storage/disk.h>
#include <app/pocket-folder/interaction/shared/virtual-list.h>
#include <app/pocket-folder/interaction/files/file-row.h>
#include <app/pocket-folder/interaction/files/file-icon.h>
#include <app/pocket-folder/platform/indicator.h>
#include <components/seal/signed-string.h>
#include <include/core/SkSurface.h>
#include <include/core/SkCanvas.h>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <fstream>

namespace {
using namespace XOS;
using namespace XOS::PocketFolder;

/**
 * @brief Report a failed test expression with its exact location.
 * @param value Expected invariant.
 * @param line Line of failure.
 */
void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "PocketFolder failure at line %d\n", line);
        std::abort();
    }
}

#define EXPECT(expression) Check((expression), __LINE__)
#define SUCCESSFUL(expression) EXPECT((expression) == Status::SUCCESS)

/**
 * @brief Exercise native scrollbar state changes, pointer capture, bounds and separator thickness.
 */
void ScrollStates() {
    auto window = std::make_shared<TestWindow>();
    auto root   = std::make_shared<Group>();
    root->SetSize("100%", "100%");
    root->SetBackground(kCanvas);
    auto bar = std::make_shared<UI::ScrollBar>();
    bar->SetSize(SkSize::Make(12, 200));
    PocketFolder::Style(
        *bar,
        {
            {       "track-color", "#00000000"},
            {       "thumb-color", "#1bffffff"},
            {"thumb-scroll-color", "#2cffffff"},
            { "thumb-hover-color", "#38ffffff"},
            {  "thumb-drag-color", "#57ffffff"}
    });
    root->AddChild(bar);
    Rule(*root);
    double offset = 0;
    bar->SetOnScroll([&](double value) { offset = value; });
    bar->SetMetrics(1000, 200, 0);
    auto host    = UI::ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1060, 670));
    EXPECT(host && surface);
    auto paint = [&] {
        host->Draw(*surface->getCanvas(), {1060, 670, 1, 60});
        SkPixmap pixels;
        EXPECT(surface->peekPixels(&pixels));
        return pixels;
    };
    using Type        = UI::PointerEvent::Type;
    auto       normal = paint();
    const auto idle   = normal.getColor(6, 20);
    int        width  = 0;
    for (int x = 0; x < 12; ++x) {
        width += normal.getColor(x, 20) != kCanvas;
    }
    EXPECT(width == 6 && normal.getColor(40, 200) == kRule && normal.getColor(40, 201) == kCanvas);
    window->Send({Type::MOVE, 5, 20});
    const auto hover = paint().getColor(6, 20);
    window->Send({Type::DOWN, 5, 20});
    const auto drag = paint().getColor(6, 20);
    window->Send({Type::MOVE, 50, 250});
    EXPECT(offset == 800 && paint().getColor(6, 180) == drag);
    window->Send({Type::UP, 50, 250});
    const auto scroll = paint().getColor(6, 180);
    std::printf(
        "scroll %dpx idle=%08x hover=%08x drag=%08x scroll=%08x\n",
        width,
        idle,
        hover,
        drag,
        scroll);
    EXPECT(idle < scroll && scroll < hover && hover < drag);
    std::this_thread::sleep_for(std::chrono::milliseconds(510));
    EXPECT(paint().getColor(6, 180) == idle);
    window->Send({Type::DOWN, 5, 180});
    window->Send({Type::MOVE, 5, -20});
    window->Send({Type::CANCEL});
    EXPECT(offset == 0);
    window->Send({Type::MOVE, 5, 155});
    EXPECT(offset == 0);
    bar->SetEnabled(false);
    EXPECT(paint().getColor(6, 20) < idle);
    bar->SetEnabled(true);
    bar->SetMetrics(150, 200, 0);
    EXPECT(paint().getColor(6, 20) == kCanvas);
    auto retina = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(2120, 1340));
    retina->getCanvas()->scale(2, 2);
    host->Draw(*retina->getCanvas(), {2120, 1340, 2, 60});
    SkPixmap pixels;
    EXPECT(retina->peekPixels(&pixels));
    EXPECT(pixels.getColor(80, 400) == kRule && pixels.getColor(80, 401) == kCanvas);
    host->SetShortcutHandler([](const UI::KeyEvent& key) { return key.symbol_ == 'f'; });
    EXPECT(host->OnKeyInput({.symbol_ = 'f'}) && !host->OnKeyInput({.symbol_ = 'g'}));
    std::puts(
        "PASS capture, release, cancel, limits, disabled, overflow, 1x/2x hairline, shortcut");
}

/**
 * @brief Sample real hover, press and click behavior and count recycled file rows.
 */
void Views() {
    EXPECT(SetLanguage("zh") && Text("spaces") == "工作区");
    EXPECT(SetLanguage("en") && Text("spaces") == "Workspaces");
    auto window = std::make_shared<TestWindow>();
    auto root   = std::make_shared<Group>();
    root->SetSize("100%", "100%");
    root->SetBackground(kCanvas);
    auto row = Box(*root, 6, true);
    row->SetSize(SkSize::Make(540, 56));
    row->SetBackground(kCanvas);
    Line(*row, "Folder");
    bool activated = false;
    RowAction(*row, "Workspace", [&] { activated = true; });
    Act(*root, "Settings", [] {}, kSidebar, "Settings")->SetSize(SkSize::Make(140, 36));
    std::size_t created = 0, first = 0, last = 0;
    auto        list = VirtualList(
        *root,
        1000000,
        54,
        false,
        [&] {
            ++created;
            return std::make_shared<FileRow>();
        },
        [&](UI::Element& element, std::size_t index) {
            auto&      file = static_cast<FileRow&>(element);
            const auto name = std::to_string(index) + ".pdf";
            file.Bind(name, FileIcon(name), "17 KiB", [] {});
            last = std::max(last, index);
            if (!index) {
                ++first;
            }
        });
    auto host    = UI::ElementHost::Attach(window, root);
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1060, 670));
    EXPECT(host && surface && list);
    auto paint = [&] {
        host->Draw(*surface->getCanvas(), {1060, 670, 1, 60});
        SkPixmap pixels;
        EXPECT(surface->peekPixels(&pixels));
        return pixels;
    };
    using Type        = UI::PointerEvent::Type;
    const auto normal = paint().getColor(385, 20);
    window->Send({Type::MOVE, 385, 20});
    const auto hover = paint().getColor(385, 20);
    window->Send({Type::DOWN, 385, 20});
    const auto press = paint().getColor(385, 20);
    window->Send({Type::UP, 385, 20});
    window->Send({Type::MOVE, 120, 72});
    const auto nav = paint().getColor(120, 72);
    std::printf(
        "row normal %08x hover %08x pressed %08x activated %d nav %08x\n",
        normal,
        hover,
        press,
        activated,
        nav);
    EXPECT(normal != hover && press != hover && activated && nav == 0xff323232);
    window->Send({Type::MOVE, 720, 30});
    EXPECT(paint().getColor(385, 20) == normal);
    for (const auto rowIndex : {500000, 999999, 0}) {
        list->ScrollToIndex(rowIndex);
        (void)paint();
        EXPECT(list->GetRealizedCount() < 32);
        std::printf(
            "rows=1000000 index=%d realized=%zu created=%zu max=%zu\n",
            rowIndex,
            list->GetRealizedCount(),
            created,
            last);
    }
    EXPECT(last == 999999 && created < 48 && first >= 2);
    /*
     * A decode completion for an evicted row must not replace the artwork
     * of the next document occupying this cell.
     */
    FileRow tile(true);
    tile.Bind("prior.png", FileIcon("prior.png"), "1 MiB", [] {});
    const auto obsolete = std::weak_ptr(tile.Photo());
    EXPECT(!obsolete.expired());
    tile.Bind("prior.png", FileIcon("prior.png"), "1 MiB", [] {}, {}, true);
    EXPECT(!obsolete.expired() && !tile.Photo());
    tile.Bind("new.txt", FileIcon("new.txt"), "8 B", [] {});
    EXPECT(obsolete.expired());
    EXPECT(
        FileIcon("A.PNG") == "files/photo.svg" && FileIcon("a.x") == "files/unknown.svg" &&
        FileIcon("x", true) == "files/missing.svg");
    EXPECT(PocketFolder::Platform::Indicator(0) != PocketFolder::Platform::Indicator(10));
}

#ifdef __APPLE__
/**
 * @brief Dispatch native file-drop events through live and historical file-browser layouts.
 * @param folder Isolated test profile and host data.
 */
void FinderDrop(const std::filesystem::path& folder) {
    namespace fs = std::filesystem;
    auto app     = UI::Application::Create();
    EXPECT(app && SetLanguage("zh"));
    PocketFolder::Platform::Runtime runtime;
    Preferences                     preferences(folder);
    License                         license(preferences, {});
    Plugins                         plugins;
    Desktop                         desktop(*app, runtime, plugins, license, preferences);
    desktop.desktop_directory_ = folder / "Desktop";
    desktop.window_            = std::make_shared<TestWindow>();
    const auto backing         = folder / "storage.strata";
    SUCCESSFUL(desktop.AddDisk(backing, true));
    SUCCESSFUL(desktop.disk_->Catalog().CreateWorkspace("Work"));
    desktop.selected_ = "Work";
    auto host         = UI::ElementHost::Attach(desktop.window_, desktop.Build());
    auto surface      = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1060, 670));
    EXPECT(host && surface);

    auto&      directory = desktop.disk_->directory_;
    const auto drain     = [&] {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (directory.Loading() && std::chrono::steady_clock::now() < limit) {
            if (!directory.Poll()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        EXPECT(!directory.Loading() && directory.Result() == Status::SUCCESS);
        EXPECT(host->SetRoot(desktop.Build()));
        host->Draw(*surface->getCanvas(), {1060, 670, 1, 60});
    };
    const auto point = SkPoint::Make(405, 305);
    const auto drop  = [&](std::vector<fs::path> paths, Status expected) {
        EXPECT(host->CanDropFiles(point) && host->OnFileDrop({point, std::move(paths)}));
        drain();
        EXPECT(directory.TransferResult() == expected);
    };

    const auto        source    = folder / "中文目录";
    const auto        big       = folder / "large.bin";
    const auto        duplicate = folder / "extra.txt";
    const std::string bytes(4 * 1024 * 1024 + 11, '\x7e');
    fs::create_directories(source / "empty");
    std::ofstream(source / "readme.md") << "hello";
    std::ofstream(big, std::ios::binary) << bytes;
    std::ofstream(duplicate) << "uncommitted";
    Browse(desktop, 0, "/");
    drain();
    drop({source, big}, Status::SUCCESS);
    EXPECT(directory.Names().size() == 2);
    auto* workspace = directory.Find("Work");
    EXPECT(workspace);
    std::int64_t saved = 0;
    SUCCESSFUL(workspace->CreateVersion(saved, "before duplicate"));
    desktop.grid_ = true;
    drain();
    drop({duplicate, source}, Status::ALREADY_EXISTS);
    EXPECT(directory.Names().size() == 2);
    fs::create_symlink(big, folder / "alias");
    drop({folder / "alias"}, Status::INVALID_ARGUMENT);
    drop({backing}, Status::INVALID_ARGUMENT);
    bool changed = true;
    SUCCESSFUL(workspace->HasChanges(changed));
    EXPECT(!changed);
    Browse(desktop, saved, "/");
    drain();
    EXPECT(!host->CanDropFiles(point) && !host->OnFileDrop({point, {duplicate}}));
    SUCCESSFUL(directory.Close());
    SUCCESSFUL(desktop.disk_->Close());

    Disk reopened;
    SUCCESSFUL(reopened.Open(backing, false));
    SUCCESSFUL(reopened.Use("Work", [&](Workspace& space) {
        std::vector<unsigned char> content;
        SUCCESSFUL(space.At(saved).ReadFile("/中文目录/readme.md", content));
        EXPECT(std::string(content.begin(), content.end()) == "hello");
        SUCCESSFUL(space.ReadFile("/large.bin", content));
        EXPECT(std::string(content.begin(), content.end()) == bytes);
        std::vector<std::string> names;
        SUCCESSFUL(space.List("/中文目录/empty", names));
        EXPECT(names.empty());
        return space.VerifyStorage();
    }));
    SUCCESSFUL(reopened.Close());
    std::puts("PASS Finder drop, list/grid, large stream, conflict rollback and read-only history");
}

/**
 * @brief Drive the production first-use screen, native pickers and revocable image previews.
 * @param folder Isolated profile with no mounted folders or registered tray.
 */
void FirstRunSession(const std::filesystem::path& folder) {
    auto app = UI::Application::Create();
    EXPECT(app && SetLanguage("zh"));
    PocketFolder::Platform::Runtime runtime;
    Preferences                     preferences(folder);
    License                         license(preferences, {});
    Plugins                         plugins;
    Desktop                         desktop(*app, runtime, plugins, license, preferences);
    desktop.desktop_directory_ = folder / "unused";
    UI::WindowOptions options;
    options.title_              = "PocketFolder";
    options.show_in_background_ = true;
    options.width_              = 1060;
    options.height_             = 670;
    options.render_mode_        = UI::RenderMode::GPU;
    PocketFolder::Platform::Configure(options);
    desktop.window_ = app->OpenWindow(options);
    EXPECT(desktop.window_ != nullptr);
    desktop.host_ = UI::ElementHost::Attach(desktop.window_, desktop.Build());
    EXPECT(desktop.host_ != nullptr);
    auto find = [&](const char* id) {
        return static_cast<Group&>(*desktop.host_->GetRoot()).FindViewById(id);
    };
    auto activate = [&](const char* id) {
        auto element = find(id);
        EXPECT(element && element->RequestFocus());
        EXPECT(desktop.host_->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
    };
    auto caption = [&] {
        auto meta = std::dynamic_pointer_cast<UI::Label>(find("file-meta"));
        return meta ? std::string(meta->GetText()) : std::string{};
    };
    auto capture = [](const char* label) {
        const auto id = PocketFolder::Detail::HistoryWindow();
        EXPECT(id > 0);
        std::printf("AppKit %s=%ld\n", label, id);
        std::fflush(stdout);
    };
    std::weak_ptr<UI::Element> dialog;
    desktop.open_dialog_ = [&](UI::Application&             owner,
                               UI::WindowOptions            config,
                               std::shared_ptr<UI::Element> content,
                               std::function<void()>        closed) {
        EXPECT(config.render_mode_ == UI::RenderMode::CPU);
        dialog = content;
        return UI::Dialog::Open(owner, config, std::move(content), std::move(closed));
    };
    unsigned frames = 0;
    desktop.window_->SetFrameSubmissionCallback([&](const UI::FrameSubmission& frame) {
        EXPECT(frame.render_mode_ == UI::RenderMode::GPU);
        ++frames;
    });
    const auto* media = std::getenv("POCKET_MEDIA_ASSETS");
    auto progress = [&] { return std::dynamic_pointer_cast<UI::Slider>(find("media-position")); };
    auto clock    = [&] {
        auto label = std::dynamic_pointer_cast<UI::Label>(find("media-clock"));
        return label ? std::string(label->GetText()) : std::string{};
    };
    std::int64_t saved = 0;
    unsigned     stage = 0, attempts = 0;
    const auto   timer = app->StartTimer(std::chrono::milliseconds(220), true, [&] {
        if (++attempts > 80) {
            std::fprintf(
                stderr,
                "First session stage %u: %s %s\n",
                stage,
                caption().c_str(),
                clock().c_str());
            EXPECT(false);
        }
        switch (stage) {
        case 0:
            if (!frames) {
                return;
            }
            capture("welcome");
            break;
        case 1: activate("first-open"); break;
        case 2:
            EXPECT(desktop.system_picker_);
            if (!PocketFolder::Detail::CheckPanel(desktop, 0, true)) {
                return;
            }
            break;
        case 3: {
            if (desktop.system_picker_) {
                return;
            }
            EXPECT(!desktop.disk_);
            auto field = std::dynamic_pointer_cast<UI::TextField>(find("first-name"));
            EXPECT(field && field->SetText("旅行照片"));
            activate("first-create");
            break;
        }
        case 4:
            EXPECT(desktop.system_picker_);
            if (!PocketFolder::Detail::CheckPanel(desktop, 1, true)) {
                return;
            }
            break;
        case 5: {
            if (desktop.system_picker_) {
                return;
            }
            auto field = std::dynamic_pointer_cast<UI::TextField>(find("first-name"));
            EXPECT(!desktop.disk_ && field && field->GetText() == "旅行照片");
            std::puts(
                "PASS welcome GPU, native .strata filter, directory title, cancel preserves draft");
            SUCCESSFUL(desktop.AddDisk(folder / "旅行照片.strata", true));
            SUCCESSFUL(desktop.disk_->Catalog().CreateWorkspace("旅行照片"));
            desktop.selected_ = "旅行照片";
            SUCCESSFUL(desktop.disk_->Use(desktop.selected_, [&](Workspace& space) {
                SUCCESSFUL(space.WriteFile(
                    "/标志.svg",
                    R"svg(<svg viewBox="0 0 96 64"><rect width="96" height="64" rx="12" fill="#437de0"/></svg>)svg"));
                if (media) {
                    SUCCESSFUL(
                        ImportFile(space, std::filesystem::path(media) / "clip.mp4", "/短片.mp4"));
                    SUCCESSFUL(
                        ImportFile(space, std::filesystem::path(media) / "note.wav", "/录音.wav"));
                }
                SUCCESSFUL(space.CreateVersion(saved, "蓝色初稿"));
                if (media) {
                    SUCCESSFUL(space.WriteFile("/短片.mp4", "invalid movie"));
                }
                SUCCESSFUL(space.WriteFile(
                    "/标志.svg",
                    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 240 120">
                    <path fill="#141820" d="M80 32l40 21 40-21-40-20zm0 12v44l35 20V63zm45 19v45l35-20V44z"/>
                </svg>)svg"));
                SUCCESSFUL(space.WriteFile(
                    "/简介.md",
                    "# 旅行手记\n\n今天拍摄的 **照片** 和图标。\n\n- 日出\n- 山路\n\n> "
                    "记录沿途的光线。\n\n`IMG_0423` · [照片](photo.png)"));
                return ImportFile(
                    space,
                    PocketFolder::Platform::Assets() / "images/pocket-folder.png",
                    "/照片.png");
            }));
            Browse(desktop, 0, "/");
            break;
        }
        case 6:
            if (!find("file-select-标志.svg")) {
                return;
            }
            activate("file-select-照片.png");
            activate("file-select-简介.md");
            activate("file-select-标志.svg");
            break;
        case 7:
            if (!find("file-image") || !find("row-image") || !caption().ends_with("240 × 120")) {
                return;
            }
            capture("vector");
            break;
        case 8: activate("preview-file"); break;
        case 9: {
            if (dialog.expired()) {
                return;
            }
            auto body = std::dynamic_pointer_cast<Group>(dialog.lock());
            EXPECT(body && body->FindViewById("preview-image"));
            auto modal = desktop.Owner();
            EXPECT(modal && modal != desktop.window_);
            modal->Close();
            break;
        }
        case 10:
            if (desktop.Owner() != desktop.window_) {
                return;
            }
            activate("file-select-照片.png");
            break;
        case 11:
            if (!find("file-image") || !caption().ends_with("1024 × 1024")) {
                return;
            }
            capture("photo");
            break;
        case 12: activate("file-select-简介.md"); break;
        case 13:
            if (!find("file-markdown")) {
                return;
            }
            EXPECT(!find("file-image"));
            EXPECT(
                std::dynamic_pointer_cast<UI::MarkdownView>(find("file-markdown"))
                    ->GetText()
                    .find(u"**") == std::u16string_view::npos);
            capture("markdown");
            break;
        case 30: activate("preview-file"); break;
        case 31: {
            auto body = std::dynamic_pointer_cast<Group>(dialog.lock());
            if (!body) {
                return;
            }
            auto doc =
                std::dynamic_pointer_cast<UI::MarkdownView>(body->FindViewById("preview-markdown"));
            EXPECT(
                doc && doc->GetMarkdown().starts_with("# 旅行手记") &&
                doc->GetText().find(u"IMG_0423") != std::u16string_view::npos);
            desktop.Owner()->Close();
            break;
        }
        case 32:
            if (desktop.Owner() != desktop.window_) {
                return;
            }
            if (media) {
                activate("file-select-短片.mp4");
                break;
            }
            stage = 34;
            Browse(desktop, saved, "/", "蓝色初稿");
            break;
        case 33:
            if (clock() != Text("mediaFailed")) {
                return;
            }
            activate("file-select-录音.wav");
            break;
        case 34:
            if (!progress() || !progress()->IsEnabled()) {
                return;
            }
            EXPECT(clock().ends_with("0:04"));
            capture("audio");
            activate("media-play");
            break;
        case 35:
            if (progress()->GetValue() < .02f) {
                return;
            }
            activate("media-play");
            progress()->SetValue(.5f);
            break;
        case 36:
            if (!clock().starts_with("0:02")) {
                return;
            }
            EXPECT(!find("media-video"));
            activate("media-play");
            Browse(desktop, saved, "/", "蓝色初稿");
            break;
        case 14:
            if (!find("file-select-标志.svg") || find("file-select-简介.md")) {
                return;
            }
            activate("file-select-标志.svg");
            break;
        case 15:
            if (!find("file-image") || !caption().ends_with("96 × 64")) {
                return;
            }
            EXPECT(!find("entry-delete") && desktop.version_ == saved);
            capture("past");
            break;
        case 16:
            if (media) {
                activate("file-select-短片.mp4");
                break;
            }
            stage = 23;
            app->Quit();
            break;
        case 17:
            if (!progress() || !progress()->IsEnabled()) {
                return;
            }
            EXPECT(clock().ends_with("0:06"));
            activate("media-play");
            break;
        case 18:
            if (!find("media-video")->IsVisible() || progress()->GetValue() < .04f) {
                return;
            }
            activate("media-play");
            progress()->SetValue(.5f);
            break;
        case 19:
            if (!clock().starts_with("0:03")) {
                return;
            }
            capture("video");
            break;
        case 20: activate("preview-file"); break;
        case 21: {
            auto body = std::dynamic_pointer_cast<Group>(dialog.lock());
            if (!body || !body->FindViewById("media-video") ||
                !body->FindViewById("media-video")->IsVisible()) {
                return;
            }
            desktop.Owner()->Close();
            break;
        }
        case 22:
            if (desktop.Owner() != desktop.window_) {
                return;
            }
            activate("file-select-标志.svg");
            break;
        case 23:
            EXPECT(!find("media-play") && desktop.media_.expired());
            std::puts(
                "PASS broken live movie, audio play/pause, seek, historical video frames, enlarged "
                "preview, transport release");
            std::printf(
                "PASS %u GPU submissions, live SVG, modal, PNG, UTF-8, historical SVG, rapid "
                "selection\n",
                frames);
            app->Quit();
            break;
        }
        if (stage == 13) {
            stage = 30;
        } else if (stage == 36 || (stage == 34 && !media)) {
            stage = 14;
        } else {
            ++stage;
        }
    });
    EXPECT(timer);
    app->Run();
    app->CancelTimer(timer);
    EXPECT(stage == 24);
    desktop.window_->SetFrameSubmissionCallback({});
    desktop.window_->Close();
}

/**
 * @brief Exercise the requested renderer without acquiring the user's tray or profile.
 * @param folder Fresh application data directory reserved for this test.
 */
void ResizeSession(const std::filesystem::path& folder) {
    auto app = UI::Application::Create();
    EXPECT(app && SetLanguage("zh"));
    PocketFolder::Platform::Runtime runtime;
    Preferences                     preferences(folder);
    License                         license(preferences, {});
    Plugins                         plugins;
    Desktop                         desktop(*app, runtime, plugins, license, preferences);
    SUCCESSFUL(desktop.AddDisk(folder / "我的工作盘.strata", true));
    for (const auto* name :
         {"山野影像", "品牌设计", "个人文档", "开发项目", "音乐素材", "归档资料"}) {
        SUCCESSFUL(desktop.disk_->Catalog().CreateWorkspace(name));
        SUCCESSFUL(desktop.disk_->Use(name, [name](Workspace& space) {
            for (const auto* label : {"初始版本", "整理拍摄素材", "雪峰调色定稿"}) {
                SUCCESSFUL(space.WriteFile("/note.md", label));
                SUCCESSFUL(SaveVersion(space, label, {}));
            }
            return std::string_view(name) == "山野影像" ? space.WriteFile("/note.md", "待交付")
                                                        : Status::SUCCESS;
        }));
    }

    /*
     * Keep the production full-size title bar and backing scale on a background owner.
     */
    desktop.selected_ = "山野影像";
    UI::WindowOptions options;
    options.title_              = "PocketFolder · Resize test";
    options.show_in_background_ = true;
    options.width_              = 1060;
    options.height_             = 670;
    options.min_width_          = 950;
    options.min_height_         = 612;
    options.render_mode_ =
        std::getenv("POCKET_GPU_TEST") ? UI::RenderMode::GPU : UI::RenderMode::CPU;
    PocketFolder::Platform::Configure(options);
    desktop.window_ = app->OpenWindow(options);
    EXPECT(desktop.window_ != nullptr);
    desktop.host_ = UI::ElementHost::Attach(desktop.window_, desktop.Build());
    EXPECT(
        desktop.host_ &&
        PocketFolder::Detail::CheckResize(desktop, options.render_mode_ == UI::RenderMode::GPU));
}

/**
 * @brief Exercise the main close handler, menu bar registration and interprocess wakeup.
 * @param folder Absolute directory private to this test.
 */
void TraySession(const std::filesystem::path& folder) {
    namespace Shell = PocketFolder::Platform;
    Shell::Runtime runtime;
    EXPECT(runtime.Acquire(folder) == Shell::Admission::PRIMARY);
    auto app = UI::Application::Create();
    EXPECT(app && SetLanguage("zh"));
    Preferences preferences(folder);
    EXPECT(preferences.Put("keepOpen", "on"));
    License license(preferences, {});
    Plugins plugins;
    Desktop desktop(*app, runtime, plugins, license, preferences);
    desktop.desktop_directory_ = folder / "Desktop";
    SUCCESSFUL(desktop.AddDisk(folder / "Session.strata", true));
    SUCCESSFUL(desktop.disk_->Catalog().CreateWorkspace("Session"));
    desktop.selected_ = "Session";
    EXPECT(desktop.Start() && desktop.tray_ready_);
    EXPECT(preferences.Get("keepOpen") == "on" && desktop.Owner() == desktop.window_);
    Shell::Raise(*desktop.window_);
    const auto                 window       = desktop.window_;
    unsigned                   step         = 0;
    const bool                 exerciseQuit = std::getenv("POCKET_QUIT_TEST") != nullptr;
    unsigned                   stage        = 0;
    void*                      mapped       = MAP_FAILED;
    std::weak_ptr<UI::Element> dialog;
    std::string                title;
    desktop.open_dialog_ = [&](UI::Application&             owner,
                               UI::WindowOptions            config,
                               std::shared_ptr<UI::Element> content,
                               std::function<void()>        closed) {
        title  = config.title_;
        dialog = content;
        return UI::Dialog::Open(owner, config, std::move(content), std::move(closed));
    };
    unsigned   restored = 0;
    long       original = 0;
    bool       sent     = false;
    const auto timer    = app->StartTimer(std::chrono::milliseconds(250), true, [&] {
        EXPECT(++step < 105);
        if (exerciseQuit && restored == 3) {
            if (window->IsClosed()) {
                app->Quit();
                return;
            }
            if (stage < 6) {
                const auto index = stage / 2;
                if (stage % 2 == 0) {
                    if (desktop.system_picker_) {
                        return;
                    }
                    const UI::FilePickerMode modes[] = {
                        UI::FilePickerMode::OPEN_FILE,
                        UI::FilePickerMode::OPEN_DIRECTORY,
                        UI::FilePickerMode::SAVE_FILE};
                    Pick(desktop, modes[index], "Panel", "copy.txt", [](const auto&) {
                        EXPECT(false);
                    });
                    EXPECT(desktop.system_picker_);
                } else if (!PocketFolder::Detail::CheckPanel(desktop, index)) {
                    return;
                }
                ++stage;
                return;
            }
            if (stage == 6) {
                if (desktop.system_picker_) {
                    return;
                }
                std::puts(
                    "PASS native open, directory and save panels, suggested name and cancellation");
                SUCCESSFUL(desktop.AddDisk(folder / "Second.strata", true));
                for (const auto& disk : desktop.disks_) {
                    SUCCESSFUL(disk->Catalog().CreateWorkspace("Test"));
                    SUCCESSFUL(disk->Use("Test", [](Workspace& workspace) {
                        return workspace.WriteFile("/held.txt", "persist");
                    }));
                    const auto target = folder / disk->Path().stem();
                    EXPECT(std::filesystem::create_directory(target));
                    SUCCESSFUL(disk->Attach(target.string()));
                }
                ++stage;
            } else if (stage == 7) {
                if (!desktop.disks_.front()->MountCount() || !desktop.disk_->MountCount()) {
                    return;
                }
                /*
                 * Reproduce a Quick Look mapping. Close the descriptor and keep
                 * the read-only page alive until the force prompt is accepted.
                 */
                const int handle = ::open((folder / "Second/Test/held.txt").c_str(), O_RDONLY);
                EXPECT(handle >= 0);
                mapped = ::mmap(nullptr, 7, PROT_READ, MAP_PRIVATE, handle, 0);
                EXPECT(mapped != MAP_FAILED && static_cast<const char*>(mapped)[0] == 'p');
                EXPECT(::close(handle) == 0);
                for (const auto* name : {"Import", "Maintenance", "Inspection"}) {
                    auto& disk = desktop.disks_.emplace_back(std::make_unique<Disk>());
                    SUCCESSFUL(disk->Open(folder / (std::string(name) + ".strata"), true));
                    SUCCESSFUL(disk->Catalog().CreateWorkspace("Data"));
                }
                auto& importing = *desktop.disks_[2];
                SUCCESSFUL(importing.directory_.Attach(importing.Catalog(), nullptr, "Data"));
                SUCCESSFUL(importing.directory_.Transfer("/", 0, [](Workspace& workspace) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(650));
                    return workspace.WriteFile("/import.txt", "finished during quit");
                }));
                SUCCESSFUL(desktop.disks_[3]->StartMaintenance());
                SUCCESSFUL(desktop.disks_[4]->inspection_.Start(Strata::Dev::DoctorMode::CHECK));
                EXPECT(PocketFolder::Detail::RequestQuit());
                ++stage;
            } else if (
                stage < 10 && desktop.Owner() != window && desktop.modal_ &&
                !desktop.modal_->IsClosed()) {
                auto root = std::static_pointer_cast<Group>(dialog.lock());
                EXPECT(root && title == Text(stage == 8 ? "exitDisconnect" : "exitForce"));
                EXPECT(
                    !desktop.disks_[2]->Working() && !desktop.disks_[3]->Working() &&
                    !desktop.disks_[4]->Working());
                if (stage == 9) {
                    EXPECT(
                        !desktop.disks_.front()->Connection() && desktop.disk_->MountCount() == 1);
                }
                auto submit = root->FindViewById("dialog-submit");
                EXPECT(submit && submit->RequestFocus());
                EXPECT(submit->GetElementHost()->OnTextInput(
                    UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
                ++stage;
            }
            return;
        }
        if (!original) {
            original = PocketFolder::Detail::ActiveWindow();
            if (original <= 0) {
                original = 0;
                return;
            }
            EXPECT(!PocketFolder::Detail::Hidden());
            EXPECT(!window->RequestClose());
        } else if (!sent) {
            if (!PocketFolder::Detail::Hidden()) {
                return;
            }
            EXPECT(PocketFolder::Detail::Secondary(folder.c_str()));
            sent = true;
        } else if (
            !PocketFolder::Detail::Hidden() && PocketFolder::Detail::ActiveWindow() == original) {
            EXPECT(window == desktop.window_ && !window->IsClosed());
            EXPECT(desktop.selected_ == "Session" && desktop.disk_->Online());
            if (++restored < 3) {
                EXPECT(!window->RequestClose());
                sent = false;
                return;
            }
            if (exerciseQuit) {
                return;
            }
            EXPECT(preferences.Put("keepOpen", "off"));
            EXPECT(window->RequestClose());
            app->Quit();
        }
    });
    EXPECT(timer != 0);
    app->Run();
    app->CancelTimer(timer);
    EXPECT(sent && restored == 3 && window->IsClosed());
    if (exerciseQuit) {
        EXPECT(stage == 10);
        EXPECT(::munmap(mapped, 7) == 0);
        for (const auto& disk : desktop.disks_) {
            EXPECT(!disk->Connection() && !disk->Online());
        }
        Disk reopened;
        SUCCESSFUL(reopened.Open(folder / "Import.strata", false));
        std::vector<unsigned char> bytes;
        SUCCESSFUL(reopened.Use("Data", [&](Workspace& workspace) {
            return workspace.ReadFile("/import.txt", bytes);
        }));
        EXPECT(std::string(bytes.begin(), bytes.end()) == "finished during quit");
        SUCCESSFUL(reopened.Close());
        std::puts(
            "PASS native quit waited for transfer, maintenance and doctor, verified reopened "
            "bytes");
        std::puts(
            "PASS two mounts, Quick Look-style mapping, busy warning, explicit force, flushed and "
            "closed");
    }
    std::puts(
        "PASS menu bar registration, hide on close, second process wake, restored key window, "
        "preserved selection and exit (3 cycles)");
}

/**
 * @brief Build a real timeline with a changed photograph, new preset and deleted notes.
 * @param desktop Test session owning the disposable disk.
 * @param assets Directory containing the supplied desktop prototype artwork.
 */
void LandscapeHistory(Desktop& desktop, const std::filesystem::path& assets) {
    desktop.selected_ = "山野影像";
    desktop.revision_ = 0;
    desktop.history_query_.clear();
    desktop.page_    = Page::HISTORY;
    const auto scope = desktop.disk_->Scope(desktop.selected_);
    EXPECT(!scope.empty() && desktop.preferences_.Put(scope + "backup", "on"));
    SUCCESSFUL(desktop.disk_->Use(desktop.selected_, [&](Workspace& space) {
        for (const char* label :
             {"整理旅行相册",
              "标注拍摄地点",
              "确认素材来源",
              "归档录音",
              "调整白平衡",
              "同步场记",
              "整理补拍清单",
              "导入第二天素材",
              "更新拍摄计划",
              "整理湖泊与海岸线",
              "完成第一轮选片",
              "补充航拍素材"}) {
            SUCCESSFUL(space.WriteFile("/旅行手记.md", label));
            SUCCESSFUL(SaveVersion(space, label, ""));
        }
        std::vector<Strata::Snapshot> earlier;
        SUCCESSFUL(space.GetVersions(earlier));
        EXPECT(earlier.size() == 15 && earlier[2].label_ == "整理湖泊与海岸线");
        SUCCESSFUL(space.Rollback(earlier[2].version_));
        SUCCESSFUL(space.WriteFile("/旅行手记.md", "补充航拍素材"));
        SUCCESSFUL(space.WriteFile("/临时选片.md", "selection"));
        SUCCESSFUL(SaveVersion(space, "临时选片", ""));
        SUCCESSFUL(ImportFile(space, assets / "coast.jpg", "/日照金山.png"));
        SUCCESSFUL(SaveVersion(space, "整理高山精选照片", ""));
        std::ifstream              source(assets / "alpine.png", std::ios::binary);
        std::vector<unsigned char> image{std::istreambuf_iterator<char>(source), {}};
        EXPECT(image.size() > 1024 * 1024);
        SUCCESSFUL(space.WriteFile("/日照金山.png", image));
        SUCCESSFUL(space.WriteFile("/调色预设.zip", "preset"));
        SUCCESSFUL(space.RemoveFile("/临时选片.md"));
        SUCCESSFUL(SaveVersion(space, "雪峰调色定稿", "调整雪峰高光，补齐交付所需的调色预设。"));
        SUCCESSFUL(space.WriteFile("/旅行手记.md", "尚未保存"));
        /*
         * The live picture is invalid. A successful thumbnail must have
         * decoded an immutable snapshot, never the current file.
         */
        SUCCESSFUL(space.WriteFile("/日照金山.png", "draft"));
        std::vector<Strata::Snapshot>                      saved;
        std::vector<std::pair<std::int64_t, std::int64_t>> parents;
        SUCCESSFUL(space.GetVersionGraph(saved, parents));
        EXPECT(saved.size() == 18 && parents.size() == saved.size());
        EXPECT(parents[2].first == earlier[2].version_ && parents[2].second == 0);
        EXPECT(parents[0].first == saved[1].version_ && parents[1].first == saved[2].version_);
        for (const auto& item : saved) {
            std::printf(
                "saved id=%lld time=%s title=%s\n",
                static_cast<long long>(item.version_),
                ShortDate(item.time_).c_str(),
                item.label_.c_str());
        }
        return Status::SUCCESS;
    }));
}

/**
 * @brief Render actual desktop trees with the storage and settings of an isolated test profile.
 * @param folder Newly created test output directory.
 */
void DesktopViews(const std::filesystem::path& folder) {
    EXPECT(std::filesystem::create_directory(folder));
    auto app = UI::Application::Create();
    EXPECT(app && SetLanguage("zh"));
    PocketFolder::Platform::Runtime runtime;
    Preferences                     preferences(folder);
    const bool                      settings = std::getenv("POCKET_PREFERENCES_TEST") != nullptr;
    const auto issuer = settings ? ReadSetting(folder.parent_path() / "public.pem") : std::string{};
    License    license(preferences, issuer);
    EXPECT(license.Configured() == settings);
    Plugins          plugins;
    sk_sp<SkSurface> firstRun;
    {
        Desktop first(*app, runtime, plugins, license, preferences);
        first.desktop_directory_ = folder / "unavailable-desktop";
        first.window_            = std::make_shared<TestWindow>();
        auto welcome             = UI::ElementHost::Attach(first.window_, first.Build());
        auto canvas              = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1060, 670));
        EXPECT(welcome && canvas);
        welcome->Draw(*canvas->getCanvas(), {1060, 670, 1, 60});
        firstRun   = canvas;
        auto field = std::dynamic_pointer_cast<UI::TextField>(
            static_cast<Group&>(*welcome->GetRoot()).FindViewById("first-name"));
        auto action = static_cast<Group&>(*welcome->GetRoot()).FindViewById("first-create");
        EXPECT(action && field);
        const auto form   = field->GetParent()->GetBounds();
        const auto button = action->GetBounds();
        EXPECT(field->RequestFocus() && field->SetText("../invalid"));
        EXPECT(welcome->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ENTER)));
        EXPECT(!first.disk_ && !first.picker_);
        auto invalid = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1060, 670));
        welcome->Draw(*invalid->getCanvas(), {1060, 670, 1, 60});
        EXPECT(field->GetParent()->GetBounds() == form && action->GetBounds() == button);
        UI::FilePickerWindow::Completion pending;
        auto                             mode = UI::FilePickerMode::OPEN_DIRECTORY;
        first.open_picker_                    = [&](UI::Application&,
                                                    UI::FilePickerOptions            options,
                                                    UI::FilePickerWindow::Completion complete) {
            EXPECT(!pending && options.window_.owner_ == first.window_);
            EXPECT(options.mode_ == mode);
            if (mode == UI::FilePickerMode::OPEN_DIRECTORY) {
                EXPECT(options.extensions_.empty() && options.filename_.empty());
                EXPECT(options.window_.title_.ends_with(".strata"));
            } else {
                EXPECT(options.extensions_ == std::vector<std::string>{"strata"});
            }
            pending = std::move(complete);
            return std::make_shared<TestWindow>();
        };
        auto pick = [&](const std::filesystem::path& path, bool enter = false) {
            if (enter) {
                EXPECT(field->RequestFocus());
                EXPECT(welcome->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ENTER)));
            } else {
                const auto id =
                    mode == UI::FilePickerMode::OPEN_DIRECTORY ? "first-create" : "first-open";
                auto target = static_cast<Group&>(*welcome->GetRoot()).FindViewById(id);
                EXPECT(target && target->RequestFocus());
                EXPECT(welcome->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
            }
            EXPECT(first.picker_ && pending);
            first.picker_->Close();
            auto finish = std::exchange(pending, {});
            if (path.empty()) {
                finish(std::nullopt);
            } else {
                finish(std::vector<std::filesystem::path>{path});
            }
        };

        const auto dir = folder / "自选目录";
        EXPECT(std::filesystem::create_directory(dir));
        const auto file = dir / "工作笔记.strata";
        EXPECT(field->SetText("工作笔记"));
        pick({}, true);
        EXPECT(field->GetText() == "工作笔记");
        pick(dir / "不存在");
        EXPECT(!first.disk_ && std::filesystem::is_empty(dir));
        const auto occupied = dir / "保留.strata";
        std::ofstream(occupied) << "preserve";
        EXPECT(field->SetText("保留"));
        pick(dir);
        EXPECT(!first.disk_ && ReadSetting(occupied) == "preserve");
        EXPECT(field->SetText("工作笔记"));
        pick(dir, true);
        EXPECT(first.disk_ && first.selected_ == "工作笔记" && !first.modal_);
        EXPECT(first.message_ == Text("folderUnavailable") && !first.disk_->Connection());
        EXPECT(first.disk_->Path() == file && std::filesystem::is_regular_file(file));
        SUCCESSFUL(first.disk_->Close());
        first.Select(nullptr);
        first.disks_.clear();
        mode = UI::FilePickerMode::OPEN_FILE;
        EXPECT(field->SetText(""));
        pick({});
        EXPECT(!first.disk_);
        pick(dir / "不存在.strata");
        EXPECT(!first.disk_ && !std::filesystem::exists(dir / "不存在.strata"));
        pick(file);
        EXPECT(first.disk_ && first.disk_->Path() == file && !first.disk_->Connection());
        std::vector<std::string> names;
        SUCCESSFUL(first.disk_->List(names));
        EXPECT(names.size() == 1 && names.front() == "工作笔记");
        SUCCESSFUL(first.disk_->Close());
        std::puts(
            "PASS first run, chosen destination, extension, cancellation, exclusive create and "
            "existing file reopen");
    }
    Desktop desktop(*app, runtime, plugins, license, preferences);
    desktop.desktop_directory_ = folder / "Desktop";
    auto window                = std::make_shared<TestWindow>();
    desktop.window_            = window;
    SUCCESSFUL(desktop.AddDisk(folder / "体验盘.strata", true));
    for (auto name :
         {"山野影像", "品牌设计", "个人文档", "开发项目", "视频制作", "音乐素材", "归档资料"}) {
        SUCCESSFUL(desktop.disk_->Catalog().CreateWorkspace(name));
        SUCCESSFUL(desktop.disk_->Use(name, [&](Workspace& space) {
            SUCCESSFUL(space.CreateDirectory("/项目资料"));
            for (auto label : {"导入项目资料", "整理工作清单", "确认交付内容"}) {
                SUCCESSFUL(space.WriteFile("/项目记录.md", label));
                SUCCESSFUL(space.WriteFile("/Portfolio.pdf", label));
                SUCCESSFUL(space.WriteFile("/budget.csv", label));
                SUCCESSFUL(space.WriteFile("/项目资料/readme.txt", label));
                SUCCESSFUL(SaveVersion(space, label, "时光小口袋 · 体验盘"));
            }
            return Status::SUCCESS;
        }));
    }
    auto host    = UI::ElementHost::Attach(window, desktop.Build());
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1060, 670));
    EXPECT(host && surface);
    auto savePixels = [](const std::filesystem::path& path,
                         const sk_sp<SkSurface>&      surface,
                         bool                         verify) {
        SkPixmap pixels;
        EXPECT(surface->peekPixels(&pixels));
        auto url = CFURLCreateFromFileSystemRepresentation(
            nullptr, reinterpret_cast<const UInt8*>(path.c_str()), path.native().size(), false);
        auto destination = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, nullptr);
        auto color       = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        auto provider =
            CGDataProviderCreateWithData(nullptr, pixels.addr(), pixels.computeByteSize(), nullptr);
        auto image = CGImageCreate(
            pixels.width(),
            pixels.height(),
            8,
            32,
            pixels.rowBytes(),
            color,
            pixels.colorType() == kRGBA_8888_SkColorType
                ? static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) |
                      kCGBitmapByteOrder32Big
                : static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst) |
                      kCGBitmapByteOrder32Host,
            provider,
            nullptr,
            false,
            kCGRenderingIntentDefault);
        EXPECT(image && destination);
        CGImageDestinationAddImage(destination, image, nullptr);
        EXPECT(CGImageDestinationFinalize(destination));
        CGImageRelease(image);
        CFRelease(destination);
        if (verify) {
            // Decode the saved PNG so a red/blue channel mix-up cannot pass a surface-only
            // assertion.
            auto source = CGImageSourceCreateWithURL(url, nullptr);
            EXPECT(source);
            auto decoded = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
            EXPECT(decoded);
            auto context = CGBitmapContextCreate(
                nullptr,
                1060,
                670,
                8,
                0,
                color,
                static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast) |
                    kCGBitmapByteOrder32Big);
            EXPECT(context);
            CGContextDrawImage(context, CGRectMake(0, 0, 1060, 670), decoded);
            const auto* rgba   = static_cast<const unsigned char*>(CGBitmapContextGetData(context));
            const auto* button = rgba + 78 * CGBitmapContextGetBytesPerRow(context) + 653 * 4;
            EXPECT(SkColorSetARGB(button[3], button[0], button[1], button[2]) == kAccent);
            EXPECT(pixels.getColor(400, 154) != kCanvas && pixels.getColor(400, 153) == kCanvas);
            EXPECT(pixels.getColor(600, 168) == kSelected && pixels.getColor(600, 206) == kCanvas);
            EXPECT(pixels.getColor(203, 45) == kRule && pixels.getColor(779, 77) == kRule);
            EXPECT(
                pixels.getColor(778, 553) == kCanvas && pixels.getColor(779, 553) == kRule &&
                pixels.getColor(780, 553) == kCanvas);
            CGContextRelease(context);
            CGImageRelease(decoded);
            CFRelease(source);
            std::puts(
                "PASS PNG round trip, #3484fa, 204px sidebar, 54px row pitch and detail rail");
        }
        CGDataProviderRelease(provider);
        CGColorSpaceRelease(color);
        CFRelease(url);
    };
    auto render = [&](const char* name) {
        host->Draw(*surface->getCanvas(), {surface->width(), surface->height(), 1, 60});
        const auto path = folder / (std::string(name) + ".png");
        savePixels(path, surface, std::string_view(name) == "home");
    };
    savePixels(folder / "first-run.png", firstRun, false);
    {
        constexpr auto vector = R"svg(<?xml version="1.0"?>
          <svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 80 40">
            <rect width="40" height="40" fill="#80cf44"/>
          </svg>)svg";
        SkISize        natural;
        const auto     image = DecodeArtwork(vector, 160, &natural);
        EXPECT(image && natural == SkISize::Make(80, 40));
        EXPECT(image->width() == 160 && image->height() == 80);
        SkPixmap pixels;
        EXPECT(image->peekPixels(&pixels) && pixels.getColor(34, 24) == 0xff80cf44);
        EXPECT(pixels.getColor(128, 6) == SK_ColorTRANSPARENT);
        EXPECT(!DecodeArtwork("<svg><rect", 160, nullptr));
        EXPECT(!DecodeArtwork("<!ENTITY test 'x'><svg/>", 160, nullptr));
        EXPECT(!DecodeArtwork(vector, 2049, nullptr));
        auto symbol =
            DecodeArtwork(R"(<svg viewBox="0 0 50 50"><circle cx="25" cy="25" r="12"/></svg>)", 80);
        EXPECT(symbol && SkColorGetR(ArtworkBackdrop(*symbol)) > 200);
        EXPECT(SkColorGetR(ArtworkBackdrop(*image)) < 50);
        std::ifstream     input(folder / "first-run.png", std::ios::binary);
        const std::string png(std::istreambuf_iterator<char>{input}, {});
        const auto        photo = DecodeArtwork(png, 212, &natural);
        EXPECT(photo && natural == SkISize::Make(1060, 670));
        EXPECT(photo->width() == 212 && photo->height() == 134);
        std::ifstream source(
            PocketFolder::Platform::Assets() / "images/pocket-folder.png", std::ios::binary);
        const auto logo =
            DecodeArtwork(std::string(std::istreambuf_iterator<char>(source), {}), 256);
        EXPECT(logo && logo->width() == 256 && logo->height() == 256 && logo->peekPixels(&pixels));
        const auto blue = pixels.getColor(64, 95);
        const auto gold = pixels.getColor(128, 135);
        EXPECT(SkColorGetB(blue) > SkColorGetR(blue) + 100);
        EXPECT(SkColorGetR(gold) > SkColorGetB(gold) + 100);
        EXPECT(SkColorGetA(pixels.getColor(4, 4)) == 0);
        std::puts("PASS image channel order, alpha and vertical orientation");
        std::puts("PASS SVG viewBox, transparency, malformed input, PNG downsampling");
    }
    render("home");
    {
        auto samples = std::make_shared<Group>();
        samples->SetSize("448", "64");
        samples->SetBackground(kCanvas);
        auto row = Box(*samples, 0, true);
        for (std::size_t color = 0; color < Disk::color_count_; ++color) {
            WorkspaceArt(*row, color, 64);
        }
        auto test  = UI::ElementHost::Attach(std::make_shared<TestWindow>(), samples);
        auto atlas = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(448, 64));
        EXPECT(test && atlas);
        test->Draw(*atlas->getCanvas(), {448, 64, 1, 60});
        SkPixmap colors;
        EXPECT(atlas->peekPixels(&colors));
        savePixels(folder / "workspace-palette.png", atlas, false);
        for (std::size_t color = 0; color < Disk::color_count_; ++color) {
            EXPECT(colors.getColor(64 * color + 12, 36) == FolderColor(color));
        }
        std::puts("PASS fixed branch and seven selectable colors");
    }
    {
        /*
         * Hold the view tree and window size constant. The toolbar beyond the
         * sidebar and the entire inspector must be identical on every frame.
         */
        auto pane  = desktop.sidebar_pane_.lock();
        auto frame = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(2120, 1340));
        EXPECT(pane && frame);
        frame->getCanvas()->scale(2, 2);
        window->paced_ = true;
        SkPixmap   pixels;
        const auto paint = [&] {
            host->Draw(*frame->getCanvas(), {2120, 1340, 2, 120});
            EXPECT(frame->peekPixels(&pixels));
        };
        paint();
        const auto*                first = pixels.addr32();
        std::vector<std::uint32_t> reference(first, first + 2120 * 1340);
        unsigned                   frames = 0, drift = 0, toolbar = 0, actions = 0;
        unsigned                   intermediate = 0, moving = 0;
        for (const bool expanded : {false, true}) {
            pane->Show(expanded, true);
            const auto start    = std::chrono::steady_clock::now();
            float      previous = expanded ? 0 : 204;
            do {
                paint();
                const auto width = pane->IsVisible() ? pane->GetBounds().width() : 0;
                EXPECT(expanded ? width >= previous : width <= previous);
                previous         = width;
                const auto moved = [&](int x, int y, int endX, int endY) {
                    for (int line = y * 2; line < 2 * endY; ++line) {
                        if (std::memcmp(
                                reference.data() + line * 2120 + 2 * x,
                                pixels.addr32(2 * x, line),
                                (endX - x) * 2 * sizeof(std::uint32_t)) != 0) {
                            return true;
                        }
                    }
                    return false;
                };
                if (width > 0 && width < 204) {
                    ++intermediate;
                }
                // Undo only the measured translation. Glyphs, colors and vertical
                // baselines inside each moving row should remain byte-identical.
                for (int line = 156 * 2; line < 194 * 2; ++line) {
                    if (std::memcmp(
                            reference.data() + line * 2120 + 2 * 228,
                            pixels.addr32(2 * (static_cast<int>(width) + 24), line),
                            118 * 2 * sizeof(std::uint32_t))) {
                        ++moving;
                        break;
                    }
                }
                toolbar += moved(208, 0, 1060, 45);
                actions += moved(468, 48, 775, 104);
                drift += moved(779, 46, 1060, 637);
                ++frames;
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            } while (std::chrono::steady_clock::now() - start < std::chrono::milliseconds(275));
            EXPECT(previous == (expanded ? 204 : 0));
        }
        std::printf(
            "Sidebar 2x frames=%u toolbar=%u actions=%u inspector=%u\n",
            frames,
            toolbar,
            actions,
            drift);
        std::printf("Moving row intermediate=%u pixel mismatches=%u\n", intermediate, moving);
        window->paced_ = false;
        EXPECT(intermediate > 4 && !moving && !drift && !toolbar && !actions);
    }
    using Type = UI::PointerEvent::Type;
    {
        /*
         * Cover the traffic-light inset, toolbar gaps and the upper and lower margins
         * of the path label. A move cannot begin on search or either panel control.
         */
        auto press = [&](float x, float y, bool move) {
            const auto before = window->moves_;
            window->Send({Type::DOWN, x, y});
            window->Send({Type::UP, x, y});
            EXPECT(window->moves_ == before + move);
        };
        const auto tree  = host->GetRoot();
        auto&      root  = static_cast<Group&>(*tree);
        auto       left  = root.FindViewById("sidebar-pane");
        auto       right = root.FindViewById("inspector-pane");
        EXPECT(left && right);
        press(74, 22, true);
        press(119, 22, true);
        press(212, 18, true);
        for (float y : {2.f, 22.f, 43.f}) {
            press(653, y, true);
        }
        press(850, 22, false);
        press(904, 22, false);
        press(600, 105, false);
        press(96, 23, false);
        host->Draw(*surface->getCanvas(), {1060, 670, 1, 60});
        EXPECT(!desktop.sidebar_ && !left->IsVisible());
        press(119, 20, true);
        press(96, 23, false);
        press(1025, 22, false);
        host->Draw(*surface->getCanvas(), {1060, 670, 1, 60});
        EXPECT(desktop.sidebar_ && !desktop.details_ && !right->IsVisible());
        EXPECT(desktop.Shortcut({.symbol_ = 'i', .pressed_ = true, .super_ = true}));
        host->Draw(*surface->getCanvas(), {1060, 670, 1, 60});
        EXPECT(desktop.details_ && left->IsVisible() && right->IsVisible());
        EXPECT(
            tree == host->GetRoot() && left->GetBounds().width() == 204 &&
            right->GetBounds().width() == 281);
        std::puts(
            "PASS caption gaps, protected search and controls, reduced motion and stable panes");
    }
    {
        UI::WindowOptions options;
        options.height_     = 670;
        options.min_height_ = 612;
        PocketFolder::Platform::ConfigureClientFrame(options);
        EXPECT(options.borderless_ && options.height_ == 706 && options.min_height_ == 648);
        auto frame            = std::make_shared<TestWindow>(options.height_);
        desktop.window_       = frame;
        desktop.client_frame_ = true;
        auto client           = UI::ElementHost::Attach(frame, desktop.Build());
        auto pixels           = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1060, 706));
        EXPECT(client && pixels);
        auto draw  = [&] { client->Draw(*pixels->getCanvas(), {1060, 706, 1, 60}); };
        auto click = [&](float x, float y) {
            frame->Send({Type::MOVE, x, y});
            frame->Send({Type::DOWN, x, y});
            frame->Send({Type::UP, x, y});
        };
        bool veto = false;
        frame->SetCloseHandler([&] {
            veto = true;
            return false;
        });
        draw();
        savePixels(folder / "client-home.png", pixels, false);
        auto color = [&](int x, int y) {
            SkPixmap raster;
            EXPECT(pixels->peekPixels(&raster));
            return raster.getColor(x, y);
        };
        /*
         * The disk picker now precedes workspace navigation. Find the client selection
         * bar below that picker instead of depending on the number of mounted disks.
         */
        auto openDisk = static_cast<Group&>(*client->GetRoot()).FindViewById("sidebar-open-disk");
        EXPECT(openDisk != nullptr);
        int markerY = 0;
        for (int y = 80; y < 510 && !markerY; ++y) {
            if (color(11, y) == 0xff68abff) {
                markerY = y;
            }
        }
        EXPECT(markerY > openDisk->GetBounds().bottom() + 36 && color(225, 215) == 0xff66b1ff);
        EXPECT(color(203, 36) == kRule && color(779, 82) == kRule);
        const auto initial = client->GetRoot();
        EXPECT(client->OnTextInput(UI::MakeTextCommand(UI::TextCommand::DOWN)));
        frame->Send({Type::MOVE, 650, 15});
        draw();
        EXPECT(desktop.selected_ == "品牌设计" && initial == client->GetRoot());
        savePixels(folder / "client-selected.png", pixels, false);
        EXPECT(color(225, 215) != 0xff66b1ff && color(225, 269) == 0xff66b1ff);
        EXPECT(client->OnTextInput(UI::MakeTextCommand(UI::TextCommand::UP)));
        EXPECT(desktop.selected_ == "个人文档");
        auto maximize = static_cast<Group&>(*client->GetRoot()).FindViewById("captionMaximize");
        EXPECT(maximize && maximize->RequestFocus());
        draw();
        savePixels(folder / "client-keyboard.png", pixels, false);
        EXPECT(color(969, 12) == 0xff6da8ff);
        EXPECT(client->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
        EXPECT(frame->action_ == UI::WindowFrameAction::TOGGLE_MAXIMIZE);
        click(945, 18);
        EXPECT(frame->action_ == UI::WindowFrameAction::MINIMIZE);
        click(991, 18);
        EXPECT(frame->action_ == UI::WindowFrameAction::TOGGLE_MAXIMIZE);
        frame->Send({Type::MOVE, 1037, 18});
        draw();
        EXPECT(color(1048, 8) == 0xffc42b39 && color(969, 12) == kCanvas);
        savePixels(folder / "client-hover.png", pixels, false);
        click(1037, 18);
        EXPECT(veto && !frame->IsClosed());
        click(239, 58);
        EXPECT(!desktop.sidebar_);
        EXPECT(client->SetRoot(desktop.Build()));
        draw();
        click(35, 58);
        EXPECT(desktop.sidebar_);
        desktop.window_       = window;
        desktop.client_frame_ = false;
        EXPECT(host->SetRoot(desktop.Build()));
        render("home");
        std::puts(
            "PASS 1060x706 client caption, minimize, maximize toggle, close veto and sidebar round "
            "trip");
    }
    if (std::getenv("POCKET_LATENCY_TEST")) {
        using Clock = std::chrono::steady_clock;
        auto timed  = [&](const char* label, auto operation) {
            std::vector<double> samples;
            for (int i = 0; i < 64; ++i) {
                const auto start = Clock::now();
                operation(i);
                const auto elapsed =
                    std::chrono::duration<double, std::milli>(Clock::now() - start);
                if (i >= 4) {
                    samples.push_back(elapsed.count());
                }
            }
            std::sort(samples.begin(), samples.end());
            std::printf(
                "%s milliseconds n=60 median=%.3f p95=%.3f max=%.3f\n",
                label,
                samples[29],
                samples[56],
                samples.back());
        };
        auto draw = [&] { host->Draw(*surface->getCanvas(), {1060, 670, 1, 60}); };
        timed("switch + draw", [&](int i) {
            EXPECT(host->OnTextInput(
                UI::MakeTextCommand(i % 2 ? UI::TextCommand::UP : UI::TextCommand::DOWN)));
            draw();
            EXPECT(desktop.selected_ == (i % 2 ? "个人文档" : "品牌设计"));
        });
        timed("hover + draw", [&](int i) {
            window->Send({Type::MOVE, 390, i % 2 ? 286.f : 234.f});
            draw();
        });
        timed("rebuild + draw", [&](int) {
            EXPECT(host->SetRoot(desktop.Build()));
            draw();
        });
        auto retina = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(2120, 1340));
        EXPECT(retina != nullptr);
        retina->getCanvas()->scale(2, 2);
        timed("switch + draw 2x", [&](int i) {
            EXPECT(host->OnTextInput(
                UI::MakeTextCommand(i % 2 ? UI::TextCommand::UP : UI::TextCommand::DOWN)));
            host->Draw(*retina->getCanvas(), {2120, 1340, 2, 60});
            EXPECT(desktop.selected_ == (i % 2 ? "个人文档" : "品牌设计"));
        });
        auto dimmer = desktop.dimmer_.lock();
        EXPECT(dimmer && !dimmer->IsVisible());
        timed("modal backdrop 2x", [&](int) {
            dimmer->SetVisible(true);
            host->Draw(*retina->getCanvas(), {2120, 1340, 2, 60});
            dimmer->SetVisible(false);
        });
        dimmer->SetVisible(true);
        render("modal-background");
        dimmer->SetVisible(false);
        timed(
            "after modal 2x", [&](int) { host->Draw(*retina->getCanvas(), {2120, 1340, 2, 60}); });
        EXPECT(host->SetRoot(desktop.Build()));
        draw();
    }
    window->Send({Type::MOVE, 390, 234});
    render("hover");
    {
        SkPixmap pixels;
        EXPECT(surface->peekPixels(&pixels));
        EXPECT(pixels.getColor(400, 202) != kCanvas);
        EXPECT(pixels.getColor(400, 205) == 0xff292929);
        for (const int y : {203, 204, 206, 207}) {
            EXPECT(pixels.getColor(400, y) == kCanvas);
        }
        EXPECT(pixels.getColor(400, 215) != kCanvas);
        std::puts("PASS two-point gaps above and below the selected and hovered row separator");
    }
    auto initial = host->GetRoot();
    EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::DOWN)));
    render("selection");
    EXPECT(desktop.selected_ == "品牌设计" && initial == host->GetRoot());
    EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::DOWN)));
    EXPECT(desktop.selected_ == "山野影像");
    EXPECT(desktop.Shortcut({.symbol_ = 'f', .pressed_ = true, .super_ = true}));
    EXPECT(host->OnTextInput({.type_ = UI::TextInputEvent::Type::COMMIT, .text_ = u"设计"}));
    render("search");
    {
        SkPixmap pixels;
        EXPECT(surface->peekPixels(&pixels));
        EXPECT(pixels.getColor(400, 154) != kCanvas && pixels.getColor(400, 259) == kCanvas);
    }
    EXPECT(desktop.query_ == "设计" && desktop.selected_ == "品牌设计");
    window->Send({Type::DOWN, 980, 23});
    window->Send({Type::UP, 980, 23});
    EXPECT(
        desktop.query_.empty() && desktop.search_->GetText().empty() &&
        !desktop.clear_search_->IsVisible());
    EXPECT(host->OnTextInput({.type_ = UI::TextInputEvent::Type::COMMIT, .text_ = u"设计"}));
    EXPECT(desktop.query_ == "设计" && desktop.clear_search_->IsVisible());
    desktop.grid_ = true;
    EXPECT(host->SetRoot(desktop.Build()));
    render("grid");
    EXPECT(desktop.search_->GetText() == "设计");
    EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ESCAPE)));
    EXPECT(desktop.query_.empty());
    {
        auto&      root    = static_cast<Group&>(*host->GetRoot());
        const auto control = [&](const std::string& id) {
            auto item = root.FindViewById(id);
            EXPECT(item != nullptr);
            return item;
        };
        render("workspace-grid");
        EXPECT(desktop.workspace_count_->GetText() == "7 个工作区  ·  0 个有改动");
        for (unsigned i = 0; i < 7; ++i) {
            const auto id    = std::to_string(i);
            auto       state = std::dynamic_pointer_cast<Group>(control("edit-state-" + id));
            auto       meta = std::dynamic_pointer_cast<UI::Label>(control("workspace-meta-" + id));
            EXPECT(state && state->GetChildren().empty());
            EXPECT(meta && meta->GetText() == "54 B · 3 个版本");
        }
        const auto row = [&](int i) {
            return control("workspace-row-" + std::to_string(i))->GetBounds();
        };
        EXPECT(row(0).width() >= 171 && row(0).width() <= 173 && row(0).height() == 150);
        EXPECT(row(3).top() - row(0).top() == 158 && row(2).top() == row(0).top());
        auto resize = [&](int width) {
            auto target = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, 670));
            EXPECT(target != nullptr);
            host->Draw(*target->getCanvas(), {width, 670, 1, 60});
        };
        resize(950);
        EXPECT(row(2).top() > row(1).top() && row(0).width() >= 150);
        resize(1280);
        EXPECT(row(3).top() == row(0).top() && row(4).top() > row(0).top());
        resize(1060);
        EXPECT(row(3).top() > row(2).top());
        window->Send({Type::MOVE, 318, 192});
        EXPECT(control("workspace-more-0")->GetOpacity() == 1.f);
        EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::LEFT)));
        EXPECT(desktop.selected_ == "个人文档");
        auto key = [&](UI::TextCommand command) {
            EXPECT(host->OnTextInput(UI::MakeTextCommand(command)));
        };
        key(UI::TextCommand::RIGHT);
        EXPECT(desktop.selected_ == "品牌设计");
        key(UI::TextCommand::DOWN);
        EXPECT(desktop.selected_ == "归档资料");
        key(UI::TextCommand::UP);
        EXPECT(desktop.selected_ == "品牌设计");
        EXPECT(desktop.Shortcut({.symbol_ = 'f', .pressed_ = true, .super_ = true}));
        EXPECT(host->OnTextInput(
            {.type_ = UI::TextInputEvent::Type::COMMIT, .text_ = u"不存在的工作区"}));
        render("workspace-empty");
        EXPECT(control("workspace-empty")->IsVisible() && !desktop.workspace_visible_);
        EXPECT(desktop.workspace_count_->GetText() == "0 个工作区");
        EXPECT(!desktop.Shortcut({.symbol_ = 's', .pressed_ = true, .super_ = true}));
        EXPECT(control("workspace-reset")->RequestFocus());
        key(UI::TextCommand::ACTIVATE);
        EXPECT(desktop.query_.empty() && desktop.workspace_visible_);
        EXPECT(!control("workspace-empty")->IsVisible() && desktop.selected_ == "品牌设计");
        std::puts(
            "PASS grid edit state, seven metadata labels, 2/3/4 columns, hover menu, arrow "
            "navigation, no hidden save and clear search");
    }
    const char* labels[]         = {"list", "history", "mounts", "doctor", "settings", "plans"};
    desktop.grid_                = false;
    std::int64_t initialSnapshot = 0;
    for (auto locale : {"zh", "en"}) {
        EXPECT(SetLanguage(locale));
        for (auto page :
             {Page::SPACES,
              Page::HISTORY,
              Page::MOUNTS,
              Page::DOCTOR,
              Page::SETTINGS,
              Page::PLANS}) {
            desktop.page_ = page;
            EXPECT(host->SetRoot(desktop.Build()));
            const auto label = std::string(locale) + "-" + labels[static_cast<unsigned>(page)];
            render(label.c_str());
            auto normal = surface;
            surface     = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(950, 612));
            EXPECT(surface != nullptr);
            render(("small-" + label).c_str());
            if (page == Page::SPACES) {
                auto& root   = static_cast<Group&>(*host->GetRoot());
                auto  create = root.FindViewById("workspace-new");
                EXPECT(
                    create &&
                    create->GetBounds().right() <= create->GetParent()->GetBounds().width() + .5f);
                auto name = root.FindViewById("sort-name");
                EXPECT(name && name->GetParent()->GetBounds().width() >= 102);
                auto content = root.FindViewById("recent-content");
                auto live    = root.FindViewById("recent-live");
                EXPECT(content && live && content->GetBounds().top() >= 0);
                auto* first = live->GetParent();
                EXPECT(first && first->GetBounds().top() == 0 && first->GetBounds().height() == 48);
                EXPECT(content->GetParent()->GetBounds().height() >= 48);
                float x = 0, y = 0;
                for (auto* node = first; node; node = node->GetParent()) {
                    x += node->GetBounds().left();
                    y += node->GetBounds().top();
                }
                window->Send({Type::MOVE, x + 34, y + 20});
                render((std::string(locale) + "-recent-hover").c_str());
                SkPixmap hover;
                EXPECT(surface->peekPixels(&hover));
                EXPECT(hover.getColor(x + 110, y + 2) == kControl);
                EXPECT(hover.getColor(x, y) == kCanvas);
                EXPECT(hover.getColor(x + 110, y + 45) == kControl);
                window->Send({Type::MOVE, 0, 0});
            }
            surface = normal;
            host->Draw(*surface->getCanvas(), {1060, 670, 1, 60});
            if (page == Page::SETTINGS) {
                for (auto tab : {SettingsTab::GENERAL, SettingsTab::STORAGE, SettingsTab::ABOUT}) {
                    desktop.settings_tab_ = tab;
                    EXPECT(host->SetRoot(desktop.Build()));
                    const auto name = std::string(locale) + "-" +
                                      (tab == SettingsTab::GENERAL   ? "general"
                                       : tab == SettingsTab::STORAGE ? "storage"
                                                                     : "about");
                    render(name.c_str());
                    surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(950, 612));
                    render(("small-" + name).c_str());
                    surface = normal;
                    host->Draw(*surface->getCanvas(), {1060, 670, 1, 60});
                    if (tab == SettingsTab::GENERAL && Language() == "zh") {
                        const bool original = desktop.motion_;
                        auto item = static_cast<Group&>(*host->GetRoot()).FindViewById("motion");
                        EXPECT(item && item->RequestFocus());
                        for (bool expected : {!original, original}) {
                            EXPECT(
                                host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
                            EXPECT(
                                desktop.motion_ == expected &&
                                preferences.Get("motion") == (expected ? "on" : "off"));
                        }
                    }
                }
                desktop.settings_tab_ = SettingsTab::WORKSPACE;
            }
            if (page == Page::HISTORY) {
                const auto initialVersion = desktop.revision_;
                initialSnapshot           = initialVersion;
                window->Send({Type::DOWN, 380, 217});
                window->Send({Type::UP, 380, 217});
                window->Send({Type::MOVE, 536, 217});
                render("history-select");
                /*
                 * Read a blank part of the selected row while the pointer remains over
                 * it. A misinterpreted eight-digit color used to produce bright yellow.
                 */
                SkPixmap hover;
                EXPECT(surface->peekPixels(&hover));
                const auto fill = hover.getColor(535, 217);
                EXPECT(fill == 0xff2c3e54 || fill == 0xff253447);
                EXPECT(desktop.revision_ != initialVersion);
                const auto middle = desktop.revision_;
                window->Send({Type::DOWN, 242, 169});
                EXPECT(desktop.revision_ == initialVersion);
                window->Send({Type::MOVE, 530, 277});
                const auto oldest = desktop.revision_;
                EXPECT(oldest && oldest != middle && oldest != initialVersion);
                window->Send({Type::MOVE, 600, 223});
                EXPECT(desktop.revision_ == middle);
                window->Send({Type::CANCEL});
                window->Send({Type::MOVE, 242, 277});
                EXPECT(desktop.revision_ == middle && !desktop.modal_);
                window->Send({Type::DOWN, 242, 277});
                EXPECT(desktop.revision_ == oldest);
                window->Send({Type::UP, 242, 223});
                EXPECT(desktop.revision_ == middle);
                std::puts("PASS history rail pointer capture, moving outside, cancel and release");
                EXPECT(desktop.Shortcut({.symbol_ = 'f', .pressed_ = true, .super_ = true}));
                auto query = [&](const std::u16string& text) {
                    desktop.search_->SetSelection(0, 999);
                    EXPECT(host->OnTextInput(
                        {.type_ = UI::TextInputEvent::Type::COMMIT, .text_ = text}));
                };
                auto view = [&](const char* id) {
                    return static_cast<Group&>(*host->GetRoot()).FindViewById(id);
                };
                query(u"不存在");
                render((std::string(locale) + "-history-none").c_str());
                EXPECT(
                    view("history-empty")->IsVisible() &&
                    desktop.history_count_->GetText().starts_with("0 "));
                const auto  blank = std::static_pointer_cast<Group>(view("history-empty"));
                const auto& parts = blank->GetChildren();
                EXPECT(!view("history-list")->IsVisible() && blank->GetBounds().height() > 300);
                EXPECT(
                    std::abs(
                        parts.front()->GetBounds().top() + parts.back()->GetBounds().bottom() -
                        blank->GetBounds().height()) <= 1);
                query(u"确认交付");
                EXPECT(desktop.revision_ == initialVersion && !view("history-empty")->IsVisible());
                auto comparison = std::dynamic_pointer_cast<UI::Label>(view("diff-previous"));
                EXPECT(
                    comparison &&
                    comparison->GetText().find("v" + std::to_string(middle)) != std::string::npos);
                query(u"体验盘");
                EXPECT(desktop.history_count_->GetText().starts_with("3 "));
                EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::DOWN)));
                EXPECT(desktop.revision_ == middle);
                EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::UP)));
                EXPECT(desktop.revision_ == initialVersion);
                const auto id = std::to_string(middle);
                query(u"V" + std::u16string(id.begin(), id.end()));
                EXPECT(
                    desktop.revision_ == middle &&
                    desktop.history_count_->GetText().starts_with("1 "));
                render((std::string(locale) + "-history-filter").c_str());
                EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ESCAPE)));
                EXPECT(desktop.history_query_.empty() && desktop.revision_ == middle);
                auto chooseWorkspace = [&](const char* id) {
                    auto target = view(id);
                    EXPECT(target && target->RequestFocus());
                    EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
                    EXPECT(host->SetRoot(desktop.Build()));
                };
                chooseWorkspace("history-space-0");
                EXPECT(desktop.selected_ == desktop.names_.front() && desktop.revision_ > 0);
                chooseWorkspace("history-space-1");
                EXPECT(desktop.selected_ == "品牌设计");
                desktop.sidebar_ = false;
                EXPECT(host->SetRoot(desktop.Build()));
                auto picker = std::dynamic_pointer_cast<UI::ComboBox>(view("history-workspace"));
                EXPECT(picker && picker->SetSelectedIndex(0));
                EXPECT(desktop.selected_ == desktop.names_.front() && desktop.revision_ == 0);
                EXPECT(picker->SetSelectedIndex(1) && desktop.selected_ == "品牌设计");
                desktop.sidebar_ = true;
                EXPECT(host->SetRoot(desktop.Build()));
                std::puts(
                    "PASS version search by title, note and ID, no matches, unfiltered comparison, "
                    "arrow keys, Escape and workspace selection");
                desktop.revision_ = 0;
            }
        }
    }
    EXPECT(SetLanguage("zh"));
    auto& dir = desktop.disk_->directory_;
    for (auto version : {std::int64_t{0}, initialSnapshot}) {
        Browse(desktop, version, "/");
        while (dir.Loading()) {
            (void)dir.Poll();
        }
        EXPECT(dir.Names().size() == 4);
        EXPECT(host->SetRoot(desktop.Build()));
        render(version ? "snapshot-files" : "files");
        EXPECT(desktop.file_count_ && desktop.file_count_->GetText().starts_with("4 "));
        EXPECT(desktop.Shortcut({.symbol_ = 'f', .pressed_ = true, .super_ = true}));
        EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::DOWN)));
        EXPECT(desktop.file_selection_ == "budget.csv");
        EXPECT(desktop.Shortcut({.symbol_ = '1', .pressed_ = true, .super_ = true}));
        EXPECT(host->SetRoot(desktop.Build()));
        render(version ? "saved-grid" : "live-grid");
        EXPECT(desktop.grid_ && desktop.file_selection_ == "budget.csv");
        EXPECT(desktop.Shortcut({.symbol_ = '2', .pressed_ = true, .super_ = true}));
        EXPECT(host->SetRoot(desktop.Build()));
        EXPECT(!desktop.grid_ && desktop.file_selection_ == "budget.csv");
        EXPECT(desktop.Shortcut({.symbol_ = 'f', .pressed_ = true, .super_ = true}));
        for (auto query : {u"pdf", u"CSV", u"no-match", u"记录"}) {
            desktop.search_->SetSelection(0, 999);
            EXPECT(host->OnTextInput({.type_ = UI::TextInputEvent::Type::COMMIT, .text_ = query}));
            render(query == std::u16string_view(u"pdf") ? "pdf" : "filtered");
            const bool empty = query == std::u16string_view(u"no-match");
            EXPECT(desktop.file_count_->GetText().starts_with(empty ? "0 " : "1 "));
            EXPECT(
                bool(static_cast<Group&>(*host->GetRoot()).FindViewById("preview-file")) != empty);
        }
        EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ESCAPE)));
        EXPECT(desktop.file_query_.empty());
        Browse(desktop, version, "/项目资料");
        while (dir.Loading()) {
            (void)dir.Poll();
        }
        EXPECT(dir.Names().size() == 1 && dir.Names().front() == "readme.txt");
        EXPECT(host->SetRoot(desktop.Build()));
        render(version ? "version-subfolder" : "subfolder");
        SUCCESSFUL(dir.Close());
    }
    const auto copy = folder / "history.txt";
    SUCCESSFUL(desktop.disk_->Use(desktop.selected_, [&](Workspace& workspace) {
        return workspace.At(initialSnapshot).ExportFile("/项目资料/readme.txt", copy);
    }));
    std::ifstream exported(copy, std::ios::binary);
    std::string   bytes{std::istreambuf_iterator<char>(exported), {}};
    EXPECT(bytes == "确认交付内容");
    std::puts(
        "PASS desktop selection, keyboard, search, grid, Escape, six pages in two languages, live "
        "and retained files");
    // Exercise the same dialog builders and focus routing without activating AppKit.
    desktop.page_ = Page::SPACES;
    std::shared_ptr<UI::ElementHost> modalHost;
    int                              width = 0, height = 0;
    desktop.open_dialog_ = [&](UI::Application&,
                               UI::WindowOptions            options,
                               std::shared_ptr<UI::Element> frame,
                               std::function<void()>) {
        width = options.width_;
        EXPECT(
            options.owner_ == window &&
            (width == kFormWidth || width == kDiskFormWidth ||
             (width == kChangesWidth && desktop.page_ == Page::HISTORY)));
        EXPECT(options.extend_content_into_titlebar_ && options.hide_titlebar_buttons_);
        height = options.height_;
        EXPECT(height >= 150 && height <= 670);
        auto modal = std::make_shared<TestWindow>();
        modalHost  = UI::ElementHost::Attach(modal, std::move(frame));
        return modal;
    };
    for (auto locale : {"zh", "en"}) {
        EXPECT(SetLanguage(locale));
        EXPECT(host->SetRoot(desktop.Build()));
        auto root = std::static_pointer_cast<Group>(host->GetRoot());
        for (auto id :
             {"save", "mount", "disk", "workspace-new", "workspace-rename", "workspace-delete"}) {
            auto action = std::string_view(id);
            if (action == "save") {
                VersionDialog(desktop);
            } else if (action == "mount") {
                MountHelp(desktop);
            } else if (action == "disk") {
                DiskDialog(desktop, true);
            } else {
                auto button = root->FindViewById(id);
                EXPECT(button && button->RequestFocus());
                EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
            }
            EXPECT(modalHost && desktop.modal_);
            auto normal = surface;
            surface     = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
            host.swap(modalHost);
            render((std::string(locale) + "-dialog-" + id).c_str());
            auto frame  = std::static_pointer_cast<Group>(host->GetRoot());
            auto footer = frame->FindViewById("dialog-actions");
            EXPECT(
                footer && height - footer->GetBounds().bottom() >= 21 &&
                height - footer->GetBounds().bottom() <= 24);
            if (action == "workspace-new") {
                EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ENTER)));
                EXPECT(!desktop.modal_->IsClosed());
                render((std::string(locale) + "-dialog-error").c_str());
            }
            host.swap(modalHost);
            surface = normal;
            modalHost.reset();
            desktop.modal_.reset();
        }
    }
    EXPECT(SetLanguage("zh"));
    auto*      original  = desktop.disk_;
    const auto selection = desktop.selected_;
    auto       update    = [&] {
        auto& data = desktop.disk_->directory_;
        while (data.Loading()) {
            (void)data.Poll();
            std::this_thread::yield();
        }
        EXPECT(host->SetRoot(desktop.Build()));
        host->Draw(*surface->getCanvas(), {1060, 670, 1, 60});
    };
    auto activate = [](const auto& tree, const char* id) {
        auto target = static_cast<Group&>(*tree->GetRoot()).FindViewById(id);
        EXPECT(target && target->RequestFocus());
        EXPECT(tree->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
    };
    update();
    const auto previous = desktop.selected_;
    for (auto id :
         {"sort-editStatus",
          "sort-size",
          "sort-count",
          "sort-lastSaved",
          "sort-name",
          "sort-name"}) {
        activate(host, id);
        update();
        EXPECT(desktop.selected_ == previous);
    }
    EXPECT(desktop.order_ == WorkspaceOrder::NAME && desktop.descending_);
    window->Send({Type::DOWN, 390, 178});
    window->Send({Type::UP, 390, 178});
    /*
     * A row, a tile and Return must enter the exact live workspace without acquiring
     * a desktop connection. Verify real directory contents and the return path.
     */
    const auto checkLive = [&](std::string_view name) {
        EXPECT(
            desktop.page_ == Page::FILES && desktop.selected_ == name && desktop.version_ == 0 &&
            desktop.folder_ == "/" && !desktop.disk_->Connection());
        update();
        EXPECT(desktop.disk_->directory_.Names().size() == 4);
        desktop.Travel(false);
        update();
        EXPECT(desktop.page_ == Page::SPACES && desktop.selected_ == name);
    };
    EXPECT(
        desktop.page_ == Page::SPACES && desktop.selected_ == "音乐素材" &&
        !desktop.disk_->Connection());
    window->Send({Type::DOWN, 390, 178});
    window->Send({Type::UP, 390, 178});
    checkLive("音乐素材");
    activate(host, "sort-name");
    update();
    EXPECT(!desktop.descending_ && desktop.selected_ == "音乐素材");
    activate(host, "view-grid");
    update();
    window->Send({Type::DOWN, 318, 192});
    window->Send({Type::UP, 318, 192});
    EXPECT(
        desktop.page_ == Page::SPACES && desktop.selected_ == "个人文档" &&
        !desktop.disk_->Connection());
    window->Send({Type::DOWN, 318, 192});
    window->Send({Type::UP, 318, 192});
    checkLive("个人文档");
    activate(host, "view-list");
    update();
    EXPECT(host->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ENTER)));
    checkLive("个人文档");
    desktop.selected_ = "音乐素材";
    update();
    std::puts("PASS sortable change column, row, tile, Return and back without a mount");
    auto open = [&](const char* id) {
        activate(host, id);
        EXPECT(desktop.modal_ && modalHost);
        modalHost->Draw(*surface->getCanvas(), {width, height, 1, 60});
    };
    auto type = [&](const std::u16string& input) {
        EXPECT(modalHost->OnTextInput({.type_ = UI::TextInputEvent::Type::COMMIT, .text_ = input}));
    };
    auto submit = [&] {
        activate(modalHost, "dialog-submit");
        EXPECT(desktop.modal_->IsClosed());
        modalHost.reset();
        desktop.modal_.reset();
        update();
    };
    auto renderDialog = [&](const char* name) {
        auto normal = surface;
        surface     = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
        host.swap(modalHost);
        render(name);
        host.swap(modalHost);
        surface = normal;
    };
    auto waitForChanges = [&] {
        auto& disk   = *desktop.disk_;
        auto  until  = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        auto  status = Status::SUCCESS;
        while (disk.comparison_.Active()) {
            EXPECT(std::chrono::steady_clock::now() < until);
            (void)disk.Poll(status);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        SUCCESSFUL(status);
    };
    desktop.Go(Page::HISTORY);
    desktop.revision_ = 0;
    update();
    open("diff-all");
    EXPECT(desktop.disk_->comparison_.Active() && desktop.disk_->Close() == Status::BUSY);
    renderDialog("changes-loading");
    desktop.modal_->Close();
    modalHost.reset();
    desktop.modal_.reset();
    waitForChanges();
    open("diff-all");
    auto diffControl = [&](const char* id) {
        auto result = static_cast<Group&>(*modalHost->GetRoot()).FindViewById(id);
        EXPECT(result != nullptr);
        return result;
    };
    auto checkDiff = [&](std::size_t count) {
        auto caption = std::static_pointer_cast<UI::Label>(diffControl("change-count"));
        EXPECT(caption->GetText() == std::to_string(count) + " " + Text("changeTotal"));
    };
    auto changeQuery = std::static_pointer_cast<UI::TextField>(diffControl("change-search"));
    EXPECT(changeQuery->RequestFocus());
    type(u"PoRtFoLiO");
    waitForChanges();
    renderDialog("changes-filtered");
    checkDiff(1);
    EXPECT(
        std::static_pointer_cast<UI::Label>(diffControl("change-path"))->GetText() ==
        "Portfolio.pdf");
    changeQuery->SetSelection(0, 999);
    EXPECT(
        std::static_pointer_cast<UI::Label>(diffControl("change-total-1"))->GetText() ==
        Text("changeEdit") + " 1");
    type(u"丢失");
    checkDiff(0);
    EXPECT(diffControl("change-message")->IsVisible());
    renderDialog("changes-none");
    changeQuery->SetSelection(0, 999);
    type(u"项目");
    checkDiff(2);
    EXPECT(!diffControl("change-message")->IsVisible());
    EXPECT(diffControl("change-clear")->IsVisible());
    activate(modalHost, "change-clear");
    EXPECT(!diffControl("change-clear")->IsVisible());
    checkDiff(4);
    renderDialog("changes-all");
    changeQuery.reset();
    submit();
    desktop.Go(Page::SPACES);
    update();
    std::puts(
        "PASS close during comparison, reopen, filter before delivery, CJK and ASCII search, empty "
        "and restored rows");
    open("storage-guide");
    renderDialog("storage-guide");
    submit();
    desktop.Go(Page::MOUNTS);
    update();
    open("mount-help");
    renderDialog("mount-help");
    submit();
    auto& access = static_cast<Group&>(*host->GetRoot());
    EXPECT(access.FindViewById("mount-disk") && !access.FindViewById("mount-space-0"));
    EXPECT(!desktop.search_ && !desktop.disk_->Busy());
    if (std::getenv("POCKET_MOUNT_CONTROLS")) {
        auto wait = [&](bool ready) {
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (std::chrono::steady_clock::now() < limit) {
                Status status = Status::SUCCESS;
                (void)desktop.disk_->Poll(status);
                SUCCESSFUL(status);
                auto* service = desktop.disk_->Connection();
                if (ready ? (service && service->State() == Strata::Platform::MountState::MOUNTED)
                          : !service) {
                    update();
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            EXPECT(false);
        };
        const auto name = desktop.names_.front();
        const auto home = desktop.desktop_directory_;
        EXPECT(std::filesystem::create_directory(home));
        EXPECT(std::filesystem::create_directory(home / "体验盘"));
        const auto mountPath = std::filesystem::canonical(home) / "体验盘 (2)";
        const auto child     = mountPath / name;
        activate(host, "mount-disk");
        EXPECT(!desktop.modal_);
        wait(true);
        auto* mounted = desktop.disk_->Connection();
        EXPECT(mounted && mounted->Target() == mountPath.string());
        const auto    backing = mounted->DriverTarget();
        struct statfs folderStat{}, parentStat{}, driverStat{};
        EXPECT(!statfs(mountPath.c_str(), &folderStat) && !statfs(home.c_str(), &parentStat));
        EXPECT(!statfs(backing.c_str(), &driverStat));
        EXPECT(std::filesystem::is_directory(std::filesystem::symlink_status(mountPath)));
        EXPECT(std::string_view(folderStat.f_mntonname) == parentStat.f_mntonname);
        EXPECT((driverStat.f_flags & MNT_DONTBROWSE) != 0);
        EXPECT(
            std::filesystem::is_symlink(child) &&
            std::filesystem::equivalent(child, std::filesystem::path(backing) / name));
        EXPECT(desktop.InsideMount(std::filesystem::canonical(child)));
        std::puts("PASS public desktop directory, hidden drive and resolved workspace paths");
        EXPECT(mounted->TakeReveal().empty());
        EXPECT(desktop.InsideMount(child) && !desktop.InsideMount(home));
        render("mounted-volume");
        desktop.selected_ = name;
        desktop.Go(Page::SPACES);
        update();
        std::string revealed;
        desktop.show_folder_ = [&](const std::string& path) {
            revealed = path;
            return true;
        };
        activate(host, "folder-open");
        EXPECT(revealed == child.string() && desktop.disk_->MountCount() == 1);
        desktop.show_folder_ = PocketFolder::Platform::ShowFolder;
        auto checkEdits      = [&](bool edited) {
            auto& page  = static_cast<Group&>(*host->GetRoot());
            auto  state = std::dynamic_pointer_cast<Group>(page.FindViewById("edit-state-0"));
            EXPECT(state && state->GetChildren().size() == (edited ? 1u : 0u));
            if (edited) {
                EXPECT(
                    std::dynamic_pointer_cast<UI::SvgView>(state->GetChildren().front()) !=
                    nullptr);
            }
            EXPECT(page.FindViewById("folder-save")->IsEnabled() == edited);
            EXPECT(page.FindViewById("workspace-save-all")->IsEnabled() == edited);
        };
        checkEdits(false);
        {
            std::ofstream output(child / "external.txt");
            output << "external content";
            output.close();
            EXPECT(output.good());
        }
        EXPECT(desktop.disk_->PollEdits(desktop.names_));
        update();
        checkEdits(true);
        render("home-workspace");
        const auto dirtyCount = std::string(desktop.workspace_count_->GetText());
        EXPECT(dirtyCount.find("1 个有改动") != std::string::npos);
        activate(host, "view-grid");
        update();
        EXPECT(desktop.grid_ && desktop.workspace_count_->GetText() == dirtyCount);
        checkEdits(true);
        render("home-edited-grid");
        open("folder-save");
        auto& logSheet = static_cast<Group&>(*modalHost->GetRoot());
        EXPECT(!logSheet.FindViewById("dialog-single-line"));
        EXPECT(logSheet.FindViewById("version-note")->RequestFocus());
        type(u"外部文件\n更新内容");
        submit();
        checkEdits(false);
        EXPECT(desktop.workspace_count_->GetText().find("0 个有改动") != std::string::npos);
        activate(host, "view-list");
        update();
        checkEdits(false);
        std::puts(
            "PASS external edit, matching grid and list counts, save from grid, clean after "
            "returning to list");
        std::int64_t savedExternal = 0;
        SUCCESSFUL(desktop.disk_->Use(name, [&](Workspace& space) {
            std::vector<Strata::FileVersion> records;
            SUCCESSFUL(FileRecords(space, "/external.txt", 0, records));
            EXPECT(records.size() == 1);
            bool dirty = true;
            SUCCESSFUL(space.GetVersionState(dirty, savedExternal));
            EXPECT(!dirty && records.front().snapshot_.version_ == savedExternal);
            return Status::SUCCESS;
        }));
        EXPECT(std::filesystem::remove(child / "external.txt"));
        EXPECT(desktop.disk_->PollEdits(desktop.names_));
        update();
        checkEdits(true);
        SUCCESSFUL(desktop.disk_->Use(name, [&](Workspace& space) {
            std::vector<unsigned char> bytes;
            SUCCESSFUL(space.At(savedExternal).ReadFile("/external.txt", bytes));
            EXPECT(std::string(bytes.begin(), bytes.end()) == "external content");
            return Status::SUCCESS;
        }));
        std::puts(
            "PASS single-log save, shared file version ID, live deletion and exact historical "
            "bytes");
        std::vector<Strata::Snapshot> saved;
        SUCCESSFUL(
            desktop.disk_->Use(name, [&](Workspace& space) { return space.GetVersions(saved); }));
        EXPECT(saved.size() == 4 && saved[0].version_ == savedExternal);
        {
            auto owner     = std::make_shared<int>(1);
            bool delivered = false;
            SUCCESSFUL(desktop.disk_->comparison_.Start(
                desktop.disk_->Catalog(),
                mounted,
                name,
                saved[2].version_,
                saved[1].version_,
                owner,
                [&](Status status, Comparison changes) {
                    SUCCESSFUL(status);
                    EXPECT(changes.paths_.size() == 4 && changes.types_.size() == 4);
                    EXPECT(
                        std::all_of(
                            changes.types_.begin(), changes.types_.end(), [](ChangeType item) {
                                return item.kind_ == ChangeKind::MODIFIED;
                            }));
                    delivered = true;
                }));
            waitForChanges();
            EXPECT(delivered && desktop.disk_->Connection() == mounted);
            std::puts("PASS mounted version comparison preserved the active workspace handle");
        }
        desktop.Go(Page::HISTORY);
        desktop.revision_ = savedExternal;
        update();
        open("restore-version");
        EXPECT(
            static_cast<Group&>(*modalHost->GetRoot()).FindViewById("restore-protected") !=
            nullptr);
        renderDialog("restore-connected");
        submit();
        EXPECT(desktop.after_disconnect_ != nullptr);
        wait(false);
        EXPECT(!std::filesystem::exists(backing));
        auto resume = std::exchange(desktop.after_disconnect_, {});
        resume();
        EXPECT(!desktop.modal_ && desktop.disk_->Connection());
        wait(true);
        EXPECT(desktop.disk_->MountCount() == 1);
        std::ifstream restored(child / "external.txt");
        EXPECT(std::string(std::istreambuf_iterator<char>(restored), {}) == "external content");
        restored.close();
        SUCCESSFUL(desktop.disk_->Use(name, [&](Workspace& space) {
            std::vector<Strata::Snapshot> versions;
            SUCCESSFUL(space.GetVersions(versions));
            EXPECT(versions.size() == 5 && versions.front().label_ == Text("beforeRestore"));
            std::vector<unsigned char> bytes;
            EXPECT(
                space.At(versions.front().version_).ReadFile("/external.txt", bytes) ==
                Status::NOT_FOUND);
            return Status::SUCCESS;
        }));
        std::puts(
            "PASS connected restore with one confirmation, preserved draft and automatic "
            "reconnect");
        desktop.Go(Page::DOCTOR);
        update();
        render("doctor-busy");
        auto& inspection = original->inspection_;
        EXPECT(inspection.CheckConnected(mountPath.string() + ".stale") == Status::CONFLICT);
        EXPECT(!inspection.Active() && desktop.disk_->MountCount() == 1);
        open("doctor-check");
        renderDialog("doctor-connected");
        activate(modalHost, "dialog-close");
        EXPECT(desktop.modal_->IsClosed());
        modalHost.reset();
        desktop.modal_.reset();
        EXPECT(!inspection.Active() && desktop.disk_->MountCount() == 1);
        open("doctor-check");
        submit();
        EXPECT(inspection.Waiting() && desktop.Checking() && desktop.disk_->Online());
        EXPECT(desktop.disk_->StartMaintenance() == Status::BUSY);
        EXPECT(inspection.Start(Strata::Dev::DoctorMode::CHECK) == Status::BUSY);
        EXPECT(inspection.Detached(Status::SUCCESS) == Status::BUSY);
        wait(false);
        EXPECT(!inspection.Waiting() && !original->Online() && inspection.Active());
        EXPECT(!std::filesystem::exists(mountPath));
        while (!inspection.Poll()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        update();
        SUCCESSFUL(inspection.Report().status_);
        EXPECT(inspection.Reconnect() && inspection.Report().workspaces_ == 7);
        EXPECT(inspection.Detached(Status::SUCCESS) == Status::BUSY);
        render("doctor-connected-result");
        activate(host, "doctor-reopen");
        update();
        EXPECT(desktop.page_ == Page::SPACES && desktop.disk_ == original);
        wait(true);
        EXPECT(original->Connection()->Target() == mountPath.string());
        std::ifstream reopenedFile(child / "external.txt");
        EXPECT(std::string(std::istreambuf_iterator<char>(reopenedFile), {}) == "external content");
        reopenedFile.close();

        // The public folder is local. Refresh through the same disk notification as Desktop::Tick.
        const auto incoming = mountPath / "访达新建";
        EXPECT(std::filesystem::create_directory(incoming));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (std::chrono::steady_clock::now() < deadline) {
            Status status = Status::SUCCESS;
            if (original->Poll(status)) {
                SUCCESSFUL(status);
                update();
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        EXPECT(desktop.names_.size() == 8 && std::filesystem::is_symlink(incoming));
        EXPECT(desktop.workspace_count_->GetText().find("8 个工作区") != std::string::npos);
        EXPECT(desktop.selected_ == name);
        SUCCESSFUL(original->Catalog().DeleteWorkspace("访达新建"));
        update();
        EXPECT(desktop.names_.size() == 7 && !std::filesystem::is_symlink(incoming));
        std::puts(
            "PASS Finder workspace appears on the home page and app deletion removes its link");
        std::puts(
            "PASS connected doctor, stale path, cancel, single confirmation, exclusive offline "
            "check, remount and matching bytes");
        desktop.Go(Page::MOUNTS);
        update();
        open("disconnect-disk");
        submit();
        wait(false);
        EXPECT(!desktop.InsideMount(mountPath) && !std::filesystem::exists(mountPath));
        EXPECT(std::filesystem::is_empty(home / "体验盘"));
        std::puts(
            "PASS desktop collision, volume access, shared edits, comparison and clean disconnect");
    }
    desktop.Go(Page::DOCTOR);
    update();
    open("doctor-check");
    renderDialog("doctor-confirm");
    submit();
    EXPECT(!desktop.disk_->Online() && desktop.Checking() && desktop.disk_->Busy());
    EXPECT(desktop.update_inspection_ != nullptr);
    auto stop = static_cast<Group&>(*host->GetRoot()).FindViewById("doctor-stop");
    EXPECT(stop && stop->RequestFocus());
    desktop.update_inspection_(desktop.disk_->inspection_.Report());
    EXPECT(stop == static_cast<Group&>(*host->GetRoot()).FindViewById("doctor-stop"));
    render("doctor-running");
    while (!desktop.disk_->inspection_.Poll()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    update();
    EXPECT(!desktop.update_inspection_ && !desktop.disk_->inspection_.Reconnect());
    const auto report = desktop.disk_->inspection_.Report();
    std::printf(
        "Doctor workspaces=%llu snapshots=%llu files=%llu verified=%llu bytes\n",
        static_cast<unsigned long long>(report.workspaces_),
        static_cast<unsigned long long>(report.snapshots_),
        static_cast<unsigned long long>(report.files_),
        static_cast<unsigned long long>(report.verified_bytes_));
    SUCCESSFUL(report.status_);
    const auto expectedSnapshots = std::getenv("POCKET_MOUNT_CONTROLS") ? 23u : 21u;
    EXPECT(
        report.workspaces_ == 7 && report.snapshots_ == expectedSnapshots &&
        report.verified_bytes_ > 0);
    desktop.Go(Page::MOUNTS);
    update();
    EXPECT(desktop.page_ == Page::DOCTOR && !desktop.disk_->Online());
    render("doctor-complete");
    open("doctor-report");
    renderDialog("doctor-report");
    submit();
    SUCCESSFUL(desktop.AddDisk(folder / "体检副盘.strata", true));
    auto* second = desktop.disk_;
    SUCCESSFUL(second->Catalog().CreateWorkspace("副盘资料"));
    desktop.Go(Page::DOCTOR);
    update();
    open("doctor-check");
    submit();
    EXPECT(desktop.Checking() && second->inspection_.Active());
    desktop.Select(original);
    update();
    EXPECT(desktop.page_ == Page::DOCTOR && !original->Online());
    EXPECT(original->inspection_.Report().snapshots_ == expectedSnapshots);
    open("doctor-report");
    submit();
    while (!second->inspection_.Poll()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    EXPECT(!desktop.Checking() && second->inspection_.Report().workspaces_ == 1);
    desktop.Select(second);
    update();
    activate(host, "doctor-reopen");
    update();
    EXPECT(second->Online() && desktop.names_.size() == 1);
    desktop.Go(Page::DOCTOR);
    update();
    open("doctor-report");
    submit();
    desktop.Select(original);
    SUCCESSFUL(second->Close());
    std::erase_if(desktop.disks_, [second](const auto& disk) { return disk.get() == second; });
    update();
    EXPECT(original->inspection_.Report().workspaces_ == 7);
    activate(host, "doctor-reopen");
    update();
    std::puts("PASS independent reports, switch during inspection and reopen both disks");
    EXPECT(desktop.page_ == Page::SPACES && desktop.disk_->Online() && desktop.names_.size() == 7);
    std::puts("PASS disk-only controls, check, real counters, report and reopen");
    // Keep the host picker isolated while testing the nested owner and its selected directory.
    UI::FilePickerWindow::Completion destination;
    desktop.open_picker_ = [&](UI::Application&,
                               UI::FilePickerOptions            options,
                               UI::FilePickerWindow::Completion completion) {
        EXPECT(
            options.mode_ == UI::FilePickerMode::OPEN_DIRECTORY &&
            options.window_.owner_ == desktop.modal_);
        destination = std::move(completion);
        return std::make_shared<TestWindow>();
    };
    DiskDialog(desktop, true);
    EXPECT(desktop.modal_ && modalHost);
    modalHost->Draw(*surface->getCanvas(), {width, height, 1, 60});
    type(u"旅途.strata");
    auto& diskForm = static_cast<Group&>(*modalHost->GetRoot());
    EXPECT(!diskForm.FindViewById("disk-extension")->IsVisible());
    activate(modalHost, "dialog-submit");
    EXPECT(!desktop.modal_->IsClosed() && !std::filesystem::exists(folder / "旅途.strata"));
    activate(modalHost, "disk-folder");
    EXPECT(destination && desktop.picker_ && desktop.Owner() == desktop.picker_);
    desktop.picker_->Close();
    destination(std::vector<std::filesystem::path>{folder});
    destination          = {};
    desktop.open_picker_ = {};
    auto child           = std::dynamic_pointer_cast<UI::TextField>(
        static_cast<Group&>(*modalHost->GetRoot()).FindViewById("disk-workspace"));
    EXPECT(child && child->SetText("../越界"));
    activate(modalHost, "dialog-submit");
    EXPECT(!desktop.modal_->IsClosed() && !std::filesystem::exists(folder / "旅途.strata"));
    auto error = std::dynamic_pointer_cast<UI::Label>(diskForm.FindViewById("dialog-error"));
    EXPECT(error && !error->GetText().empty());
    EXPECT(child->RequestFocus());
    child->SetSelection(0, 100);
    type(u"初始工作区");
    EXPECT(error->GetText().empty());
    renderDialog("disk-filled");
    submit();
    EXPECT(
        desktop.disk_->Path() == folder / "旅途.strata" && desktop.names_.size() == 1 &&
        desktop.selected_ == "初始工作区");
    desktop.SyncModal();
    EXPECT(!desktop.modal_ && !desktop.disk_->Busy());
    update();
    SUCCESSFUL(desktop.disk_->Close());
    SUCCESSFUL(desktop.disk_->Open(folder / "旅途.strata", false));
    update();
    EXPECT(desktop.names_.size() == 1 && desktop.names_.front() == "初始工作区");
    std::puts(
        "PASS nested disk destination, validation before creation, first workspace and reopen");

    SUCCESSFUL(desktop.disk_->Use("初始工作区", [](Workspace& space) {
        SUCCESSFUL(space.SetRetention(1));
        SUCCESSFUL(space.WriteFile("/记录", "保留"));
        return SaveVersion(space, "第一版", "");
    }));
    VersionDialog(desktop);
    modalHost->Draw(*surface->getCanvas(), {width, height, 1, 60});
    auto& form = static_cast<Group&>(*modalHost->GetRoot());
    EXPECT(form.FindViewById("prune-warning") != nullptr);
    activate(modalHost, "dialog-submit");
    EXPECT(!desktop.modal_->IsClosed());
    auto unchanged = std::dynamic_pointer_cast<UI::Label>(form.FindViewById("dialog-error"));
    EXPECT(unchanged && unchanged->GetText() == Text("unchanged"));
    renderDialog("full-unchanged");
    activate(modalHost, "dialog-close");
    EXPECT(desktop.modal_->IsClosed());
    desktop.modal_.reset();
    modalHost.reset();
    SUCCESSFUL(desktop.disk_->Use("初始工作区", [](Workspace& space) {
        std::vector<Strata::Snapshot> saved;
        SUCCESSFUL(space.GetVersions(saved));
        EXPECT(saved.size() == 1 && saved.front().label_ == "第一版");
        return Status::SUCCESS;
    }));
    std::puts("PASS retention warning and unchanged submission leave existing version intact");
    update();

    DiskDialog(desktop, true);
    EXPECT(desktop.modal_ && modalHost);
    modalHost->Draw(*surface->getCanvas(), {width, height, 1, 60});
    type((folder / "验收盘").u16string());
    activate(modalHost, "diskFirst");
    EXPECT(!static_cast<Group&>(*modalHost->GetRoot()).FindViewById("disk-workspace")->IsEnabled());
    submit();
    EXPECT(desktop.disk_->Path() == folder / "验收盘.strata" && desktop.names_.empty());
    open("workspace-new");
    type(u"验收区");
    EXPECT(!static_cast<Group&>(*modalHost->GetRoot()).FindViewById("icon5"));
    EXPECT(
        static_cast<Group&>(*modalHost->GetRoot()).FindViewById("workspace-color-preview") !=
        nullptr);
    activate(modalHost, "workspaceColor1");
    activate(modalHost, "quickNote");
    renderDialog("workspace-choice");
    submit();
    EXPECT(desktop.selected_ == "验收区");
    desktop.SyncModal();
    EXPECT(!desktop.modal_ && !desktop.disk_->Busy());
    update();
    EXPECT(desktop.disk_->Color("验收区") == 1);
    const auto scope = desktop.disk_->Scope("验收区");
    EXPECT(!scope.empty());
    open("workspace-rename");
    type(u"设计资料");
    submit();
    EXPECT(desktop.selected_ == "设计资料" && desktop.disk_->Scope("设计资料") == scope);
    EXPECT(desktop.disk_->Color("设计资料") == 1);
    open("workspace-rename");
    activate(modalHost, "workspaceColor6");
    renderDialog("workspace-color");
    submit();
    EXPECT(desktop.disk_->Color("设计资料") == 6);
    EXPECT(desktop.disk_->Scope("设计资料") == scope);
    desktop.Go(Page::SETTINGS);
    update();
    open("retention");
    type(u"0");
    EXPECT(!static_cast<Group&>(*modalHost->GetRoot()).FindViewById("dialog-submit")->IsEnabled());
    EXPECT(!desktop.modal_->IsClosed());
    desktop.modal_->Close();
    modalHost.reset();
    desktop.modal_.reset();
    update();
    open("retention");
    type(u"12");
    submit();
    SUCCESSFUL(desktop.disk_->Use(desktop.selected_, [](Workspace& workspace) {
        std::int64_t limit = 0;
        SUCCESSFUL(workspace.GetRetention(limit));
        EXPECT(limit == 12);
        return Status::SUCCESS;
    }));
    activate(host, "storageTab");
    update();
    auto combo = [&](const char* key, std::size_t value) {
        auto control = std::dynamic_pointer_cast<UI::ComboBox>(
            static_cast<Group&>(*host->GetRoot()).FindViewById(key));
        EXPECT(control && control->SetSelectedIndex(value));
    };
    /*
     * Validate independent automatic defaults, explicit Off and manual values,
     * including the transition from an older numeric setting back to Auto.
     */
    const auto selectedCache = [&](const char* key) {
        auto control = std::dynamic_pointer_cast<UI::ComboBox>(
            static_cast<Group&>(*host->GetRoot()).FindViewById(key));
        EXPECT(control != nullptr);
        return control->GetSelectedIndex();
    };
    EXPECT(selectedCache("cache") == 0 && selectedCache("pages") == 0);
    for (const auto& [gib, fileLimit, pageLimit] : {
             std::array{ 0, 128,  94},
             std::array{ 4,  64,  32},
             std::array{ 8, 128,  64},
             std::array{16, 256,  94},
             std::array{32, 512, 128}
    }) {
        const auto [files, pages] = CachePolicies(static_cast<std::uint64_t>(gib) << 30);
        EXPECT(files.Bytes("") == (fileLimit << 20) && pages.Bytes("auto") == (pageLimit << 20));
        EXPECT(
            files.Bytes("0") == 0 && pages.Bytes("0") == 0 && files.Bytes("256") == (256 << 20) &&
            pages.Bytes("94") == (94 << 20));
        EXPECT(pages.Bytes("512") == pages.Bytes("auto") && files.Index("invalid") == 0);
    }
    combo("cache", 1);
    update();
    EXPECT(selectedCache("cache") == 1 && selectedCache("pages") == 0);
    combo("cache", 0);
    combo("pages", 4);
    update();
    EXPECT(selectedCache("cache") == 0 && selectedCache("pages") == 4);
    combo("pages", 0);
    update();
    EXPECT(
        preferences.Get(desktop.disk_->Scope() + "cache") == "auto" &&
        preferences.Get(desktop.disk_->Scope() + "pages") == "auto");
    std::puts("PASS content and page caches, automatic sizing, independent presets and Off");
    combo("cache", 2);
    combo("pages", 3);
    activate(host, "autoClean");
    const auto diskScope = desktop.disk_->Scope();
    EXPECT(
        preferences.Get(diskScope + "cache") == "64" &&
        preferences.Get(diskScope + "pages") == "64" && preferences.Get(diskScope + "gc") == "off");
    activate(host, "maintenance");
    EXPECT(desktop.disk_->Progress() == Maintenance::RUNNING);
    EXPECT(desktop.disk_->StartMaintenance() == Status::BUSY);
    EXPECT(desktop.disk_->Close() == Status::BUSY);
    EXPECT(desktop.disk_->inspection_.Start(Strata::Dev::DoctorMode::CHECK) == Status::BUSY);
    update();
    auto& busyStorage = static_cast<Group&>(*host->GetRoot());
    EXPECT(!busyStorage.FindViewById("maintenance")->IsEnabled());
    EXPECT(!busyStorage.FindViewById("close-disk")->IsEnabled());
    render("storage-running");
    auto waitMaintenance = [&] {
        auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (!desktop.disk_->PollMaintenance()) {
            EXPECT(std::chrono::steady_clock::now() < limit);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        SUCCESSFUL(desktop.disk_->MaintenanceResult());
        EXPECT(
            desktop.disk_->Progress() == Maintenance::FINISHED ||
            desktop.disk_->Progress() == Maintenance::MORE);
        EXPECT(!desktop.disk_->PollMaintenance());
    };
    waitMaintenance();
    update();
    render("storage-finished");
    activate(host, "maintenance");
    waitMaintenance();
    std::puts(
        "PASS per-disk maintenance, duplicate rejection, close and inspection guards, second pass");
    const auto reopened = desktop.disk_->Path();
    SUCCESSFUL(desktop.disk_->Close());
    EXPECT(desktop.disk_->StartMaintenance() == Status::NOT_OPEN);
    SUCCESSFUL(desktop.disk_->Open(reopened, false));
    EXPECT(desktop.disk_->Progress() == Maintenance::IDLE);
    EXPECT(desktop.disk_->Scope(desktop.selected_) == scope);
    EXPECT(preferences.Get(scope + "color") == "6" && desktop.disk_->Color("设计资料") == 6);
    std::puts(
        "PASS color selection, creation without connection, close, rename, color-only edit and "
        "reopen");
    update();
    activate(host, "generalTab");
    update();
    auto login = static_cast<Group&>(*host->GetRoot()).FindViewById("login");
    EXPECT(login && !login->IsEnabled());
    EXPECT(Platform::LoginStatus() == Platform::LoginState::UNAVAILABLE);
    std::puts("PASS unbundled test process cannot register itself as a login item");
    combo("language", 2);
    EXPECT(Language() == "en" && preferences.LanguagePolicy() == "en");
    update();
    combo("language", 1);
    EXPECT(Language() == "zh" && preferences.LanguagePolicy() == "zh");
    update();
    activate(host, "aboutTab");
    update();
    EXPECT(desktop.settings_tab_ == SettingsTab::ABOUT);
    open("about-guide");
    submit();
    EXPECT(desktop.page_ == Page::SETTINGS);
    std::puts("PASS storage guide from sidebar and About");
    desktop.Go(Page::PLANS);
    update();
    open("enter-code");
    renderDialog("activate");
    EXPECT(!static_cast<Group&>(*modalHost->GetRoot()).FindViewById("dialog-submit")->IsEnabled());
    type(u"invalid");
    activate(modalHost, "dialog-submit");
    EXPECT(!desktop.modal_->IsClosed() && desktop.license_.Current() == Edition::FREE);
    renderDialog("activation-error");
    desktop.modal_->Close();
    modalHost.reset();
    desktop.modal_.reset();
    std::puts(
        "PASS settings tabs, retention validation, cache and GC preferences, maintenance, reopen, "
        "language and activation rejection");
    Browse(desktop, 0, "/");
    update();
    auto& live = desktop.disk_->directory_;
    open("addFolder");
    type(u"图纸");
    submit();
    EXPECT(live.Names().size() == 1 && live.Names().front() == "图纸");
    open("entry-delete");
    submit();
    EXPECT(live.Names().empty());
    open("newFile");
    type(u"笔记.md");
    auto editor = static_cast<Group&>(*modalHost->GetRoot()).FindViewById("file-contents");
    EXPECT(editor && editor->RequestFocus());
    type(u"交付内容");
    submit();
    EXPECT(live.Names().size() == 1 && live.Names().front() == "笔记.md");
    EXPECT(desktop.Shortcut({.symbol_ = 's', .pressed_ = true, .super_ = true}));
    EXPECT(desktop.modal_ && modalHost);
    modalHost->Draw(*surface->getCanvas(), {width, height, 1, 60});
    EXPECT(!static_cast<Group&>(*modalHost->GetRoot()).FindViewById("dialog-single-line"));
    auto& logForm = static_cast<Group&>(*modalHost->GetRoot());
    auto  log     = std::dynamic_pointer_cast<UI::TextField>(logForm.FindViewById("version-note"));
    auto  publish = logForm.FindViewById("dialog-submit");
    EXPECT(log && publish && log->RequestFocus());
    type(std::u16string(2048, u'字'));
    EXPECT(publish->IsEnabled());
    type(u"字");
    EXPECT(!publish->IsEnabled());
    log->SetSelection(0, 2049);
    type(u"核对清单\n版本说明");
    EXPECT(publish->IsEnabled());
    renderDialog("version-draft");
    submit();
    UI::FilePickerWindow::Completion picked;
    auto                             mode = UI::FilePickerMode::SAVE_FILE;
    desktop.open_picker_                  = [&](UI::Application&,
                                                UI::FilePickerOptions            options,
                                                UI::FilePickerWindow::Completion completion) {
        EXPECT(options.mode_ == mode && options.window_.owner_ == desktop.Owner());
        picked = std::move(completion);
        return std::make_shared<TestWindow>();
    };
    auto choose = [&](const std::filesystem::path& path) {
        EXPECT(desktop.picker_ && picked);
        desktop.picker_->Close();
        auto finish = std::move(picked);
        finish(std::vector<std::filesystem::path>{path});
        update();
        EXPECT(live.Transferred());
    };
    activate(host, "export-file");
    choose(folder / "live.md");
    open("file-history");
    activate(modalHost, "history-export-0");
    choose(folder / "archived.md");
    submit();
    for (auto output : {"live.md", "archived.md"}) {
        std::ifstream input(folder / output, std::ios::binary);
        std::string   contents{std::istreambuf_iterator<char>(input), {}};
        EXPECT(contents == "交付内容");
    }
    open("entry-rename");
    type(u"新版.md");
    submit();
    EXPECT(live.Names().size() == 1 && live.Names().front() == "新版.md");
    open("entry-delete");
    submit();
    EXPECT(live.Names().empty());
    mode = UI::FilePickerMode::OPEN_FILE;
    activate(host, "import");
    choose(folder / "live.md");
    EXPECT(live.Names().size() == 1 && live.Names().front() == "live.md");
    EXPECT(preferences.Put(scope + "backup", "off"));
    desktop.Go(Page::HISTORY);
    update();
    open("restore-version");
    EXPECT(static_cast<Group&>(*modalHost->GetRoot()).FindViewById("restore-loss") != nullptr);
    renderDialog("restore-loss");
    submit();
    SUCCESSFUL(desktop.disk_->Use("设计资料", [&](Workspace& space) {
        std::vector<Strata::Snapshot> snapshots;
        SUCCESSFUL(space.GetVersions(snapshots));
        EXPECT(
            snapshots.size() == 1 && snapshots.front().label_.empty() &&
            VersionCaption(snapshots.front()) == "核对清单");
        EXPECT(snapshots.front().message_ == "核对清单\n版本说明");
        std::puts(
            "PASS editor rejects 2049 characters, accepts replacements and preserves line breaks");
        std::vector<unsigned char> content;
        EXPECT(space.ReadFile("/live.md", content) == Status::NOT_FOUND);
        SUCCESSFUL(space.ReadFile("/笔记.md", content));
        EXPECT(std::string(content.begin(), content.end()) == "交付内容");
        return Status::SUCCESS;
    }));
    desktop.Go(Page::SETTINGS);
    update();
    activate(host, "workspaceTab");
    update();
    activate(host, "backup");
    EXPECT(preferences.Get(scope + "backup") == "on");
    EXPECT(!static_cast<Group&>(*host->GetRoot()).FindViewById("change-location"));
    EXPECT(!static_cast<Group&>(*host->GetRoot()).FindViewById("autoMount"));
    desktop.open_picker_ = {};
    SUCCESSFUL(desktop.disk_->Use(
        "设计资料", [](Workspace& space) { return space.WriteFile("/笔记.md", "未发布草稿"); }));
    desktop.Go(Page::HISTORY);
    update();
    open("restore-version");
    EXPECT(static_cast<Group&>(*modalHost->GetRoot()).FindViewById("restore-protected") != nullptr);
    renderDialog("restore-protected");
    submit();
    SUCCESSFUL(desktop.disk_->Use("设计资料", [&](Workspace& space) {
        std::vector<Strata::Snapshot> snapshots;
        SUCCESSFUL(space.GetVersions(snapshots));
        EXPECT(snapshots.size() == 2 && snapshots.front().label_ == Text("beforeRestore"));
        std::vector<unsigned char> bytes;
        SUCCESSFUL(space.ReadFile("/笔记.md", bytes));
        EXPECT(std::string(bytes.begin(), bytes.end()) == "交付内容");
        const auto backup = folder / "backup.md";
        SUCCESSFUL(space.At(snapshots.front().version_).ExportFile("/笔记.md", backup));
        std::ifstream input(backup, std::ios::binary);
        std::string   actual{std::istreambuf_iterator<char>(input), {}};
        EXPECT(actual == "未发布草稿");
        return Status::SUCCESS;
    }));
    std::puts("PASS pre-restore backup bytes and live content");
    desktop.settings_tab_ = SettingsTab::WORKSPACE;
    desktop.Go(Page::SETTINGS);
    update();
    auto applyLimit = [&] {
        return static_cast<Group&>(*modalHost->GetRoot()).FindViewById("dialog-submit");
    };
    open("retention");
    type(u"1");
    EXPECT(!applyLimit()->IsEnabled());
    renderDialog("limit-warning");
    activate(modalHost, "pruneConfirm");
    EXPECT(applyLimit()->IsEnabled());
    auto input = static_cast<Group&>(*modalHost->GetRoot()).FindViewById("dialog-single-line");
    EXPECT(input && input->RequestFocus());
    static_cast<UI::TextField&>(*input).SetSelection(0, 99);
    type(u"01");
    EXPECT(!applyLimit()->IsEnabled());
    activate(modalHost, "pruneConfirm");
    SUCCESSFUL(desktop.disk_->Use(desktop.selected_, [](Workspace& space) {
        SUCCESSFUL(space.WriteFile("/笔记.md", "最新内容"));
        return SaveVersion(space, "新版", "");
    }));
    activate(modalHost, "dialog-submit");
    EXPECT(!desktop.modal_->IsClosed());
    EXPECT(
        static_cast<UI::Label&>(
            *static_cast<Group&>(*modalHost->GetRoot()).FindViewById("dialog-error"))
            .GetText() == Text("limitConflict"));
    desktop.modal_->Close();
    modalHost.reset();
    desktop.modal_.reset();
    update();
    open("retention");
    type(u"1");
    EXPECT(!applyLimit()->IsEnabled());
    activate(modalHost, "pruneConfirm");
    submit();
    SUCCESSFUL(desktop.disk_->Close());
    SUCCESSFUL(desktop.disk_->Open(reopened, false));
    SUCCESSFUL(desktop.disk_->Use(desktop.selected_, [](Workspace& space) {
        RetentionPlan plan;
        SUCCESSFUL(InspectRetention(space, plan));
        EXPECT(plan.limit_ == 1 && plan.versions_.size() == 1);
        std::vector<unsigned char> bytes;
        SUCCESSFUL(space.At(plan.versions_.front()).ReadFile("/笔记.md", bytes));
        EXPECT(std::string(bytes.begin(), bytes.end()) == "最新内容");
        return Status::SUCCESS;
    }));
    std::puts(
        "PASS pruning acknowledgement reset, stale confirmation rejection and retained bytes after "
        "reopen");
    desktop.Go(Page::SPACES);
    update();
    open("workspace-delete");
    auto confirm = static_cast<Group&>(*modalHost->GetRoot()).FindViewById("dialog-submit");
    EXPECT(confirm && !confirm->IsEnabled());
    type(u"设计");
    EXPECT(!confirm->IsEnabled());
    type(u"资料");
    EXPECT(confirm->IsEnabled());
    submit();
    EXPECT(desktop.names_.empty());
    SUCCESSFUL(desktop.disk_->Catalog().CreateWorkspace("设计资料"));
    EXPECT(desktop.disk_->Scope("设计资料") != scope);
    EXPECT(preferences.Get(desktop.disk_->Scope("设计资料") + "auto").empty());
    EXPECT(desktop.disk_->Color("设计资料") == 0);
    std::puts("PASS workspace settings survive rename and do not transfer to a new workspace");
    /*
     * A filter may hide every changed workspace. Disk-wide publication still uses
     * each workspace's own history and must leave the visible clean one untouched.
     */
    const auto batchEnabled = [&] {
        auto action = static_cast<Group&>(*host->GetRoot()).FindViewById("workspace-save-all");
        EXPECT(action != nullptr);
        return action->IsEnabled();
    };
    update();
    EXPECT(!batchEnabled());
    for (const auto* name : {"草稿甲", "草稿乙"}) {
        SUCCESSFUL(desktop.disk_->Catalog().CreateWorkspace(name));
        SUCCESSFUL(desktop.disk_->Use(
            name, [name](Workspace& space) { return space.WriteFile("/note.md", name); }));
    }
    desktop.query_ = "设计资料";
    update();
    EXPECT(batchEnabled());
    open("workspace-save-all");
    auto& batch = static_cast<Group&>(*modalHost->GetRoot());
    EXPECT(!batch.FindViewById("dialog-single-line"));
    auto note = batch.FindViewById("version-note");
    EXPECT(note && note->RequestFocus());
    type(u"本周交付\n保留原稿");
    renderDialog("batch-save");
    submit();
    EXPECT(!batchEnabled());
    for (const auto* name : {"设计资料", "草稿甲", "草稿乙"}) {
        SUCCESSFUL(desktop.disk_->Use(name, [name](Workspace& space) {
            std::vector<Strata::Snapshot> saved;
            SUCCESSFUL(space.GetVersions(saved));
            if (std::string_view(name) == "设计资料") {
                EXPECT(saved.empty());
                return Status::SUCCESS;
            }
            EXPECT(saved.size() == 1 && saved.front().label_.empty());
            EXPECT(saved.front().message_ == "本周交付\n保留原稿");
            std::vector<unsigned char> bytes;
            SUCCESSFUL(space.At(saved.front().version_).ReadFile("/note.md", bytes));
            EXPECT(std::string(bytes.begin(), bytes.end()) == name);
            return Status::SUCCESS;
        }));
        SUCCESSFUL(desktop.disk_->Catalog().DeleteWorkspace(name));
    }
    desktop.query_.clear();
    std::puts("PASS one shared log, two independent histories and no duplicate clean versions");
    desktop.Select(original);
    desktop.selected_ = selection;
    update();
    std::puts(
        "PASS control workflow: new disk, workspace, folder, UTF-8 file, snapshot, live and "
        "historical exports, rename, delete, import, restore, permanent confirmation");
    desktop.open_dialog_ = UI::Dialog::Open;
    std::puts("PASS 12 localized forms, measured footer alignment and inline name validation");
    if (std::getenv("POCKET_MODAL_TEST")) {
        EXPECT(SetLanguage("zh"));
        UI::WindowOptions options;
        const bool        services        = std::getenv("POCKET_SERVICES_TEST") != nullptr;
        const bool        connectedDoctor = services && std::getenv("POCKET_CONNECTED_DOCTOR");
        bool              disconnecting   = false;
        const bool        homeTest        = std::getenv("POCKET_HOME_TEST") != nullptr;
        unsigned          homeStage       = 0;
        if (homeTest) {
            desktop.selected_ = "山野影像";
            desktop.query_.clear();
            desktop.message_.clear();
            desktop.order_      = WorkspaceOrder::NAME;
            desktop.descending_ = false;
            desktop.details_ = desktop.sidebar_ = true;
            desktop.grid_                       = false;
            SUCCESSFUL(desktop.disk_->Use(desktop.selected_, [](Workspace& space) {
                return space.WriteFile("/选片.md", "待交付");
            }));
            for (std::size_t i = 0; i < desktop.names_.size(); ++i) {
                const auto& name = desktop.names_[i];
                Status      status{};
                const auto* info = desktop.disk_->Describe(name, status);
                EXPECT(info && !info->recent_.empty());
                std::printf(
                    "workspace %s %s %zu %d %d %lld\n",
                    name.c_str(),
                    PocketFolder::Size(info->bytes_).c_str(),
                    info->count_,
                    int(info->changed_),
                    int(desktop.disk_->Color(name)),
                    static_cast<long long>(info->baseline_));
                for (const auto& item : info->recent_) {
                    std::printf(
                        "recent %lld %s %s\n",
                        static_cast<long long>(item.version_),
                        ShortDate(item.time_).c_str(),
                        item.label_.c_str());
                }
            }
        }
        options.title_              = "PocketFolder · Modal test";
        options.show_in_background_ = true;
        std::weak_ptr<UI::Element> dialogRoot;
        /*
         * Count actual modal submissions in addition to checking the creation policy.
         */
        auto dialogFrames    = std::make_shared<unsigned>(0);
        desktop.open_dialog_ = [&dialogRoot, dialogFrames](
                                   UI::Application&             owner,
                                   UI::WindowOptions            config,
                                   std::shared_ptr<UI::Element> content,
                                   std::function<void()>        closed) {
            EXPECT(config.render_mode_ == UI::RenderMode::CPU);
            dialogRoot                 = content;
            config.show_in_background_ = true;
            auto child = UI::Dialog::Open(owner, config, std::move(content), std::move(closed));
            EXPECT(child != nullptr);
            child->SetFrameSubmissionCallback([dialogFrames](const UI::FrameSubmission& frame) {
                EXPECT(frame.render_mode_ == UI::RenderMode::CPU);
                ++*dialogFrames;
            });
            child->RequestFrame();
            return child;
        };
        options.width_  = 1060;
        options.height_ = 670;
        options.render_mode_ =
            std::getenv("POCKET_GPU_TEST") ? UI::RenderMode::GPU : UI::RenderMode::CPU;
        PocketFolder::Platform::Configure(options);
        desktop.page_   = Page::SPACES;
        desktop.window_ = app->OpenWindow(options);
        EXPECT(desktop.window_ != nullptr);
        desktop.host_ = UI::ElementHost::Attach(desktop.window_, desktop.Build());
        EXPECT(desktop.host_ != nullptr);
        auto control = [&](const char* id) {
            auto target = static_cast<Group&>(*desktop.host_->GetRoot()).FindViewById(id);
            if (!target) {
                std::fprintf(
                    stderr,
                    "Missing control %s on page %u\n",
                    id,
                    static_cast<unsigned>(desktop.page_));
            }
            EXPECT(target != nullptr);
            return target;
        };
        auto activate = [&](const char* id) {
            EXPECT(control(id)->RequestFocus());
            EXPECT(desktop.host_->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
        };
        const auto selected = desktop.selected_;
        desktop.grid_       = true;
        EXPECT(desktop.host_->SetRoot(desktop.Build()));
        auto indicator = control("view-indicator");
        EXPECT(indicator->GetTransform().isIdentity() != desktop.Motion());
        // Render the live window client with its native scale even if the screen clock is idle.
        auto paintClient = [&](bool modal) {
            const auto window = modal ? desktop.modal_ : desktop.window_;
            const auto root   = modal ? dialogRoot.lock() : desktop.host_->GetRoot();
            EXPECT(window && root && root->GetElementHost());
            const auto metrics = window->GetMetrics();
            auto       frame   = SkSurfaces::Raster(
                SkImageInfo::MakeN32Premul(metrics.pixel_width_, metrics.pixel_height_));
            EXPECT(frame != nullptr);
            auto* canvas = frame->getCanvas();
            canvas->scale(
                metrics.pixel_width_ / metrics.GetLogicalWidth(),
                metrics.pixel_height_ / metrics.GetLogicalHeight());
            root->GetElementHost()->Draw(*canvas, metrics);
            return frame;
        };
        const auto* assets =
            (settings || services) ? nullptr : std::getenv("POCKET_HISTORY_ASSETS");
        unsigned                   step           = 0;
        unsigned                   attempts       = 0;
        unsigned                   historyPreview = 0;
        std::weak_ptr<UI::Element> pendingView;
        // The services suite supplies frames explicitly. The independent default suite
        // continues to verify display-driven animations without a manual draw.
        const auto sample =
            (settings || services)
                ? app->StartTimer(
                      std::chrono::milliseconds(50),
                      true,
                      [&] {
                          if (desktop.window_->IsClosed()) {
                              return;
                          }
                          if (step == 0 && !indicator->GetTransform().isIdentity()) {
                              (void)paintClient(false);
                          } else if (step > 12 && desktop.Motion()) {
                              (void)paintClient(desktop.Owner() != desktop.window_);
                          }
                      })
                : 0;
        const auto timer = app->StartTimer(
            std::chrono::milliseconds(std::getenv("POCKET_DIALOG_PREVIEW") ? 920 : 340), true, [&] {
                if (homeTest && step == 0 && homeStage < 4) {
                    // Wait for the native compositor before the external capture reads the window.
                    if (homeStage == 1) {
                        desktop.grid_ = false;
                        EXPECT(desktop.host_->SetRoot(desktop.Build()));
                    } else if (homeStage == 3) {
                        desktop.grid_ = true;
                        EXPECT(desktop.host_->SetRoot(desktop.Build()));
                        indicator = control("view-indicator");
                    } else {
                        const auto owner = PocketFolder::Detail::HistoryWindow();
                        EXPECT(owner > 0);
                        std::printf("AppKit %s=%ld\n", homeStage ? "list" : "grid", owner);
                        std::fflush(stdout);
                    }
                    ++homeStage;
                    return;
                }
                if ((settings && step >= 12 && step <= 49) ||
                    (services && step >= 12 && step <= 27) || (assets && step >= 18 && step < 33)) {
                    const auto modal = dialogRoot.lock();
                    const auto child = [&](const char* name) {
                        return modal ? static_cast<Group&>(*modal).FindViewById(name) : nullptr;
                    };
                    const auto capture = [&](const char* name) {
                        const auto id = PocketFolder::Detail::HistoryWindow();
                        EXPECT(id > 0);
                        std::printf("AppKit capture=%s window=%ld\n", name, id);
                        std::fflush(stdout);
                    };
                    const auto audit = [&](int width) {
                        EXPECT(
                            desktop.Owner() == desktop.modal_ && desktop.window_->IsInputBlocked());
                        EXPECT(
                            PocketFolder::Detail::AuditModal(
                                step,
                                width,
                                static_cast<int>(desktop.modal_->GetMetrics().GetLogicalHeight())));
                    };
                    const auto press = [&](const char* id) {
                        auto button = child(id);
                        EXPECT(button && button->RequestFocus());
                        auto view = button->GetElementHost();
                        EXPECT(
                            view &&
                            view->OnTextInput(UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
                    };
                    auto save = [&](const char* name, bool modal = false) {
                        // Only the opt-in screenshot runner needs the current window to stay
                        // unchanged while it reads the compositor surface.
                        EXPECT(PocketFolder::Detail::AuditOwner());
                        if (std::getenv("POCKET_NATIVE_PAGES")) {
                            if (modal) {
                                std::printf("AppKit child=%s\n", name);
                                std::fflush(stdout);
                            } else {
                                capture(name);
                            }
                            std::this_thread::sleep_for(std::chrono::milliseconds(650));
                        }
                        const auto path = folder / (std::string("client-") + name + ".png");
                        savePixels(path, paintClient(modal), false);
                    };
                    if (settings) {
                        // A delayed AppKit timer may fire before the previous action's
                        // deferred refresh. Never send the next event to the old tree.
                        if (pendingView.lock() == desktop.host_->GetRoot()) {
                            EXPECT(++attempts < 10);
                            return;
                        }
                        if (step != 40 && step != 44 && step != 46 && step != 48) {
                            attempts = 0;
                        }
                        pendingView.reset();
                        if (step == 12 || (step >= 16 && step <= 19) || step == 21 || step == 23 ||
                            step == 27 || step == 28 || step == 30 || step == 38 || step == 44 ||
                            (step >= 31 && step <= 35)) {
                            pendingView = desktop.host_->GetRoot();
                        }
                        const auto submitCode = [&](const char* tier) {
                            auto input = child("activation-code");
                            EXPECT(input && input->RequestFocus());
                            auto code = Seal::SignedString::Sign(
                                std::string("PocketFolder/v1/perpetual/") + tier + "/desktop-test",
                                folder.parent_path() / "private.pem");
                            std::u16string text(code.begin(), code.end());
                            EXPECT(input->GetElementHost()->OnTextInput(
                                {.type_ = UI::TextInputEvent::Type::COMMIT, .text_ = text}));
                            press("dialog-submit");
                        };
                        switch (step) {
                        case 12:
                            desktop.settings_tab_ = SettingsTab::WORKSPACE;
                            desktop.selected_     = "品牌设计";
                            desktop.Go(Page::SETTINGS);
                            break;
                        case 13:
                            save("workspace");
                            activate("retention");
                            break;
                        case 14:
                            audit(kFormWidth);
                            save("limit", true);
                            EXPECT(child("dialog-single-line")
                                       ->GetElementHost()
                                       ->OnTextInput(
                                           {.type_ = UI::TextInputEvent::Type::COMMIT,
                                            .text_ = u"1"}));
                            break;
                        case 15:
                            EXPECT(!child("dialog-submit")->IsEnabled());
                            save("prune", true);
                            desktop.modal_->Close();
                            break;
                        case 16: activate("generalTab"); break;
                        case 17:
                            save("general");
                            activate("storageTab");
                            break;
                        case 18:
                            save("storage");
                            activate("aboutTab");
                            break;
                        case 19:
                            save("about");
                            activate("about-plans");
                            break;
                        case 20:
                            EXPECT(desktop.license_.Current() == Edition::FREE);
                            save("plans");
                            activate("enter-code");
                            break;
                        case 21:
                            audit(kFormWidth);
                            EXPECT(!child("dialog-submit")->IsEnabled());
                            save("activation", true);
                            submitCode("plus");
                            break;
                        case 22:
                            EXPECT(
                                desktop.license_.Current() == Edition::PLUS &&
                                !desktop.window_->IsInputBlocked());
                            save("plus");
                            activate("enter-code");
                            break;
                        case 23: submitCode("pro"); break;
                        case 24:
                            EXPECT(desktop.license_.Current() == Edition::PRO);
                            EXPECT(!static_cast<Group&>(*desktop.host_->GetRoot())
                                        .FindViewById("buy-plus"));
                            save("pro");
                            activate("enter-code");
                            break;
                        case 25: submitCode("plus"); break;
                        case 26:
                            EXPECT(desktop.Owner() == desktop.modal_);
                            EXPECT(
                                static_cast<UI::Label&>(*child("dialog-error")).GetText() ==
                                Text("downgrade"));
                            EXPECT(License(preferences, issuer).Current() == Edition::PRO);
                            desktop.modal_->Close();
                            break;
                        case 27: desktop.Go(Page::SETTINGS); break;
                        case 28: activate("workspaceTab"); break;
                        case 29:
                            EXPECT(control("workspace-choices")->RequestFocus());
                            EXPECT(desktop.host_->OnTextInput(
                                UI::MakeTextCommand(UI::TextCommand::DOWN)));
                            break;
                        case 30:
                            EXPECT(
                                static_cast<UI::ComboBox&>(*control("workspace-choices")).IsOpen());
                            EXPECT(desktop.host_->OnTextInput(
                                UI::MakeTextCommand(UI::TextCommand::DOWN)));
                            EXPECT(desktop.host_->OnTextInput(
                                UI::MakeTextCommand(UI::TextCommand::ENTER)));
                            break;
                        case 31:
                            EXPECT(
                                desktop.selected_ != "品牌设计" && !desktop.revision_ &&
                                !desktop.version_);
                            activate("generalTab");
                            break;
                        case 32:
                            EXPECT(
                                static_cast<UI::ComboBox&>(*control("language"))
                                    .SetSelectedIndex(2));
                            break;
                        case 33:
                            EXPECT(Language() == "en" && preferences.LanguagePolicy() == "en");
                            activate("storageTab");
                            break;
                        case 34:
                            save("storage-en");
                            activate("aboutTab");
                            break;
                        case 35: activate("about-plans"); break;
                        case 36:
                            save("plans-en");
                            activate("enter-code");
                            break;
                        case 37:
                            audit(kFormWidth);
                            save("activation-en", true);
                            desktop.modal_->Close();
                            break;
                        case 38:
                            EXPECT(!desktop.window_->IsInputBlocked());
                            std::puts(
                                "PASS AppKit retention, workspace picker, settings, language, "
                                "signed Free to Plus to Pro transition and rejected downgrade");
                            desktop.selected_ = "品牌设计";
                            desktop.revision_ = 0;
                            SUCCESSFUL(desktop.disk_->Use(desktop.selected_, [](Workspace& space) {
                                SUCCESSFUL(space.RemoveFile("/budget.csv"));
                                SUCCESSFUL(space.WriteFile("/项目记录.md", "new notes"));
                                SUCCESSFUL(space.WriteFile("/项目资料/备忘录.txt", "note"));
                                SUCCESSFUL(space.WriteFile("/会议纪要.docx", "minutes"));
                                SUCCESSFUL(space.WriteFile("/封面.png", "cover"));
                                SUCCESSFUL(space.WriteFile("/项目资料/交付.zip", "archive"));
                                SUCCESSFUL(space.WriteFile("/活动预告.mov", "trailer"));
                                SUCCESSFUL(space.WriteFile("/作品集.pdf", "draft"));
                                return SaveVersion(space, "交付归档", "test");
                            }));
                            desktop.Go(Page::HISTORY);
                            break;
                        case 39: activate("diff-all"); break;
                        case 40:
                            audit(kChangesWidth);
                            if (desktop.disk_->comparison_.Active()) {
                                EXPECT(++attempts < 8);
                                return;
                            }
                            EXPECT(
                                std::static_pointer_cast<UI::Label>(child("change-total-0"))
                                    ->GetText() == Text("changeNew") + " 6");
                            EXPECT(
                                std::static_pointer_cast<UI::Label>(child("change-total-1"))
                                    ->GetText() == Text("changeEdit") + " 1");
                            EXPECT(
                                std::static_pointer_cast<UI::Label>(child("change-total-2"))
                                    ->GetText() == Text("changeGone") + " 1");
                            save("changes-en", true);
                            EXPECT(child("change-search")->RequestFocus());
                            EXPECT(child("change-search")
                                       ->GetElementHost()
                                       ->OnTextInput(
                                           {.type_ = UI::TextInputEvent::Type::COMMIT,
                                            .text_ = u"PDF"}));
                            break;
                        case 41:
                            EXPECT(
                                std::static_pointer_cast<UI::Label>(child("change-count"))
                                    ->GetText() == "1 change");
                            save("changes-query", true);
                            press("change-clear");
                            break;
                        case 42:
                            EXPECT(
                                std::static_pointer_cast<UI::Label>(child("change-count"))
                                    ->GetText() == "8 changes");
                            desktop.modal_->Close();
                            EXPECT(SetLanguage("zh"));
                            break;
                        case 43: activate("diff-all"); break;
                        case 44:
                            audit(kChangesWidth);
                            if (desktop.disk_->comparison_.Active()) {
                                EXPECT(++attempts < 8);
                                return;
                            }
                            EXPECT(
                                std::static_pointer_cast<UI::Label>(child("change-count"))
                                    ->GetText() == "8 项更改");
                            save("changes-zh", true);
                            desktop.modal_->Close();
                            EXPECT(SetLanguage("en"));
                            std::puts(
                                "PASS AppKit complete comparison, six additions, modification, "
                                "removal, filter and clear in both locales");
                            SUCCESSFUL(
                                desktop.AddDisk(folder.parent_path() / "boundaries.strata", false));
                            desktop.selected_ = "Diff";
                            desktop.Go(Page::HISTORY);
                            break;
                        case 45: activate("diff-all"); break;
                        case 46: {
                            audit(kChangesWidth);
                            if (desktop.disk_->comparison_.Active()) {
                                EXPECT(++attempts < 10);
                                return;
                            }
                            EXPECT(
                                std::static_pointer_cast<UI::Label>(child("change-count"))
                                    ->GetText() == "1103 changes");
                            auto list =
                                std::static_pointer_cast<UI::ListView>(child("change-list"));
                            (void)paintClient(true);
                            EXPECT(list->GetRealizedCount() > 0 && list->GetRealizedCount() < 20);
                            list->ScrollToIndex(1102);
                            break;
                        }
                        case 47: {
                            auto list =
                                std::static_pointer_cast<UI::ListView>(child("change-list"));
                            EXPECT(list->GetScrollOffset() > 40000);
                            save("changes-tail", true);
                            auto search =
                                std::static_pointer_cast<UI::TextField>(child("change-search"));
                            EXPECT(search->RequestFocus());
                            auto enter = [&](const std::u16string& text) {
                                search->SetSelection(0, 999);
                                EXPECT(search->GetElementHost()->OnTextInput(
                                    {.type_ = UI::TextInputEvent::Type::COMMIT, .text_ = text}));
                            };
                            enter(u"before");
                            EXPECT(
                                std::static_pointer_cast<UI::Label>(child("change-count"))
                                    ->GetText() == Text("changeSearching"));
                            enter(u"新增/1099.TXT");
                            break;
                        }
                        case 48: {
                            auto count = std::static_pointer_cast<UI::Label>(child("change-count"));
                            if (count->GetText() == Text("changeSearching")) {
                                EXPECT(++attempts < 8);
                                return;
                            }
                            EXPECT(count->GetText() == "1 change");
                            EXPECT(
                                std::static_pointer_cast<UI::Label>(child("change-path"))
                                    ->GetText() == "新增/1099.txt");
                            save("changes-last", true);
                            press("change-clear");
                            break;
                        }
                        case 49: {
                            EXPECT(
                                std::static_pointer_cast<UI::Label>(child("change-count"))
                                    ->GetText() == "1103 changes");
                            auto list =
                                std::static_pointer_cast<UI::ListView>(child("change-list"));
                            EXPECT(
                                list->GetScrollOffset() == 0 && list->GetRealizedCount() > 0 &&
                                list->GetRealizedCount() < 20);
                            std::printf(
                                "PASS AppKit 1103 rows, %zu realized, last-page jump, superseded "
                                "search and clear\n",
                                list->GetRealizedCount());
                            desktop.modal_->Close();
                        }
                            desktop.window_->Close();
                            app->Quit();
                            break;
                        }
                    } else if (services) {
                        auto& inspection = desktop.disk_->inspection_;
                        switch (step) {
                        case 12: desktop.Go(Page::MOUNTS); break;
                        case 13:
                            EXPECT(control("mount-root")->IsVisible());
                            capture("mounts");
                            save("mounts");
                            break;
                        case 14: EXPECT(!desktop.search_); break;
                        case 15:
                            EXPECT(control("mount-disk")->IsEnabled());
                            if (connectedDoctor) {
                                desktop.desktop_directory_ = folder / "InspectorDesktop";
                                EXPECT(
                                    std::filesystem::create_directory(desktop.desktop_directory_));
                                desktop.show_folder_ = [](const std::string&) { return true; };
                                activate("mount-disk");
                            }
                            break;
                        case 16:
                            if (connectedDoctor) {
                                Status status = Status::SUCCESS;
                                (void)desktop.disk_->Poll(status);
                                SUCCESSFUL(status);
                                if (!desktop.disk_->MountCount()) {
                                    EXPECT(++attempts < 20);
                                    return;
                                }
                                attempts = 0;
                            }
                            desktop.Go(Page::DOCTOR);
                            break;
                        case 17:
                            EXPECT(control("doctor-check")->IsEnabled());
                            capture("doctor");
                            save("doctor");
                            break;
                        case 18: activate("doctor-check"); break;
                        case 19:
                            audit(kFormWidth);
                            save("check", true);
                            break;
                        case 20: press("dialog-submit"); break;
                        case 21:
                            if (inspection.Waiting()) {
                                Status status = Status::SUCCESS;
                                (void)desktop.disk_->Poll(status);
                                SUCCESSFUL(status);
                                if (inspection.Waiting()) {
                                    EXPECT(++attempts < 20);
                                    return;
                                }
                                attempts = 0;
                            }
                            EXPECT(inspection.Reconnect() == connectedDoctor);
                            if (inspection.Active() && !inspection.Poll()) {
                                EXPECT(++attempts < 9);
                                return;
                            }
                            EXPECT(inspection.Finished() && !desktop.disk_->Online());
                            SUCCESSFUL(inspection.Report().status_);
                            desktop.Refresh();
                            break;
                        case 22:
                            EXPECT(control("doctor-report")->IsEnabled());
                            capture("health");
                            save("health");
                            break;
                        case 23: activate("doctor-report"); break;
                        case 24:
                            audit(kFormWidth);
                            save("report", true);
                            break;
                        case 25: press("dialog-submit"); break;
                        case 26: activate("doctor-reopen"); break;
                        case 27:
                            EXPECT(
                                desktop.disk_->Online() && desktop.page_ == Page::SPACES &&
                                desktop.names_.size() == 7 && !desktop.window_->IsInputBlocked());
                            if (connectedDoctor) {
                                auto*  disk   = desktop.disk_;
                                Status status = Status::SUCCESS;
                                (void)disk->Poll(status);
                                SUCCESSFUL(status);
                                if (!disconnecting && disk->MountCount()) {
                                    SUCCESSFUL(disk->Connection()->Stop());
                                    disconnecting = true;
                                }
                                if (!disconnecting || disk->Connection()) {
                                    EXPECT(++attempts < 24);
                                    return;
                                }
                                std::puts("PASS AppKit inspection from mounted disk and reconnect");
                            }
                            std::puts(
                                "PASS AppKit desktop controls, offline confirmation, report and "
                                "reopen");
                            desktop.window_->Close();
                            app->Quit();
                            break;
                        }
                    } else if (step == 18) {
                        activate("browse-version");
                    } else if (step == 19) {
                        EXPECT(desktop.version_ && desktop.page_ == Page::FILES);
                        activate("file-select-日照金山.png");
                    } else if (step == 20) {
                        EXPECT(
                            control("file-image")->IsVisible() &&
                            control("row-image")->IsVisible());
                        EXPECT(control("past-file-1")->IsVisible());
                        EXPECT(!static_cast<Group&>(*desktop.host_->GetRoot())
                                    .FindViewById("entry-delete"));
                        capture("files");
                    } else if (step == 21) {
                        activate("preview-file");
                    } else if (step == 22 || step == 26) {
                        audit(760);
                        EXPECT(child("preview-image") && child("preview-source"));
                        auto label = std::static_pointer_cast<UI::Label>(child("preview-source"));
                        std::printf("photo %s\n", std::string(label->GetText()).c_str());
                        std::fflush(stdout);
                        if (step == 26) {
                            mode = UI::FilePickerMode::SAVE_FILE;
                            desktop.open_picker_ =
                                [&](UI::Application&,
                                    UI::FilePickerOptions            config,
                                    UI::FilePickerWindow::Completion completion) {
                                    EXPECT(
                                        config.mode_ == mode &&
                                        config.window_.owner_ == desktop.modal_);
                                    picked = std::move(completion);
                                    return std::make_shared<TestWindow>();
                                };
                            press("dialog-submit");
                            EXPECT(picked && desktop.picker_ && !desktop.modal_->IsClosed());
                            desktop.picker_->Close();
                            auto finish = std::move(picked);
                            finish(std::vector<std::filesystem::path>{folder / "earlier.png"});
                        }
                    } else if (step == 23) {
                        desktop.modal_->Close();
                        activate("view-grid");
                    } else if (step == 24) {
                        EXPECT(desktop.grid_ && desktop.file_selection_ == "日照金山.png");
                        EXPECT(
                            control("file-image")->IsVisible() &&
                            control("row-image")->IsVisible());
                        capture("file-grid");
                    } else if (step == 25) {
                        activate("past-file-1");
                    } else if (step == 27) {
                        auto& browser = desktop.disk_->directory_;
                        if (browser.Loading()) {
                            EXPECT(++attempts < 10);
                            return;
                        }
                        EXPECT(
                            browser.Transferred() && browser.TransferResult() == Status::SUCCESS);
                        std::ifstream original(
                            std::filesystem::path(assets) / "coast.jpg", std::ios::binary);
                        std::ifstream     exported(folder / "earlier.png", std::ios::binary);
                        const std::string source{std::istreambuf_iterator<char>(original), {}};
                        const std::string output{std::istreambuf_iterator<char>(exported), {}};
                        EXPECT(!source.empty() && source == output);
                        std::printf(
                            "PASS preview export matches all %zu bytes of the older photo\n",
                            source.size());
                        desktop.modal_->Close();
                        activate("file-select-旅行手记.md");
                        activate("preview-file");
                    } else if (step == 28) {
                        audit(640);
                        EXPECT(child("preview-markdown") != nullptr);
                        EXPECT(
                            std::static_pointer_cast<UI::MarkdownView>(control("file-markdown"))
                                ->GetMarkdown() == "补充航拍素材");
                        EXPECT(
                            std::static_pointer_cast<UI::MarkdownView>(child("preview-markdown"))
                                ->GetMarkdown() == "补充航拍素材");
                    } else if (step == 29) {
                        desktop.modal_->Close();
                        activate("file-history");
                    } else if (step == 30) {
                        audit(kFormWidth);
                        EXPECT(child("history-preview-0") && child("history-export-0"));
                        std::puts(
                            "PASS native retained list, image tiles, inspector, original and "
                            "earlier images, historical UTF-8 contents and file history");
                    } else if (step == 31) {
                        press("history-preview-0");
                    } else {
                        EXPECT(desktop.window_->IsInputBlocked() && child("preview-markdown"));
                        EXPECT(
                            std::static_pointer_cast<UI::MarkdownView>(child("preview-markdown"))
                                ->GetMarkdown() == "补充航拍素材");
                        std::puts("PASS native history record opens the matching text preview");
                    }
                } else if (assets && step == 33) {
                    desktop.modal_->Close();
                } else if (assets && step >= 12 && step <= 16) {
                    if ((step == 13 || step == 15) &&
                        !static_cast<Group&>(*desktop.host_->GetRoot())
                             .FindViewById("history-thumbnail")) {
                        EXPECT(++attempts <= 8);
                        return;
                    }
                    if (step == 12) {
                        LandscapeHistory(desktop, assets);
                        EXPECT(desktop.host_->SetRoot(desktop.Build()));
                    } else if (step == 13) {
                        EXPECT(control("history-thumbnail")->IsVisible());
                        EXPECT(
                            desktop.Shortcut({.symbol_ = 'f', .pressed_ = true, .super_ = true}));
                        for (unsigned i = 0; i < 2; ++i) {
                            EXPECT(desktop.host_->OnTextInput(
                                UI::MakeTextCommand(UI::TextCommand::DOWN)));
                        }
                    } else if (step == 14) {
                        EXPECT(!static_cast<Group&>(*desktop.host_->GetRoot())
                                    .FindViewById("history-thumbnail"));
                        for (unsigned i = 0; i < 2; ++i) {
                            EXPECT(desktop.host_->OnTextInput(
                                UI::MakeTextCommand(UI::TextCommand::UP)));
                        }
                        EXPECT(control("save-history")->RequestFocus());
                    } else if (step == 15) {
                        for (auto id :
                             {"history-pending",
                              "history-thumbnail",
                              "history-source",
                              "diff-added",
                              "diff-deleted",
                              "diff-modified"}) {
                            EXPECT(control(id)->IsVisible());
                        }
                        const auto subtitle =
                            std::static_pointer_cast<UI::Label>(control("history-subtitle"));
                        std::printf(
                            "timeline saved=%s draft=%s\n",
                            std::string(subtitle->GetText()).c_str(),
                            std::string(desktop.history_draft_->GetText()).c_str());
                        EXPECT(subtitle->GetText().find("3 项更改") != std::string::npos);
                        EXPECT(desktop.history_draft_->GetText() == DraftSubtitle(2));
                        savePixels(
                            folder / "client-history-timeline.png", paintClient(false), false);
                        const auto owner = PocketFolder::Detail::HistoryWindow();
                        EXPECT(owner > 0);
                        std::printf("AppKit history=%ld\n", owner);
                        std::fflush(stdout);
                    } else if (historyPreview < 4) {
                        if (historyPreview % 2 == 0) {
                            EXPECT(
                                desktop.page_ == Page::HISTORY &&
                                !desktop.window_->IsInputBlocked());
                            if (historyPreview == 2) {
                                auto& directory = desktop.disk_->directory_;
                                (void)directory.Poll();
                                if (directory.Loading()) {
                                    EXPECT(++attempts < 8);
                                    return;
                                }
                                EXPECT(directory.Transferred());
                                std::ifstream exported(
                                    folder / "removed-copy.md", std::ios::binary);
                                EXPECT(
                                    std::string(std::istreambuf_iterator<char>(exported), {}) ==
                                    "selection");
                                SUCCESSFUL(directory.Close());
                                std::puts(
                                    "PASS deleted file exported from the prior snapshot without "
                                    "changing pages");
                            }
                            activate(historyPreview == 0 ? "open-deleted" : "open-cover");
                            attempts = 0;
                        } else {
                            auto modal = dialogRoot.lock();
                            if (!modal || !desktop.modal_ || desktop.modal_->IsClosed()) {
                                EXPECT(++attempts < 8);
                                return;
                            }
                            auto& group = static_cast<Group&>(*modal);
                            EXPECT(
                                desktop.window_->IsInputBlocked() &&
                                group.FindViewById("preview-source"));
                            if (historyPreview == 1) {
                                const auto before = std::dynamic_pointer_cast<UI::MarkdownView>(
                                    group.FindViewById("preview-markdown"));
                                EXPECT(before && before->GetMarkdown() == "selection");
                                desktop.open_picker_ = [&](UI::Application&,
                                                           UI::FilePickerOptions            config,
                                                           UI::FilePickerWindow::Completion done) {
                                    EXPECT(
                                        config.mode_ == UI::FilePickerMode::SAVE_FILE &&
                                        config.window_.owner_ == desktop.modal_);
                                    picked = std::move(done);
                                    return std::make_shared<TestWindow>();
                                };
                                auto button = group.FindViewById("dialog-submit");
                                EXPECT(button && button->RequestFocus());
                                EXPECT(button->GetElementHost()->OnTextInput(
                                    UI::MakeTextCommand(UI::TextCommand::ACTIVATE)));
                                EXPECT(picked && desktop.picker_);
                                desktop.picker_->Close();
                                auto finish = std::move(picked);
                                finish(
                                    std::vector<std::filesystem::path>{folder / "removed-copy.md"});
                                desktop.open_picker_ = {};
                            } else {
                                EXPECT(group.FindViewById("preview-image") != nullptr);
                                std::puts(
                                    "PASS timeline previews deleted file at the prior version and "
                                    "selected cover in modal windows");
                            }
                            desktop.modal_->Close();
                        }
                        ++historyPreview;
                        return;
                    } else {
                        activate("restore-version");
                    }
                } else if (step % 2 == 1) {
                    EXPECT(desktop.modal_ && !desktop.modal_->IsClosed());
                    EXPECT(desktop.window_->IsInputBlocked() && desktop.Owner() == desktop.modal_);
                    const auto metrics       = desktop.modal_->GetMetrics();
                    const int  expectedWidth = step == 5 ? kDiskFormWidth : kFormWidth;
                    EXPECT(metrics.GetLogicalWidth() == expectedWidth);
                    EXPECT(
                        PocketFolder::Detail::AuditModal(
                            step / 2, expectedWidth, static_cast<int>(metrics.GetLogicalHeight())));
                    desktop.modal_->Close();
                } else {
                    EXPECT(!desktop.window_->IsInputBlocked());
                    if (step == 0) {
                        EXPECT(desktop.selected_ == selected);
                        EXPECT(PocketFolder::Detail::AuditOwner());
                        std::printf(
                            "AppKit mode selector x=%.3f width=%.1f attached=%d\n",
                            indicator->GetTransform().getTranslateX(),
                            indicator->GetBounds().width(),
                            control("view-indicator") == indicator);
                        std::fflush(stdout);
                        EXPECT(indicator->GetTransform().isIdentity());
                        desktop.grid_ = false;
                        EXPECT(desktop.host_->SetRoot(desktop.Build()));
                        VersionDialog(desktop);
                    } else if (step == 2) {
                        MountHelp(desktop);
                    } else if (step == 4) {
                        DiskDialog(desktop, true);
                    } else if (step == 6) {
                        activate("workspace-new");
                    } else if (step == 8) {
                        activate("workspace-rename");
                    } else if (step == 10) {
                        activate("workspace-delete");
                    } else {
                        desktop.window_->Close();
                        app->Quit();
                    }
                }
                ++step;
            });
        EXPECT(timer != 0);
        app->Run();
        app->CancelTimer(timer);
        if (sample) {
            app->CancelTimer(sample);
        }
        std::printf("AppKit modal CPU submissions=%u\n", *dialogFrames);
        EXPECT(*dialogFrames >= 6);
        EXPECT(step == (settings ? 50 : services ? 28 : assets ? 35 : 13));
        if (assets) {
            std::puts(
                "PASS 18 retained versions, snapshot thumbnail after rapid switching, live draft "
                "isolation, three change types and AppKit restore");
        }
        std::puts(
            "PASS grid selection and six AppKit owner-modal windows, input blocked on open and "
            "restored on close");
    }
}
#endif

/**
 * @brief Check a multi-chunk transfer, exclusive targets and atomic namespace changes.
 * @param folder Isolated directory supplied by the test runner.
 */
void Transfers(const std::filesystem::path& folder) {
    const auto  source      = folder / "input.dat";
    const auto  destination = folder / "output.dat";
    std::string bytes(2 * 1024 * 1024 + 37, '\0');
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<char>((i * 31 + (i >> 10)) & 255);
    }
    {
        std::ofstream output(source, std::ios::binary);
        EXPECT(output.write(bytes.data(), bytes.size()).good());
    }
    Disk disk;
    SUCCESSFUL(disk.Open(folder / "transfer.strata", true));
    SUCCESSFUL(disk.Catalog().CreateWorkspace("test"));
    auto& dir  = disk.directory_;
    auto  wait = [&] {
        while (dir.Loading()) {
            if (!dir.Poll()) {
                std::this_thread::yield();
            }
        }
        SUCCESSFUL(dir.Result());
    };
    dir.Start(disk.Catalog(), nullptr, "test", "/", 0);
    wait();
    auto copy = [source](Workspace& workspace) { return ImportFile(workspace, source, "/bin"); };
    SUCCESSFUL(dir.Transfer("/", 0, copy));
    EXPECT(dir.Transfer("/", 0, copy) == Status::BUSY);
    EXPECT(dir.Close() == Status::BUSY);
    wait();
    SUCCESSFUL(dir.TransferResult());
    EXPECT(dir.Names().size() == 1 && dir.Names().front() == "bin");
    SUCCESSFUL(dir.Transfer("/", 0, copy));
    wait();
    EXPECT(dir.TransferResult() == Status::ALREADY_EXISTS && dir.Names().size() == 1);
    const auto detached = dir.Borrow();
    EXPECT(static_cast<bool>(detached));
    SUCCESSFUL(dir.Close());
    dir.Start(disk.Catalog(), nullptr, "test", "/", 0);
    wait();
    EXPECT(!detached([](Workspace&) { EXPECT(false); }));
    SUCCESSFUL(dir.Close());
    SUCCESSFUL(disk.Use("test", [&](Workspace& workspace) {
        SUCCESSFUL(CreateText(workspace, "/note", "备忘录"));
        EXPECT(CreateText(workspace, "/note", "no") == Status::ALREADY_EXISTS);
        EXPECT(RenameEntry(workspace, "/note", "/bin") == Status::ALREADY_EXISTS);
        SUCCESSFUL(SaveVersion(workspace, "original", ""));
        SUCCESSFUL(RenameEntry(workspace, "/note", "/新名称"));
        SUCCESSFUL(CreateText(workspace, "/note", "replacement"));
        SUCCESSFUL(SaveVersion(workspace, "renamed", ""));
        std::vector<Strata::FileVersion> old, current;
        SUCCESSFUL(FileRecords(workspace, "/新名称", 0, old));
        EXPECT(old.size() == 2 && old.front().path_ == "/新名称" && old.back().path_ == "/note");
        const auto original = old.back().snapshot_.version_;
        SUCCESSFUL(FileRecords(workspace, "/note", 0, current));
        EXPECT(current.size() == 1 && current.front().snapshot_.label_ == "renamed");
        SUCCESSFUL(FileRecords(workspace, "/note", original, old));
        EXPECT(old.size() == 2 && old.front().path_ == "/新名称");
        std::vector<unsigned char> preview;
        SUCCESSFUL(PreviewBytes(workspace, "/note", original, 9, preview));
        EXPECT(std::string(preview.begin(), preview.end()) == "备忘录");
        EXPECT(
            PreviewBytes(workspace, "/note", original, 8, preview) == Status::TOO_LARGE &&
            preview.empty());
        EXPECT(
            PreviewBytes(workspace, "/bin", 0, 16384, preview) == Status::TOO_LARGE &&
            preview.empty());
        SUCCESSFUL(PreviewBytes(workspace, "/note", 0, 11, preview));
        EXPECT(std::string(preview.begin(), preview.end()) == "replacement");
        std::puts(
            "PASS stale read lease, exact preview bounds, renamed history and live name reuse");
        std::vector<unsigned char> content;
        SUCCESSFUL(workspace.ReadFile("/新名称", content));
        EXPECT(std::string(content.begin(), content.end()) == "备忘录");
        SUCCESSFUL(ExportLive(workspace, "/bin", destination));
        EXPECT(ExportLive(workspace, "/新名称", destination) == Status::ALREADY_EXISTS);
        return workspace.RemoveFile("/新名称");
    }));
    SUCCESSFUL(disk.Close());
    std::ifstream input(destination, std::ios::binary);
    std::string   actual{std::istreambuf_iterator<char>(input), {}};
    EXPECT(bytes == actual);
    std::puts("PASS multi-chunk binary transfer, busy guard, no overwrite, rename and delete");
}

/**
 * @brief Check persistent preferences, disk exclusivity, multilingual logs, history and offline
 * checks.
 * @param folder Isolated directory supplied by the test runner.
 */
void Storage(const std::filesystem::path& folder) {
    auto privateKey = folder / "private.pem";
    auto publicKey  = folder / "public.pem";
    Seal::GenerateKeyPair(privateKey, publicKey);
    std::ifstream     input(publicKey);
    const std::string pem((std::istreambuf_iterator<char>(input)), {});
    {
        Preferences preferences(folder);
        EXPECT(preferences.LanguagePolicy() == "system" && preferences.Put("language", "zh"));
        License license(preferences, pem);
        EXPECT(license.Current() == Edition::FREE);
        EXPECT(license.Activate("invalid") == Activation::INVALID);
        const auto token =
            Seal::SignedString::Sign("PocketFolder/v1/perpetual/plus/test", privateKey);
        EXPECT(
            license.Activate(token) == Activation::ACCEPTED && license.Current() == Edition::PLUS);
        EXPECT(license.Activate(token + "a") == Activation::INVALID);
    }
    Preferences preferences(folder);
    EXPECT(preferences.LanguagePolicy() == "zh");
    License license(preferences, pem);
    EXPECT(license.Current() == Edition::PLUS);
    EXPECT(
        license.Activate(
            Seal::SignedString::Sign("PocketFolder/v1/perpetual/pro/test", privateKey)) ==
        Activation::ACCEPTED);
    const auto savedCode = preferences.Get("activation");
    EXPECT(
        license.Activate(
            Seal::SignedString::Sign("PocketFolder/v1/perpetual/plus/previous", privateKey)) ==
        Activation::DOWNGRADE);
    EXPECT(
        license.Activate(Seal::SignedString::Sign("Other/v1/perpetual/pro/test", privateKey)) ==
        Activation::INVALID);
    EXPECT(license.Activate(std::string(4097, 'a')) == Activation::TOO_LONG);
    EXPECT(license.Current() == Edition::PRO && preferences.Get("activation") == savedCode);
    EXPECT(License(preferences, pem).Current() == Edition::PRO);
    License unconfigured(preferences, {});
    EXPECT(
        !unconfigured.Configured() && unconfigured.Activate(savedCode) == Activation::UNCONFIGURED);
    EXPECT(preferences.Get("activation") == savedCode);
    const auto config = folder / "test-store.ini";
    {
        std::ofstream stream(config);
        stream << "plus_url=https://example.org/buy/plus\r\npro_url=https://example.org/buy/pro\n";
    }
    EXPECT(StoreLink(config, Edition::PLUS) == "https://example.org/buy/plus");
    EXPECT(StoreLink(config, Edition::PRO) == "https://example.org/buy/pro");
    EXPECT(StoreLink(config, Edition::FREE).empty());
    EXPECT(IsStoreLink("https://example.org/buy/plus") && !IsStoreLink("javascript:invalid"));
    std::puts("PASS Store, language, restart, signed Plus and Pro, rejected tampering");
    Disk       disk, duplicate;
    const auto path = folder / "工作盘.strata";
    EXPECT(disk.Open(path, false) == Status::NOT_FOUND);
    SUCCESSFUL(disk.Open(path, true));
    EXPECT(duplicate.Open(path, true) == Status::ALREADY_EXISTS);
    SUCCESSFUL(disk.Catalog().CreateWorkspace("A"));
    std::string note;
    for (int i = 0; i < 2048; ++i) {
        note += "🌍";
    }
    EXPECT(ValidLog(note) && !ValidLog(note + "字") && !ValidLog(std::string("a\0b", 3)));
    SUCCESSFUL(disk.Use("A", [&](Workspace& workspace) {
        SUCCESSFUL(workspace.WriteFile("/old", "data"));
        SUCCESSFUL(SaveVersion(workspace, "中文", note));
        EXPECT(SaveVersion(workspace, "", "unchanged") == Status::NO_CHANGES);
        SUCCESSFUL(workspace.RemoveFile("/old"));
        return SaveVersion(workspace, "delete", "removed");
    }));
    SUCCESSFUL(disk.Close());
    SUCCESSFUL(disk.Open(path, false));
    SUCCESSFUL(disk.Use("A", [&](Workspace& workspace) {
        std::vector<Strata::Snapshot> versions;
        SUCCESSFUL(workspace.GetVersions(versions));
        EXPECT(versions.size() == 2 && versions.back().message_ == note);
        SUCCESSFUL(workspace.Rollback(versions.back().version_));
        std::vector<unsigned char> bytes;
        SUCCESSFUL(workspace.ReadFile("/old", bytes));
        EXPECT(std::string(bytes.begin(), bytes.end()) == "data");
        return Status::SUCCESS;
    }));
    Status      read{};
    const auto* initial = disk.Describe("A", read);
    EXPECT(initial && initial->count_ == 2 && initial->recent_.back().message_.empty());
    EXPECT(initial == disk.Describe("A", read));
    EXPECT(!initial->changed_ && initial->baseline_ == initial->recent_.back().version_);
    SUCCESSFUL(disk.Use("A", [](Workspace& space) { return space.WriteFile("/old", "edited"); }));
    const auto* edited = disk.Describe("A", read);
    EXPECT(edited && edited->changed_ && edited->baseline_ == edited->recent_.back().version_);
    SUCCESSFUL(disk.Use("A", [&](Workspace& workspace) {
        SUCCESSFUL(workspace.WriteFile("/old", "edited"));
        return SaveVersion(workspace, "After restore", "Updated");
    }));
    const auto* updated = disk.Describe("A", read);
    EXPECT(updated && updated->count_ == 3 && updated->recent_.size() == 3 && !updated->changed_);
    EXPECT(updated->recent_.front().label_ == "After restore");
    disk.directory_.Start(disk.Catalog(), nullptr, "A", "/", 0);
    while (disk.directory_.Loading()) {
        (void)disk.directory_.Poll();
    }
    EXPECT(disk.directory_.Names().size() == 1);
    SUCCESSFUL(disk.directory_.Close());
    auto& check = disk.inspection_;
    SUCCESSFUL(check.Start(Strata::Dev::DoctorMode::CHECK));
    EXPECT(disk.Busy() && disk.Open(path, false) == Status::BUSY);
    EXPECT(
        disk.Close() == Status::BUSY &&
        check.Start(Strata::Dev::DoctorMode::CHECK) == Status::BUSY);
    while (!check.Poll()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    SUCCESSFUL(check.Report().status_);
    EXPECT(check.Finished() && !disk.Busy());
    const auto backup = folder / "offline-original.strata";
    std::filesystem::rename(path, backup);
    Disk replacement;
    SUCCESSFUL(replacement.Open(path, true));
    SUCCESSFUL(replacement.Close());
    EXPECT(check.Start(Strata::Dev::DoctorMode::RECOVER) == Status::CONFLICT);
    EXPECT(disk.Open(path, false) == Status::CONFLICT && check.Finished());
    std::filesystem::rename(path, folder / "offline-replacement.strata");
    std::filesystem::rename(backup, path);
    SUCCESSFUL(check.Start(Strata::Dev::DoctorMode::CHECK));
    check.Cancel();
    check.Cancel();
    EXPECT(check.Stopping() && !check.Finished());
    while (!check.Poll()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto outcome = check.Report().status_;
    EXPECT((outcome == Status::CANCELLED || outcome == Status::SUCCESS) && !check.Stopping());
    std::puts("PASS offline disk identity, busy guard and stop acknowledgement");
    SUCCESSFUL(disk.Open(path, false));
    SUCCESSFUL(disk.Catalog().RenameWorkspace("A", "B"));
    SUCCESSFUL(disk.Catalog().DeleteWorkspace("B"));
    SUCCESSFUL(disk.Close());
    std::puts(
        "PASS storage, 2048 four-byte characters, rollback, directory, offline doctor, rename, "
        "delete");
}
}

/**
 * @brief Exercise the UI's read-only diff budget, backup guard and actual saved baseline.
 * @param folder Temporary directory reserved by the runner.
 */
static void HistorySafety(const std::filesystem::path& folder) {
    Disk disk;
    SUCCESSFUL(disk.Open(folder / "boundaries.strata", true));
    SUCCESSFUL(disk.Catalog().CreateWorkspace("Diff"));
    std::int64_t base = 0, target = 0;
    SUCCESSFUL(disk.Use("Diff", [&](Workspace& space) {
        SUCCESSFUL(space.WriteFile("/before.md", "v1"));
        SUCCESSFUL(space.WriteFile("/image.png", "v1"));
        SUCCESSFUL(space.CreateVersion(base, "before"));
        SUCCESSFUL(space.RemoveFile("/before.md"));
        SUCCESSFUL(space.WriteFile("/image.png", "v2"));
        SUCCESSFUL(space.CreateDirectory("/新增"));
        for (unsigned i = 0; i < 1100; ++i) {
            SUCCESSFUL(space.WriteFile("/新增/" + std::to_string(i) + ".txt", "test"));
        }
        SUCCESSFUL(space.CreateVersion(target, "after"));
        SUCCESSFUL(space.WriteFile("/before.md", "unversioned"));
        SUCCESSFUL(space.RemoveFile("/image.png"));
        return Status::SUCCESS;
    }));
    auto token   = std::make_shared<int>(0);
    auto compare = [&](std::int64_t from, std::int64_t to, Status expected, bool abandon) {
        int  callbacks = 0;
        auto done      = [&](Status result, Comparison rows) {
            ++callbacks;
            EXPECT(result == expected);
            if (result != Status::SUCCESS) {
                EXPECT(rows.paths_.empty() && rows.types_.empty());
                return;
            }
            EXPECT(rows.paths_.size() == 1103 && rows.types_.size() == 1103);
            EXPECT(
                rows.paths_[0] == "/before.md" && rows.paths_[1] == "/image.png" &&
                rows.paths_[2] == "/新增");
            EXPECT(
                rows.types_[0].kind_ == (from == base ? ChangeKind::DELETED : ChangeKind::ADDED));
            EXPECT(rows.types_[1].kind_ == ChangeKind::MODIFIED);
            for (std::size_t i = 2; i < rows.paths_.size(); ++i) {
                EXPECT(
                    rows.types_[i].kind_ ==
                    (from == base ? ChangeKind::ADDED : ChangeKind::DELETED));
                EXPECT(rows.types_[i].folder_ == (i == 2));
            }
        };
        auto& task = disk.comparison_;
        SUCCESSFUL(task.Start(disk.Catalog(), nullptr, "Diff", from, to, token, done));
        EXPECT(task.Start(disk.Catalog(), nullptr, "Diff", from, to, token, done) == Status::BUSY);
        EXPECT(disk.Close() == Status::BUSY);
        if (abandon) {
            token.reset();
        }
        auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (task.Active()) {
            EXPECT(std::chrono::steady_clock::now() < until);
            task.Poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        task.Poll();
        EXPECT(callbacks == (abandon ? 0 : 1));
    };
    compare(base, target, Status::SUCCESS, false);
    compare(target, base, Status::SUCCESS, false);
    compare(base, target + 1, Status::NOT_FOUND, false);
    compare(base, target, Status::SUCCESS, true);
    if (!std::getenv("POCKET_PREFERENCES_TEST")) {
        SUCCESSFUL(disk.Catalog().DeleteWorkspace("Diff"));
    }
    std::puts(
        "PASS 1103 forward and reverse change types, expired version, stale owner, duplicate and "
        "close guards");
    SUCCESSFUL(disk.Catalog().CreateWorkspace("A"));
    SUCCESSFUL(disk.Use("A", [](Workspace& space) {
        bool changed = true;
        SUCCESSFUL(space.HasChanges(changed));
        EXPECT(!changed);
        std::int64_t first = 0, second = 0, third = 0;
        SUCCESSFUL(space.SetRetention(3));
        std::string large((1 << 20) + 1, 'a');
        SUCCESSFUL(space.WriteFile("/large", large));
        SUCCESSFUL(space.HasChanges(changed));
        EXPECT(changed);
        SUCCESSFUL(space.CreateVersion(first, "one"));
        SUCCESSFUL(space.HasChanges(changed));
        EXPECT(!changed);
        large.back() = 'b';
        SUCCESSFUL(space.WriteFile("/large", large));
        SUCCESSFUL(space.CreateVersion(second, "two"));

        std::vector<std::string> paths;
        bool                     more = false;
        SUCCESSFUL(space.PreviewDiff(first, second, paths, more));
        EXPECT(more && paths.empty());
        SUCCESSFUL(space.DiffVersions(first, second, paths));
        EXPECT(paths.size() == 1 && paths.front() == "/large");
        for (unsigned i = 0; i < 80; ++i) {
            SUCCESSFUL(space.WriteFile("/added-" + std::to_string(i), "text"));
        }
        SUCCESSFUL(space.CreateVersion(third, "three"));
        SUCCESSFUL(space.PreviewDiff(second, third, paths, more));
        std::printf("history sample paths=%zu truncated=%d\n", paths.size(), more);
        EXPECT(more && !paths.empty() && paths.size() <= 32);
        const auto subset = paths;
        SUCCESSFUL(space.DiffVersions(second, third, paths));
        std::printf("complete diff paths=%zu\n", paths.size());
        EXPECT(
            paths.size() == 80 &&
            std::includes(paths.begin(), paths.end(), subset.begin(), subset.end()));
        SUCCESSFUL(space.PreviewDiff(first, first, paths, more));
        EXPECT(!more && paths.empty());

        RestorePlan plan{.version_ = first, .backup_ = true};
        SUCCESSFUL(InspectRestore(space, plan));
        EXPECT(!plan.full_ && !plan.changed_);
        SUCCESSFUL(RestoreVersion(space, plan, "unused"));
        SUCCESSFUL(space.HasChanges(changed));
        EXPECT(!changed);
        EXPECT(SaveVersion(space, "duplicate", "") == Status::NO_CHANGES);
        SUCCESSFUL(space.WriteFile("/draft", "keep me"));
        EXPECT(RestoreVersion(space, plan, "stale") == Status::CONFLICT);
        SUCCESSFUL(InspectRestore(space, plan));
        EXPECT(plan.full_ && plan.changed_);
        EXPECT(RestoreVersion(space, plan, "would prune") == Status::CONFLICT);
        std::vector<unsigned char> bytes;
        SUCCESSFUL(space.ReadFile("/draft", bytes));
        EXPECT(std::string(bytes.begin(), bytes.end()) == "keep me");
        std::vector<Strata::Snapshot> snapshots;
        SUCCESSFUL(space.GetVersions(snapshots));
        EXPECT(snapshots.size() == 3 && snapshots.back().version_ == first);
        RetentionPlan retention;
        SUCCESSFUL(InspectRetention(space, retention));
        EXPECT(retention.Excess(1) == 2 && retention.Excess(4) == 0);
        EXPECT(ApplyRetention(space, retention, 1, false) == Status::CONFLICT);
        EXPECT(ApplyRetention(space, retention, 0, true) == Status::INVALID_ARGUMENT);
        SUCCESSFUL(ApplyRetention(space, retention, 4, false));
        EXPECT(ApplyRetention(space, retention, 1, true) == Status::CONFLICT);
        SUCCESSFUL(InspectRestore(space, plan));
        EXPECT(!plan.full_ && plan.changed_);
        SUCCESSFUL(RestoreVersion(space, plan, "safe"));
        SUCCESSFUL(space.GetVersions(snapshots));
        EXPECT(snapshots.size() == 4 && snapshots.front().label_ == "safe");
        SUCCESSFUL(space.At(snapshots.front().version_).ReadFile("/draft", bytes));
        EXPECT(std::string(bytes.begin(), bytes.end()) == "keep me");
        EXPECT(space.ReadFile("/draft", bytes) == Status::NOT_FOUND);
        SUCCESSFUL(space.HasChanges(changed));
        EXPECT(!changed);
        return Status::SUCCESS;
    }));
    SUCCESSFUL(disk.Close());
    SUCCESSFUL(disk.Open(folder / "boundaries.strata", false));
    SUCCESSFUL(disk.Use("A", [&](Workspace& space) {
        bool changed = true;
        SUCCESSFUL(space.HasChanges(changed));
        EXPECT(!changed);
        std::vector<Strata::Snapshot>                      markers;
        std::vector<std::pair<std::int64_t, std::int64_t>> parents;
        SUCCESSFUL(space.GetVersionGraph(markers, parents));
        EXPECT(markers.size() == 4 && parents.size() == 4);
        EXPECT(parents[0].first == markers[3].version_ && parents[0].second == 0);
        SUCCESSFUL(space.SetRetention(2));
        SUCCESSFUL(space.GetVersionGraph(markers, parents));
        EXPECT(markers.size() == 2 && parents.size() == 2);
        EXPECT(parents[0].first != markers[1].version_);
        std::puts("PASS restore origin after reopen and retention, no invented adjacency");
        return Status::SUCCESS;
    }));
    SUCCESSFUL(disk.Close());
    std::puts(
        "PASS bounded marker preview, oversized comparison fallback, restored baseline on reopen, "
        "stale and full backup guards");
}

/**
 * @brief Run all checks without modifying the active application profile.
 * @param argc Argument count.
 * @param argv Unique temporary directory supplied by the test runner.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    std::setbuf(stdout, nullptr);
#ifdef __APPLE__
    if (argc == 3 && std::string_view(argv[1]) == "--notify") {
        PocketFolder::Platform::Runtime runtime;
        return runtime.Acquire(argv[2]) == PocketFolder::Platform::Admission::NOTIFIED ? 0 : 1;
    }
#endif
    EXPECT(argc == 2 && std::filesystem::create_directories(argv[1]));
#ifdef __APPLE__
    if (std::getenv("POCKET_DROP_TEST")) {
        FinderDrop(std::filesystem::absolute(argv[1]));
        return 0;
    }
    if (std::getenv("POCKET_FIRST_TEST")) {
        FirstRunSession(std::filesystem::absolute(argv[1]));
        return 0;
    }
    if (std::getenv("POCKET_RESIZE_TEST")) {
        ResizeSession(std::filesystem::absolute(argv[1]));
        return 0;
    }
    if (std::getenv("POCKET_TRAY_TEST")) {
        TraySession(std::filesystem::absolute(argv[1]));
        return 0;
    }
#endif
    if (std::getenv("POCKET_MOUNT_TEST")) {
        return MountedRoundTrip(argv[1]) ? 0 : 1;
    }
    Views();
    for (std::int64_t version = 1; version <= 7; ++version) {
        const auto ink = VersionInk(version);
        EXPECT(ink == VersionInk(version + 7));
        EXPECT(ink != VersionInk(0) && ink != kRisk);
        EXPECT(SkColorGetG(ink) >= 160 && SkColorGetB(ink) >= 100);
        for (std::int64_t prior = 1; prior < version; ++prior) {
            EXPECT(VersionInk(prior) != ink);
        }
    }
    std::puts("PASS distinct pastel snapshot colors, separate draft and warning colors");
    ScrollStates();
    Storage(argv[1]);
    HistorySafety(argv[1]);
    Transfers(argv[1]);
#ifdef __APPLE__
    if (std::getenv("POCKET_RENDER_TEST")) {
        const auto screens = std::filesystem::path(argv[1]) / "screens";
        DesktopViews(screens);
        if (std::getenv("POCKET_PREFERENCES_TEST") && std::getenv("POCKET_MODAL_TEST")) {
            Preferences reopened(screens);
            License     verified(reopened, ReadSetting(screens.parent_path() / "public.pem"));
            EXPECT(reopened.LanguagePolicy() == "en" && verified.Current() == Edition::PRO);
            std::puts("PASS reopened profile with English locale and verified Pro entitlement");
        }
    }
#endif
    return 0;
}
