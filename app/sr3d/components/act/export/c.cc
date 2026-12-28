/**
 * @file c.cc
 * @brief Dispatch actions from the export window.
 */

#include "c.h"
#include "v.h"
#include "../host/output-name.h"
#include <array>

namespace XOS::Sr3d::Detail {
ExportController::ExportController(Project project, std::string title) {
    std::string selectedName;
    for (const auto& p : project) {
        if (p.hidden_) {
            continue;
        }
        ++model_.visible_count_;
        if (p.selected_) {
            ++model_.selected_count_;
            if (!p.name_.empty()) {
                selectedName = p.name_;
            }
        }
    }
    model_.scene_name_     = OutputStem(std::move(title));
    model_.selection_name_ = model_.selected_count_ == 1 && !selectedName.empty()
                                 ? OutputStem(std::move(selectedName))
                                 : model_.scene_name_;
    model_.SelectScope(true);
    model_.project_ = std::make_shared<const Project>(std::move(project));
}

/**
 * @brief Build the current window declaration.
 * @param send Controller event sink.
 * @return The detached form.
 */
Node ExportController::Describe(const Dispatch& send) const {
    return BuildExportView(model_, send);
}

/**
 * @brief Apply an action from this form.
 * @param command Button intent.
 * @param value Choice index.
 */
void ExportController::Handle(Command command, int value) {
    /*
     * Read the current input before replacing the window or opening a native picker.
     */
    model_.ReadName(Read("filename"));
    if (model_.status_ == "@savingFile") {
        return;
    }
    if (command == Command::EXPORT_SCOPE) {
        if (value != 0 && !model_.selected_count_) {
            return;
        }
        model_.SelectScope(value != 0);
        model_.status_   = "@worldMM";
        Refresh();
        return;
    }
    if (command == Command::EXPORT_POSITION) {
        model_.position_ = value ? ExportPosition::BED_CENTER : ExportPosition::WORLD;
        model_.status_   = "@worldMM";
        Refresh();
        return;
    }
    if (command == Command::FORMAT && value >= 0 && value < 3) {
        model_.format_ = value;
        model_.status_ = "@worldMM";
        Refresh();
        return;
    }
    if (command != Command::CONFIRM || !model_.CanSave()) {
        return;
    }
    SaveOutput(
        model_.name_,
        std::array{"3mf", "stl", "obj"}.at(model_.format_),
        model_.status_,
        [project = model_.project_, selected = model_.selected_, position = model_.position_](
            const auto& path) { return ExportMesh(*project, selected, path, position); });
}

}
