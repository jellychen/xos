/**
 * @file tabs.h
 * @brief Typed tab requests use stable document IDs across reorder and transfer.
 */
#ifndef APP_SR3D_EVENT_TABS_H
#define APP_SR3D_EVENT_TABS_H

#include "command.h"
#include "viewport-preview.h"
#include "include/core/SkPoint.h"
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Sr3d::Detail {
using TabId = std::uint64_t;

struct TabCaption {
    TabId            id_{};
    std::string      name_;
    bool             dirty_{};
    int              number_{};
    std::string_view mode_, icon_;
    std::size_t      triangles_{};
    ViewportPreview  preview_;
    bool             operator==(const TabCaption&) const = default;
};

struct TabList {
    std::vector<TabCaption> items_;
    TabId                   active_{};

    /**
     * @brief Highlight the tab strip action while the selected document shows its assistant.
     */
    bool assistant_{};
    bool                    operator==(const TabList&) const = default;
};

struct TabIntent {
    enum class Kind {
        NEW,
        SELECT,
        CLOSE,
        RENAME,
        LIST,
        DROP,
        DETACH,
        CANCEL,
        DISCARD,
        SAVE,
        TRANSFER,

        /**
         * @brief Toggle the assistant belonging to the addressed document.
         */
        ASSISTANT
    };
    Kind        kind_;
    TabId       id_{};
    SkPoint     point_{};
    std::string name_;
    SkPoint     grip_{};
};

struct TabDrag {
    TabId   id_;
    SkPoint point_;
    SkPoint grip_{};
};

struct DocumentChanged {};

struct CloseSavedTab {
    bool window_{};
};

struct LocaleChanged {};

struct OpenInTab {
    Command               command_;
    std::filesystem::path path_;
};
}
#endif
