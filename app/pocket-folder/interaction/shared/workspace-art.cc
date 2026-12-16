/**
 * @file workspace-art.cc
 * @brief Tint the two folder surfaces without modifying the gray branch or ordinary folders.
 */

#include "workspace-art.h"
#include "../../biz/settings/files.h"
#include "../../platform/desktop.h"
#include <array>
#include <cstdio>

namespace XOS::PocketFolder {

namespace {

/** @brief Coordinated tab and face colors, in persistent preference order. */
struct FolderPaint {
    /** @brief Back tab. */
    SkColor tab_;
    /** @brief Front surface and picker chip. */
    SkColor face_;
};

constexpr std::array<FolderPaint, Disk::color_count_> kPaint{
    {
     {0xff3276d7, 0xff65b8ff},
     {0xff228e93, 0xff55d5cb},
     {0xff40965d, 0xff83d99c},
     {0xffcb8e29, 0xffffcc68},
     {0xffcf7241, 0xffffa472},
     {0xffbc5f8b, 0xfff096bf},
     {0xff805fc7, 0xffba9ffa},
     }
};

/**
 * @brief Replace a bundled SVG paint token, preserving the original geometry.
 * @param svg Packaged icon source.
 * @param token Original fill.
 * @param paint Requested opaque color.
 * @return True when the expected surface exists.
 */
bool ReplaceFill(std::string& svg, std::string_view token, SkColor paint) {
    const auto offset = svg.find(token);
    if (offset == std::string::npos) {
        return false;
    }
    char value[8];
    std::snprintf(value, sizeof(value), "#%06X", static_cast<unsigned>(paint & 0xffffff));
    svg.replace(offset, token.size(), value);
    return true;
}

}  // namespace

/**
 * @brief Resolve the main folder fill for a color chip.
 * @param index Palette index.
 * @return Opaque foreground color.
 */
SkColor FolderColor(std::size_t index) {
    return kPaint[index < kPaint.size() ? index : 0].face_;
}

/**
 * @brief Repaint a workspace icon while keeping its branch paths intact.
 * @param image Existing SVG control.
 * @param color Selected folder palette index.
 */
void SetWorkspaceArt(UI::SvgView& image, std::size_t color) {
    const auto path = Platform::Assets() / "images/workspace-0.svg";
    if (color && color < kPaint.size()) {
        static const auto source = ReadSetting(path);
        auto              svg    = source;
        const auto        paint  = kPaint[color];
        if (ReplaceFill(svg, "#3276D7", paint.tab_) && ReplaceFill(svg, "#65B8FF", paint.face_) &&
            image.SetSvg(svg)) {
            return;
        }
    }
    (void)image.LoadBundledFile(DisplayPath(path));
}

/**
 * @brief Append workspace artwork to a retained view.
 * @param parent Target row or preview.
 * @param color Selected folder palette index.
 * @param size Logical square before any caller-specific fitting.
 * @return Attached SVG control.
 */
std::shared_ptr<UI::SvgView> WorkspaceArt(Group& parent, std::size_t color, int size) {
    auto image = std::make_shared<UI::SvgView>();
    SetWorkspaceArt(*image, color);
    image->SetSize(SkSize::Make(size, size));
    image->SetAttribute("flex-shrink", "0");
    parent.AddChild(image);
    return image;
}

}  // namespace XOS::PocketFolder
