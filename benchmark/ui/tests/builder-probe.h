/**
 * @file builder-probe.h
 * @brief Test component for public XML extension points.
 */

#ifndef NXR_UI_TESTS_BUILDER_PROBE_H
#define NXR_UI_TESTS_BUILDER_PROBE_H

#include "ui/view/base/element-group.h"

namespace XOS::UI::Detail {

/**
 * @brief Exercises an application component that configures an existing child and loads a path.
 */
class BuilderProbe final : public ElementGroup {
public:

    /**
     * @brief Receive a deferred child selection or a resolved local file name.
     * @param name Declarative property.
     * @param value Resolved value supplied by the public layout builder.
     * @return True when the property was accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override {
        if (name == "selected-child") {
            if (!FindViewById(value)) {
                return false;
            }
            selected_ = value;
            return true;
        }
        if (name == "confirm-child") {
            if (selected_ != value) {
                return false;
            }
            static_cast<void>(EmitEvent("ready", selected_));
            return true;
        }
        if (name == "probe-file" || name == "src") {
            file_ = value;
            return true;
        }
        return ElementGroup::SetAttribute(name, value);
    }

    /**
     * @brief Read the resolved file property.
     * @return Borrowed path for the test assertion.
     */
    [[nodiscard]] std::string_view GetFile() const noexcept {
        return file_;
    }

private:

    /**
     * @brief ID of the selected direct or nested child.
     */
    std::string selected_;

    /**
     * @brief Path after resolution relative to the layout's directory.
     */
    std::string file_;
};

}

#endif
