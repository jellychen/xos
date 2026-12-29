/**
 * @file artwork.cc
 * @brief Paints the rounded Windows installer in light and dark GDI+ palettes.
 */

#include "artwork.h"

#include "language.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

#include <objidl.h>
#include <gdiplus.h>

namespace XOS::SetupMan::Detail {

namespace {

using namespace Gdiplus;

/**
 * @brief Logical surface colors shared by controls and their parent.
 */
constexpr ARGB kLight = 0xfffafafa;
constexpr ARGB kDark  = 0xff252525;
constexpr ARGB kField = 0xff333333;

/**
 * @brief Fill a rounded surface and optionally highlight its perimeter.
 * @param g Borrowed graphics surface.
 * @param rect Logical bounds.
 * @param radius Corner radius in logical pixels.
 * @param fill Interior brush.
 * @param edge ARGB outline or zero for none.
 */
void Round(Graphics& g, RectF rect, float radius, Brush& fill, ARGB edge = 0) {
    /*
     * All corners share the same diameter and are joined by straight edges.
     */
    const float  d = radius * 2;
    GraphicsPath path;
    path.AddArc(rect.X, rect.Y, d, d, 180, 90);
    path.AddArc(rect.GetRight() - d, rect.Y, d, d, 270, 90);
    path.AddArc(rect.GetRight() - d, rect.GetBottom() - d, d, d, 0, 90);
    path.AddArc(rect.X, rect.GetBottom() - d, d, d, 90, 90);
    path.CloseFigure();
    g.FillPath(&fill, &path);
    if (edge) {
        Pen pen(edge, 0.8f);
        g.DrawPath(&pen, &path);
    }
}

/**
 * @brief Build a soft contact shadow from progressively expanded contours.
 * @param g Destination surface.
 * @param rect Surface casting the shadow.
 * @param radius Corner radius.
 * @param spread Number of translucent contours.
 */
void Shadow(Graphics& g, RectF rect, float radius, int spread) {
    rect.Y += 1;
    for (int step = 0; step < spread; ++step) {
        /*
         * Weight the inner contour more strongly for a short, diffuse shadow.
         */
        SolidBrush shade(Color(static_cast<BYTE>(11 - step), 0, 0, 0));
        rect.Inflate(0.6f, 0.6f);
        rect.Y += 0.35f;
        Round(g, rect, radius + step * 0.6f, shade);
    }
}

/**
 * @brief Fit a localized text line inside its assigned bounds.
 * @param g Borrowed graphics surface.
 * @param text Display string.
 * @param rect Logical bounds.
 * @param size Font size in logical pixels.
 * @param color ARGB text color.
 * @param bold Select the heavier typeface.
 * @param centered Center the text horizontally.
 */
void Label(
    Graphics&           g,
    const std::wstring& text,
    RectF               rect,
    float               size,
    ARGB                color,
    bool                bold     = false,
    bool                centered = false) {
    /*
     * Use the local Windows UI font and trim long custom labels to one line.
     */
    Font font(
        Localize(L"Microsoft YaHei UI", L"Segoe UI"),
        size,
        bold ? FontStyleBold : FontStyleRegular,
        UnitPixel);
    StringFormat layout;
    layout.SetFormatFlags(StringFormatFlagsNoWrap);
    layout.SetAlignment(centered ? StringAlignmentCenter : StringAlignmentNear);
    layout.SetLineAlignment(StringAlignmentCenter);
    layout.SetTrimming(StringTrimmingEllipsisCharacter);
    SolidBrush ink(color);
    g.DrawString(text.c_str(), -1, &font, rect, &layout, &ink);
}

/**
 * @brief Draw one gradient face of the default installation package glyph.
 * @param g Active header context.
 * @param points Four corners of a package face.
 * @param top Upper color.
 * @param bottom Lower color.
 */
void Face(Graphics& g, const std::array<Point, 4>& points, ARGB top, ARGB bottom) {
    /*
     * All facets share one vertical lighting direction.
     */
    LinearGradientBrush fill(Point(0, 21), Point(0, 87), Color(top), Color(bottom));
    g.FillPolygon(&fill, points.data(), 4);
}

/**
 * @brief Draw the requested application icon, falling back to a layered package glyph.
 * @param g Header drawing surface.
 * @param plan Validated application metadata.
 * @param scale Physical pixels per logical unit.
 */
void AppIcon(Graphics& g, const Installation& plan, float scale) {
    if (plan.icon_) {
        /*
         * Let the shell select the closest available image, preserving PNG alpha.
         */
        const int  size = static_cast<int>(std::lround(64 * scale));
        const auto icon = static_cast<HICON>(LoadImageW(
            GetModuleHandleW(nullptr),
            MAKEINTRESOURCEW(1),
            IMAGE_ICON,
            size,
            size,
            LR_DEFAULTCOLOR));
        if (icon) {
            const auto dc = g.GetHDC();
            DrawIconEx(
                dc,
                static_cast<int>(32 * scale),
                static_cast<int>((22 + kInset) * scale),
                icon,
                size,
                size,
                0,
                nullptr,
                DI_NORMAL);
            g.ReleaseHDC(dc);
            DestroyIcon(icon);
            return;
        }
    }

    /*
     * Use a folded box and a download badge when no application icon is supplied.
     */
    Face(
        g,
        {
            {{33, 35}, {61, 22}, {89, 35}, {61, 49}}
    },
        0xff8adeff,
        0xff1694ee);
    Face(
        g,
        {
            {{33, 35}, {61, 49}, {61, 81}, {33, 66}}
    },
        0xff42bfff,
        0xff0873d7);
    Face(
        g,
        {
            {{61, 49}, {89, 35}, {89, 66}, {61, 81}}
    },
        0xff007edf,
        0xff203ebb);
    Face(
        g,
        {
            {{44, 30}, {51, 27}, {79, 40}, {72, 44}}
    },
        0xb4ffffff,
        0x73c9f3ff);
    Face(
        g,
        {
            {{72, 44}, {79, 40}, {79, 51}, {72, 55}}
    },
        0xffd1f1ff,
        0xff6ecaff);

    /*
     * The badge uses a separate highlight, contact shadow and rounded arrow.
     */
    LinearGradientBrush badge(Point(0, 54), Point(0, 88), Color(0xffffffff), Color(0xffdbecff));
    Shadow(g, {66, 55, 31, 31}, 15.5f, 4);
    g.FillEllipse(&badge, 66, 55, 31, 31);
    Pen arrow(0xff086dd6, 2.8f);
    arrow.SetStartCap(LineCapRound);
    arrow.SetEndCap(LineCapRound);
    arrow.SetLineJoin(LineJoinRound);
    g.DrawLine(&arrow, 81.5f, 62.5f, 81.5f, 77.5f);
    const PointF head[] = {
        {   75, 71.5f},
        {81.5f,    78},
        {   88, 71.5f}
    };
    g.DrawLines(&arrow, head, 3);
}

/**
 * @brief Draw one vector command symbol in a sixteen-pixel coordinate space.
 * @param g Scaled button surface.
 * @param id Control identifier.
 * @param done Whether the primary action now launches the program.
 * @param color Foreground shared with the caption.
 * @param x Logical left edge of the symbol.
 * @param y Logical top edge of the symbol.
 */
void Symbol(Graphics& g, UINT id, bool done, ARGB color, float x, float y) {
    /*
     * Local coordinates keep all glyphs aligned to the same baseline at any DPI.
     */
    const auto state = g.Save();
    g.TranslateTransform(x, y);
    Pen stroke(color, 1.35f);
    stroke.SetStartCap(LineCapRound);
    stroke.SetEndCap(LineCapRound);
    stroke.SetLineJoin(LineJoinRound);
    if (id == kTheme) {
        g.DrawEllipse(&stroke, 2, 2, 12, 12);
        SolidBrush fill(color);
        g.FillPie(&fill, 2, 2, 12, 12, 90, 180);
    } else if (id == kSave) {
        const PointF edges[] = {
            { 2,  2},
            {11,  2},
            {14,  5},
            {14, 14},
            { 2, 14},
            { 2,  2}
        };
        g.DrawLines(&stroke, edges, 6);
        g.DrawRectangle(&stroke, 5, 9, 6, 5);
        g.DrawLine(&stroke, 5, 2, 5, 6);
        g.DrawLine(&stroke, 5, 6, 10, 6);
    } else if (
        id == kBrowse || id == kOpen || id == kInclude ||
        (id >= kFirstPicker && id < kFirstPicker + 5)) {
        const PointF folder[] = {
            { 1, 13.5f},
            { 1,  2.5f},
            { 6,  2.5f},
            { 8,  4.5f},
            {14,  4.5f},
            {14,     7}
        };
        const PointF flap[] = {
            { 1, 13.5f},
            { 3,     7},
            {15,     7},
            {13, 13.5f},
            { 1, 13.5f}
        };
        g.DrawLines(&stroke, folder, 6);
        g.DrawLines(&stroke, flap, 5);
    } else if ((id == kInstall || id == kGenerate) && !done) {
        const PointF arrow[] = {
            { 4,  7},
            { 8, 11},
            {12,  7}
        };
        const PointF tray[] = {
            { 1.5f, 11},
            { 1.5f, 14},
            {14.5f, 14},
            {14.5f, 11}
        };
        g.DrawLine(&stroke, 8, 1, 8, 10);
        g.DrawLines(&stroke, arrow, 3);
        g.DrawLines(&stroke, tray, 4);
    } else if (id == kInstall) {
        const Point triangle[] = {
            { 3,  1},
            {14,  8},
            { 3, 15}
        };
        SolidBrush fill(color);
        g.FillPolygon(&fill, triangle, 3);
    } else if (id == kDesktop) {
        g.DrawRectangle(&stroke, 1, 2, 14, 10);
        g.DrawLine(&stroke, 8, 12, 8, 15);
        g.DrawLine(&stroke, 5, 15, 11, 15);
    } else if (id == kMenu) {
        SolidBrush fill(color);
        for (int top : {1, 9}) {
            for (int left : {1, 9}) {
                g.FillRectangle(&fill, left, top, 6, 6);
            }
        }
    } else if (done) {
        const Point tick[] = {
            { 2,  8},
            { 6, 12},
            {14,  4}
        };
        g.DrawLines(&stroke, tick, 3);
    } else {
        g.DrawLine(&stroke, 3, 3, 13, 13);
        g.DrawLine(&stroke, 3, 13, 13, 3);
    }
    g.Restore(state);
}

/**
 * @brief Paint a restrained ribbon along the trailing edge of the header.
 * @param g Scaled window surface.
 * @param dark Use deeper blue tones for the dark palette.
 */
void Header(Graphics& g, bool dark) {
    /*
     * Fill the entire title area, including the custom non-client buttons.
     */
    LinearGradientBrush surface(
        Point(0, 0),
        Point(kWidth, 0),
        Color(dark ? 0xff242a32 : 0xfff6faff),
        Color(dark ? 0xff143256 : 0xffd6ebff));
    g.FillRectangle(&surface, 0, 0, kWidth, kHeaderHeight);
    g.SetClip(Rect(0, 0, kWidth, kHeaderHeight));

    /*
     * Each curve shares the same right boundary, with a pale leading highlight.
     */
    for (int layer = 0; layer < 3; ++layer) {
        const int    x = 366 + layer * 42;
        GraphicsPath path;
        path.AddBezier(x, kHeaderHeight + 1, x + 95, 93, x + 45, 16, x + 159, -27);
        path.AddLine(x + 159, -27, 630, -27);
        path.AddLine(630, -27, 630, kHeaderHeight + 1);
        path.CloseFigure();
        LinearGradientBrush band(
            Point(x, 0),
            Point(x + 200, kHeaderHeight + 2),
            Color(dark ? 0x771688f7 : 0x7adaffff),
            Color(dark ? 0x99103d84 : 0x8b69b5fe));
        Pen edge(dark ? 0x40249aff : 0x88ffffff, 1.2f);
        g.FillPath(&band, &path);
        g.DrawPath(&edge, &path);
    }
    g.ResetClip();
}

/**
 * @brief Draw a yellow Windows folder next to the native path editor.
 * @param g Scaled page surface.
 */
void Folder(Graphics& g) {
    /*
     * Overlap the tab and front face to hide seams at fractional DPI.
     */
    SolidBrush tab(0xffeda42c);
    Round(g, {44, 170, 9, 8}, 1.8f, tab);
    Round(g, {44, 172, 19, 13}, 2, tab);
    LinearGradientBrush face(Point(0, 174), Point(0, 186), Color(0xffffdd78), Color(0xffffbd36));
    Round(g, {44, 174, 19, 12}, 2, face, 0x3cbe8010);
}

}

/**
 * @brief Draw the project editor in the same style as generated wizards.
 * @param dc Borrowed drawing surface.
 * @param scale Current pixel scale.
 * @param focus Field with keyboard focus, if any.
 */
void PaintMaker(HDC dc, float scale, int focus) {
    /*
     * Use a compact header so all target programs and defaults fit on one page.
     */
    Graphics g(dc);
    g.ScaleTransform(scale, scale);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    Header(g, false);
    SolidBrush page(kLight);
    g.FillRectangle(&page, 0, 92, kWidth, kMakerHeight - 92);
    Installation defaults;
    AppIcon(g, defaults, scale);
    Label(g, L"SetupMan", {111, 12, 340, 38}, 23, 0xff172039, true);
    Label(
        g,
        Localize(
            L"选择主程序，只填写需要打包的平台。", L"Choose a program for each target platform."),
        {112, 51, 396, 26},
        14,
        0xff425775);

    /*
     * The native controls occupy the inset of each rounded border.
     */
    const wchar_t* titles[] = {
        L"Windows",
        L"macOS",
        L"Linux",
        Localize(L"应用图标", L"Icon"),
        Localize(L"保存到", L"Output"),
        Localize(L"应用名称", L"Name"),
        Localize(L"安装目录", L"Install to"),
        Localize(L"版本", L"Version")};
    SolidBrush field(0xffffffff);
    for (int index = 0; index < 8; ++index) {
        const float y     = static_cast<float>(105 + 39 * (index == 7 ? 5 : index));
        const float x     = index == 7 ? 424.0f : 117.0f;
        const float width = index == 7   ? 108.0f
                            : index == 5 ? 228.0f
                            : index == 6 ? 260.0f
                                         : 326.0f;
        Label(g, titles[index], {index == 7 ? 355.0f : 26.0f, y, 91, 32}, 14, 0xff25262b);
        Round(
            g, {x, y, width, 32}, 5, field, focus == kFirstField + index ? 0xff0067c0 : 0xffccccce);
    }
    SolidBrush footer(0xfff2f2f2);
    g.FillRectangle(&footer, 0, 420, kWidth, kMakerHeight - 420);
    Pen line(0xffdfdfdf);
    g.DrawLine(&line, 0, 420, kWidth, 420);
}

/**
 * @brief Render the installer header, path field and progress state.
 * @param dc Window drawing context.
 * @param scale Logical to physical scale factor.
 * @param plan Localized text and theme settings.
 * @param progress Current percentage, or minus one while editing.
 * @param focused Highlight the focused path editor.
 */
void PaintPage(HDC dc, float scale, const Installation& plan, int progress, bool focused) {
    /*
     * Resolve text and colors once for the current repaint.
     */
    const bool  dark  = plan.dark_;
    const auto& text  = plan.labels_;
    const ARGB  ink   = dark ? 0xfffafafa : 0xff1b1b1b;
    const ARGB  muted = dark ? 0xffbdc9d6 : 0xff505d6c;
    Graphics    g(dc);
    g.ScaleTransform(scale, scale);
    g.Clear(dark ? kDark : kLight);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    Header(g, dark);
    g.TranslateTransform(0, kInset);
    AppIcon(g, plan, scale);

    /*
     * Keep the same title, subtitle and command region alignment across stages.
     */
    const bool editing = progress < 0;
    const bool done    = progress == 100;
    Label(
        g,
        text.at(
            editing ? "title"
            : done  ? "complete"
                    : "installing"),
        {113, 19, 394, 40},
        24,
        ink,
        true);
    Label(
        g,
        text.at(
            editing ? "subtitle"
            : done  ? "ready"
                    : "progress"),
        {114, 59, 389, 26},
        14,
        muted);

    /*
     * Separate the command area from the editable settings at every stage.
     */
    SolidBrush footer(dark ? 0xff202020 : 0xfff2f2f2);
    Pen        line(dark ? 0xff393939 : 0xffe3e3e3, 0.8f);
    g.FillRectangle(&footer, 0, 318, kWidth, 78);
    g.DrawLine(&line, 0, 318, kWidth, 318);
    if (editing) {
        Label(g, text.at("location"), {29, 124, 420, 28}, 14, ink, true);
        SolidBrush field(dark ? kField : 0xffffffff);
        Round(g, {32, 159, 397, 38}, 6, field, dark ? 0xff515151 : 0xffd8d8d8);
        Pen edge(
            focused ? (dark ? 0xff60cdff : 0xff0067c0)
            : dark  ? 0xff969696
                    : 0xff8c8c8c,
            focused ? 2.0f : 1.0f);
        g.DrawLine(&edge, 36, 197, 425, 197);
        Folder(g);
        return;
    }

    Label(g, text.at("location"), {29, 153, 370, 26}, 14, ink, true);
    Label(g, plan.directory_.wstring(), {29, 181, 500, 28}, 14, muted);

    /*
     * The bar advances through extraction and changes color after publication.
     */
    SolidBrush track(dark ? 0xff424246 : 0xffe1e1e5);
    SolidBrush bar(done ? 0xff16a566 : dark ? 0xff60cdff : 0xff0067c0);
    Round(g, {32, 234, 496, 6}, 3, track);
    if (progress > 0) {
        Round(g, {32, 234, std::max(6.0f, 4.96f * progress), 6}, 3, bar);
    }
    Label(g, std::to_wstring(progress) + L"%", {458, 153, 70, 26}, 14, muted, true, true);
}

/**
 * @brief Draw Windows-style commands and square checkboxes with rounded corners.
 * @param item Native owner-draw request.
 * @param scale Logical to device scale.
 * @param dark Select the dark surface palette.
 * @param checked Selection state for shortcut options.
 * @param done Select the launch and close symbols after installation.
 */
void PaintButton(const DRAWITEMSTRUCT& item, float scale, bool dark, bool checked, bool done) {
    Graphics g(item.hDC);
    g.ScaleTransform(scale, scale);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

    /*
     * Paint in logical coordinates and derive text bounds from the real control size.
     */
    const float width   = item.rcItem.right / scale;
    const float height  = item.rcItem.bottom / scale;
    const bool  pressed = item.itemState & ODS_SELECTED;
    const bool  browse =
        item.CtlID == kBrowse || (item.CtlID >= kFirstPicker && item.CtlID < kFirstPicker + 5);
    const bool primary = item.CtlID == kInstall || item.CtlID == kGenerate;
    const bool footer =
        primary || item.CtlID == kCancel || item.CtlID == kOpen || item.CtlID == kSave;
    const ARGB               ink    = dark ? 0xfff3f3f5 : 0xff202020;
    const ARGB               accent = dark ? 0xff60cdff : 0xff0067c0;
    std::array<wchar_t, 512> caption{};
    GetWindowTextW(item.hwndItem, caption.data(), static_cast<int>(caption.size()));
    g.Clear(footer ? (dark ? 0xff202020 : 0xfff2f2f2) : (dark ? kDark : kLight));
    g.SetSmoothingMode(SmoothingModeAntiAlias);

    if (item.CtlID == kMinimize || item.CtlID == kClose) {
        /*
         * Continue the same window-wide artwork through the caption buttons.
         * The child windows provide native focus, capture and keyboard behavior.
         */
        const bool close = item.CtlID == kClose;
        const int  x     = kWidth - (close ? 1 : 2) * kCommandWidth;
        g.TranslateTransform(static_cast<float>(-x), 0);
        Header(g, dark);
        g.ResetTransform();
        g.ScaleTransform(scale, scale);

        /*
         * Test the pointer against this button after native mouse capture changes.
         */
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(item.hwndItem, &point);
        const bool hot = PtInRect(&item.rcItem, point) != FALSE;
        if (hot || pressed) {
            SolidBrush hover(
                close ? (pressed ? 0xffbd1720 : 0xffc42b1c) : (dark ? 0x25ffffff : 0x1c000000));
            g.FillRectangle(&hover, 0.0f, 0.0f, width, height);
        }

        /*
         * Align both glyphs to the center of their native hit targets.
         */
        Pen         glyph(close && (hot || pressed) ? 0xffffffff : ink, 1.1f);
        const float cx = width / 2;
        const float cy = height / 2;
        if (close) {
            g.DrawLine(&glyph, cx - 5, cy - 5, cx + 5, cy + 5);
            g.DrawLine(&glyph, cx - 5, cy + 5, cx + 5, cy - 5);
        } else {
            g.DrawLine(&glyph, cx - 5, cy, cx + 5, cy);
        }
        return;
    }

    /*
     * A fine bottom edge and a one-pixel shadow separate buttons from the surface.
     */
    if (footer || browse) {
        const RectF rect(2, 3, width - 4, height - 6);
        const ARGB  secondary =
            pressed ? (dark ? 0xff303030 : 0xfff5f5f5) : (dark ? 0xff373737 : 0xffffffff);
        const ARGB active = pressed ? (dark ? 0xff46a9d6 : 0xff005296) : accent;
        SolidBrush fill(primary ? active : secondary);
        SolidBrush shadow(0x16000000);
        Round(g, {rect.X, rect.Y + 1, rect.Width, rect.Height}, 6, shadow);
        Round(g, rect, 6, fill, primary ? 0x16000000 : dark ? 0xff494949 : 0xffd4d4d4);
        /*
         * Center the icon and measured label as a single group. Clip only the
         * text when a localized caption is wider than the available space.
         */
        const ARGB color = primary ? (dark ? 0xff101010 : 0xffffffff) : ink;
        Font  font(Localize(L"Microsoft YaHei UI", L"Segoe UI"), 14, FontStyleRegular, UnitPixel);
        RectF bounds;
        g.MeasureString(caption.data(), -1, &font, PointF(0, 0), &bounds);
        const float left = std::max(6.0f, (width - bounds.Width - 21) / 2);
        Symbol(g, item.CtlID, done, color, left, height / 2 - 8);
        Label(g, caption.data(), {left + 21, 0, width - left - 24, height}, 14, color);
    } else {
        SolidBrush box(checked ? accent : dark ? 0xff303030 : 0xffffffff);
        Round(g, {2, 6.5f, 19, 19}, 4, box, checked ? 0 : dark ? 0xffb1b1b1 : 0xff858585);
        if (checked) {
            Pen tick(dark ? 0xff111111 : 0xffffffff, 1.8f);
            tick.SetLineJoin(LineJoinRound);
            tick.SetStartCap(LineCapRound);
            tick.SetEndCap(LineCapRound);
            const PointF points[] = {
                { 6.5f,    16},
                {   10, 19.5f},
                {16.5f, 12.5f}
            };
            g.DrawLines(&tick, points, 3);
        }
        Symbol(g, item.CtlID, done, dark ? 0xffd6d6d6 : 0xff555555, 32, 8);
        Label(g, caption.data(), {53, 0, width - 53, height}, 14, ink);
    }
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        SolidBrush transparent(0x00000000);
        Round(g, {0.5f, 0.5f, width - 1, height - 1}, 7, transparent, ink);
    }
}

}
