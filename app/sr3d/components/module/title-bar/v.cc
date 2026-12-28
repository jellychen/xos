/**
 * @file v.cc
 * @brief Keep project actions on the surface of the selected tab.
 */

#include "v.h"
#include "../base/toolbar-menu.h"
#include "../label/v.h"
#include "../action-layer/v.h"
#include "../icon/v.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "../mode-label/v.h"
#include "../window-buttons/v.h"

namespace XOS::Sr3d::Detail {

/** @brief Keep navigation and export reachable even at the minimum window width. */
Node TitleBar(const State& state, const Dispatch& send, Node tools, float width) {
    const Key surface = Tone("#27272a", "#fcfcfd");
    if (state.rig_ || state.RepairActive()) {
        // The title strip is also the exit for this nested object task.
        return At(0, kTabHeight, width, kMenuBarHeight)
            .Id("context-bar")
            .Background(surface)
            .Children(std::move(tools));
    }
    const bool compact = width < kCompactToolbarWidth;
    auto       project =
        Row(6).Height(30).PaddingHorizontal(5.5f).Children(Icon("file-box", kToolbarIconSize));
    if (!compact) {
        project.Children(Label("@tabProject", kBodySize).Attr("text-vertical-align", "ink-center"));
    }
    project.Children(
        Icon("chevron-down", kToolbarChevronSize),
        ActionLayer("@tabProject", Bind(send, Command::DOCUMENT_MENU)).Id("document"));
    auto output = Button(
                      compact ? "" : "@export",
                      Bind(send, Command::EXPORT),
                      "save",
                      Tone("#404044", "#dfe4eb"))
                      .Id("export")
                      .IconSize(kToolbarIconSize)
                      .PaddingHorizontal(8.5f)
                      .Attr("accessibility-label", Translate("@export"))
                      .Enabled(state.CanExport())
                      .Attr("min-width", compact ? 34 : 80);
    return At(0, kTabHeight, width, kMenuBarHeight)
        .Id("context-bar")
        .Background(surface)
        .Children(Row(10)
                      .Height(kMenuBarHeight)
                      .PaddingHorizontal(12)
                      .Children(
                          Row(6)
                              .Id("mode-selector")
                              .Height(30)
                              .Background(Tone("#19191b", "#edf0f4"))
                              .Radius(7)
                              .PaddingHorizontal(10)
                              .Children(
                                  Icon(ModeIcon(state.mode_), kToolbarIconSize),
                                  Label(state.SurfaceEditing() ? "@cadEdit" : ModeTitle(state.mode_), kBodySize)
                                      .Attr("text-vertical-align", "ink-center"),
                                  Icon("chevron-down", kToolbarChevronSize),
                                  ActionLayer("@modes", Bind(send, Command::MODE_MENU)).Id("mode")),
                          HeaderDivider().Height(12),
                          Row(0)
                              .Grow(1)
                              .Attr("flex-basis", 0)
                              .Id("context-tools")
                              .Children(std::move(tools)),
                          Row(1).Children(
                              Glyph("undo2", "@undo", Bind(send, Command::VIEW_HISTORY, 0))
                                  .Id("history-undo")
                                  .IconSize(kToolbarIconSize)
                                  .Attr("disabled-opacity", .28f)
                                  .Enabled(false),
                              Glyph("redo2", "@redo", Bind(send, Command::VIEW_HISTORY, 1))
                                  .Id("history-redo")
                                  .IconSize(kToolbarIconSize)
                                  .Attr("disabled-opacity", .28f)
                                  .Enabled(false)),
                          HeaderDivider().Height(12),
                          std::move(project),
                          Glyph("printer", "@printer", Bind(send, Command::PRINTER))
                              .IconSize(kToolbarIconSize)
                              .Id("printer"),
                          std::move(output)));
}

}
