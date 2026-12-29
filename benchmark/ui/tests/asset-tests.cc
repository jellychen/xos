/**
 * @file asset-tests.cc
 * @brief Exercise the same UI asset tree as a directory and a compressed archive.
 */
#include "ui/assets/assets.h"
#include "ui/assets/skia.h"
#include "ui/backend/cursor.h"
#include "ui/builder/layout-builder.h"
#include "ui/view/controller/ext/markdown-parser.h"
#include "ui/intl/string-catalog.h"
#include "ui/view/views.h"
#include "common/files/temporary-directory.h"
#include "common/strings/base64.h"
#if defined(XOS_UI_HAS_ROF)
#include "components/rof/pack.h"
#endif

#include <array>
#include <fstream>
#include <iostream>

namespace XOS::UI {
namespace {
namespace FS = std::filesystem;

/** @brief Exercise relative, explicitly named and default URLs in one XML tree. */
bool LoadFixture(const std::string& prefix) {
    std::string error;
    const auto layout = BuildLayoutFile(Assets::FromUtf8(prefix + "views/main.xml"), {}, error);
    if (!layout) {
        std::cerr << error << '\n';
        return false;
    }
    if (!BuildLayoutFile(Assets::FromUtf8(prefix + "root.xml"), {}, error) ||
        !LoadThemePackage(Assets::FromUtf8(prefix + "themes"), error) ||
        !StringCatalog::Load(std::array{Assets::FromUtf8(prefix + "demo-strings.xml")}, "en", error)) {
        std::cerr << error << '\n';
        return false;
    }
    const auto directory = Assets::FromUtf8(prefix + "views/");
    const auto relative = ParseCursorStyle("url(../red.png), default", directory);
    const auto absolute = ParseCursorStyle("url(assets://abc:/red.png), default");
    const auto runs = Detail::ParseMarkdown("![dot](../red.png)", {}, {}, {}, directory);
    if (!relative || !relative->image_ || !absolute || !absolute->image_ ||
        !runs || runs->empty() || !runs->front().image_) {
        std::cerr << "Could not resolve cursor or Markdown image under " << prefix << '\n';
        return false;
    }
    const auto provider = Assets::Resources(prefix + "views/");
    const auto pixel = provider->loadImageAsset("../", "red.png", "");
    const auto text = Assets::ReadText(Assets::FromUtf8(prefix + "a/b2.txt"));
    const auto unicode = Assets::ReadText(Assets::FromUtf8(prefix + "a/中文.txt"));
    return pixel && text && text.GetValue() == std::string(8192, 'x') &&
           unicode && unicode.GetValue() == "资源" && !Assets::ReadText(prefix + "a/b2.txt", 8191) &&
           !Assets::ReadFile(prefix + "missing.png") && !Assets::ReadFile(prefix + "../outside.txt");
}

}  // namespace

/** @brief Test mount isolation, failure handling and development-to-release switching. */
bool CheckAssets() {
    const auto temporary = Common::TemporaryDirectory::Create();
    if (!temporary) return false;
    const auto base = temporary.GetValue().Path();
    const auto root = base / "source";
    const auto samples = FS::path(NXR_UI_MARKDOWN_SAMPLE_DIRECTORY).parent_path() / "assets";
    FS::create_directories(root / "views");
    FS::create_directories(root / "a");
    FS::create_directories(root / "themes");
    for (const auto* file : {"mark.svg", "pulse.json", "gif-demo.gif", "demo-strings.xml"}) {
        FS::copy_file(samples / file, root / file);
    }
    FS::copy_file(samples / "theme.xml", root / "themes" / "light.xml");
    std::ofstream(root / "themes" / "theme-package.xml") <<
        R"(<ThemePackage version="1" id="demo" name="Theme" default="light">
             <Variant name="light" file="light.xml"/></ThemePackage>)";
    std::ofstream(root / "views" / "main.xml") <<
        R"(<Flex><SvgView src="../mark.svg"/><ImageView src="../red.png"/>
             <Button icon-src="assets://red.png"/><Button svg-icon-src="assets://abc:/mark.svg"/>
             <GifView src="../gif-demo.gif"/><LottieView src="../pulse.json"/>
             <MarkdownView src="../note.md"/><WebView src="assets://abc:/index.html"/>
             <TreeView file-icon-src="../red.png" folder-icon-src="assets://abc:/red.png"/>
           </Flex>)";
    std::ofstream(root / "root.xml") << R"(<SvgView src="mark.svg"/>)";
    std::ofstream(root / "index.html") << "<p>UI</p>";
    std::ofstream(root / "note.md") << "![dot](assets://abc:/red.png)";
    std::ofstream(root / "a" / "b2.txt") << std::string(8192, 'x');
    std::ofstream(root / "a" / u8"中文.txt") << "资源";
    std::ofstream(base / "outside.txt") << "outside";
    const auto png = Common::DecodeBase64(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC", 128);
    if (!png) return false;
    const auto& data = png.GetValue();
    std::ofstream(root / "red.png", std::ios::binary)
        .write(reinterpret_cast<const char*>(data.data()), data.size());

    if (!Assets::MountDirectory(root) || !Assets::MountDirectory("abc", root) ||
        !Assets::MountDirectory("second", root / "a") || Assets::MountDirectory("bad/name", root) ||
        Assets::MountDirectory(root) || Assets::MountDirectory("abc", base) ||
        Assets::ReadFile("assets://absent:/red.png") || Assets::ReadFile("assets://:/red.png") ||
        Assets::ReadFile("assets://abc:/../../outside.txt") ||
        !Assets::ReadFile("assets://second:/b2.txt") || !Assets::ReadFile(root / "red.png") ||
        !LoadFixture("assets://") || !LoadFixture("assets://abc:/")) return false;

    std::error_code linkError;
    FS::create_symlink(base / "outside.txt", root / "escape", linkError);
    if (!linkError && Assets::ReadFile("assets://abc:/escape")) return false;
    if (!linkError) FS::remove(root / "escape");
    if (!Assets::Unmount("abc") || Assets::ReadFile("assets://abc:/red.png") ||
        !Assets::ReadFile("assets://red.png")) return false;
#if defined(XOS_UI_HAS_ROF)
    const auto archive = base / "ui.rof";
    if (Assets::MountArchive("abc", base / "outside.txt") || !Rof::PackDirectory(root, archive) ||
        !Assets::MountArchive("abc", archive) ||
        !LoadFixture("assets://abc:/") || !Assets::Unmount() ||
        Assets::ReadFile("assets://red.png") || !Assets::MountArchive(archive)) return false;
    std::ofstream(root / "a" / "b2.txt") << "updated";
    const auto retained = Assets::LoadData("assets://abc:/a/b2.txt");
    const auto live = Assets::ReadText("assets://second:/b2.txt");
    if (!live || live.GetValue() != "updated" || !LoadFixture("assets://") ||
        !LoadFixture("assets://abc:/") || !Assets::Unmount("abc") ||
        !retained || retained->size() != 8192 || retained->bytes()[0] != 'x') return false;
#endif
    return Assets::Unmount() && Assets::Unmount("second") && !Assets::ReadFile("assets://a/b2.txt");
}

}  // namespace XOS::UI
