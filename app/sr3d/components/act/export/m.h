/**
 * @file m.h
 * @brief Store local state for the export window.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_EXPORT_M_H
#define APP_SR3D_COMPONENTS_ACT_EXPORT_M_H

#include <string>
#include <utility>
#include "app/sr3d/model/project-part.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief An independent snapshot retained only while this window is open.
 */
struct ExportModel {
    /**
     * @brief Base name in the editable field.
     */
    std::string name_ = "Sr3D";
    std::string scene_name_;
    std::string selection_name_;
    bool        named_ = false;
    std::shared_ptr<const Project> project_;
    bool                           selected_       = false;
    size_t                         visible_count_  = 0;
    size_t                         selected_count_ = 0;
    /** @brief World coordinates by default for round-tripping assemblies. */
    ExportPosition position_ = ExportPosition::WORLD;

    /** @brief Retain a user-supplied stem through later format and scope changes. */
    void ReadName(std::string input) {
        if (name_ != input) {
            named_ = true;
            name_  = std::move(input);
        }
    }

    /** @brief Only untouched names follow the export target. */
    void SelectScope(bool selection) {
        selected_ = selection && selected_count_ != 0;
        if (!named_) {
            name_ = selected_ ? selection_name_ : scene_name_;
        }
    }

    /** @brief Do not write an empty scope or dispatch overlapping file operations. */
    [[nodiscard]] bool CanSave() const noexcept {
        return status_ != "@savingFile" && (selected_ ? selected_count_ : visible_count_) != 0;
    }

    /**
     * @brief Localized export result.
     */
    std::string status_ = "@worldMM";
    /**
     * @brief Selected model format index.
     */
    int format_ = 0;
};

}

#endif
