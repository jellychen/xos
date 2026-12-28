/**
 * @file v.cc
 * @brief Fixed chrome and a virtual family list below an editable specimen.
 */
#include "v.h"
#include "row.h"
#include "../../module/button/v.h"
#include "../../module/layout/v.h"
#include "../../module/label/v.h"
#include "../../module/icon/v.h"

namespace XOS::Sr3d::Detail {
namespace {

/** @brief Keep the title draggable without putting a drag target over the close button. */
Node ClientTitle(const Dispatch& send, UI::BackendKind backend) {
    const bool mac = backend == UI::BackendKind::APPKIT;
    const bool win = backend == UI::BackendKind::WINDOWS;
    auto       caption =
        Row(7)
            .WindowDrag()
            .Grow(1)
            .Height("100%")
            .Attr("justify-content", win ? "start" : "center")
            .Attr(
                "padding-left",
                win   ? kPanelInset
                : mac ? 0
                      : 38)
            .Children(
                Icon("type", 16), Label("@fontPicker", kHeadingSize).Attr("font-weight", "600"));
    return Row()
        .Id("font-title")
        .Height(kFontTitleHeight)
        .Children(
            std::move(caption), Build::If(!mac, [&] {
                auto close =
                    Glyph("close", "@close", Bind(send, Command::CANCEL)).Id("close").IconSize(13);
                if (win) {
                    close.Width(46)
                        .Height("100%")
                        .Radius(0)
                        .Attr("hover-background", "#c42b1c")
                        .Attr("pressed-background", "#a52317");
                } else {
                    close.Width(28)
                        .Height(28)
                        .Radius(14)
                        .Attr("margin-right", 10)
                        .Attr("button-color", kField);
                }
                return close;
            }));
}

Node Families(const Dispatch& send) {
    auto search = Row(4)
                      .Height(30)
                      .Radius(6)
                      .Background(Tone("#19191b", "#eef0f3"))
                      .PaddingHorizontal(7)
                      .Attr("border-width", 1)
                      .Attr("border-color", Tone("#505156", "#c2c9d2"))
                      .Children(
                          Icon("search", 15),
                          Build::Input(Translate("@fontSearch"))
                              .Id("font-search")
                              .Grow(1)
                              .Attr("flex-basis", 0)
                              .Height(26)
                              .FontSize(kHeadingSize)
                              .Color(kText)
                              .Attr("accessibility-label", Translate("@fontSearch"))
                              .Attr("placeholder-color", kMuted)
                              .Attr("max-length", 128)
                              .Attr("border-width", 0)
                              .Attr("outline-width", 0)
                              .Background("transparent")
                              .Attr("accent-color", kBlue)
                              .Attr("caret-color", kAccent)
                              .Attr("focus-background", kPanel)
                              .Radius(5),
                          Glyph("close", "@close", Bind(send, Command::FONT_CLEAR))
                              .Id("font-clear")
                              .Width(20)
                              .Height(20)
                              .IconSize(12)
                              .Radius(5));
    return Build::Column()
        .Grow(1)
        .Attr("flex-basis", 0)
        .Background(kPanel)
        .Radius(kPanelRadius)
        .Attr("padding-top", 9)
        .Attr("padding-bottom", 4)
        .Children(
            Build::Column().PaddingHorizontal(10).Children(std::move(search)),
            Row(6).Height(25).PaddingHorizontal(17).Children(
                Label("@fontFamilies", kCaptionSize, kMuted),
                Label("", kCaptionSize, kMuted).Id("font-count"),
                Space(),
                Label("@fontStyles", kCaptionSize, kMuted)),
            Build::Column()
                .Grow(1)
                .Attr("flex-basis", 0)
                .Attr("padding-left", 8)
                .Children(
                    Build::View("ListView")
                        .Id("font-list")
                        .Grow(1)
                        .Attr("flex-basis", 0)
                        .Attr("row-height", FontRow::kHeight)
                        .Attr("focusable", true)
                        .Attr("smooth-scrolling", true)
                        .Attr("scrollbar-gutter", "stable")
                        .Attr("accessibility-label", Translate("@fontFamilies"))
                        .Attr("scrollbar-track-color", "transparent")
                        .Attr("scrollbar-thumb-color", Tone("#686971", "#6b737e"))
                        .Attr("scrollbar-thumb-hover-color", Tone("#9698a0", "#6b737e")),
                    Label("@fontWait", kBodySize, kMuted, "center").Id("font-empty").Grow(1)));
}

Node Preview() {
    return Build::Column()
        .Id("font-preview")
        .Height(kSampleHeight)
        .Background(kPanel)
        .Radius(kPanelRadius)
        .Attr("justify-content", "center")
        .Children(
            Build::Input("")
                .Id("font-sample")
                .Width("100%")
                .Height("100%")
                .Attr("accessibility-label", Translate("@fontSample"))
                .Attr("max-length", 128)
                .Attr("border-width", 0)
                .Attr("outline-width", 0)
                .Attr("hover-background", Tone("#28282b", "#eef0f3"))
                .Attr("focus-background", kChrome)
                .Attr("accent-color", kBlue)
                .Attr("caret-color", kAccent)
                .Radius(kPanelRadius)
                .Color(kText)
                .Background("transparent"),
            Label("@fontFailed", kBodySize, kMuted, "center").Id("font-failed"));
}

Node Styles() {
    return Build::View("ComboBox")
        .Id("font-style")
        .Grow(1)
        .Attr("flex-basis", 0)
        .Attr("min-width", 0)
        .Height(29)
        .FontSize(kBodySize)
        .Attr("accessibility-label", Translate("@fontStyle"))
        .Radius(6)
        .Color(kText)
        .Attr("button-color", kField)
        .Attr("raised", false)
        .Attr("hover-background", Tone("#414247", "#dde2e9"))
        .Attr("indicator-color", kMuted)
        .Attr("popup-background", kPanel)
        .Attr("popup-text-color", kText)
        .Attr("popup-highlight", kSelected)
        .Attr("popup-hover-color", kField)
        .Attr("popup-border-color", Tone("#505156", "#c2c9d2"))
        .Attr("popup-check-color", kText)
        .Attr("popup-width", 196)
        .Attr("popup-max-height", 224)
        .Attr("popup-row-height", 30);
}

Node Action(Key title, Key icon, Key id, Command command, const Dispatch& send) {
    return Button(title, Bind(send, command), icon, command == Command::CONFIRM ? kBlue : kField)
        .Id(id)
        .Height(29)
        .IconSize(14)
        .IconGap(4)
        .PaddingHorizontal(7)
        .Attr("min-width", 62)
        .Radius(6)
        .FontSize(kHeadingSize);
}

}

Node BuildFontView(const Dispatch& send, UI::BackendKind backend) {
    return Build::Column()
        .Width("100%")
        .Height("100%")
        .Background(kChrome)
        // Reserve the rim so opaque child panels cannot paint over the inset highlights.
        .Padding(kFrameInset)
        .Attr(
            "box-shadow",
            "inset 0 1px 0 #24ffffff, inset 0 -1px 0 #68000000, "
            "inset 1px 0 0 #17ffffff, inset -1px 0 0 #12ffffff")
        .Attr("clip-to-outline", true)
        .Children(
            ClientTitle(send, backend),
            Build::Column()
                .Grow(1)
                .Gap(kPanelGap)
                .PaddingHorizontal(kPanelGap)
                .Attr("flex-basis", 0)
                .Children(Preview(), Families(send)),
            Row(6)
                .Height(kFontFooterHeight)
                .PaddingHorizontal(10)
                .Children(
                    Build::Row().Grow(1).Attr("flex-basis", 0).Children(Styles()),
                    Action("@cancel", "action-cancel", "font-cancel", Command::CANCEL, send),
                    Action("@fontConfirm", "check", "font-confirm", Command::CONFIRM, send)));
}

}
