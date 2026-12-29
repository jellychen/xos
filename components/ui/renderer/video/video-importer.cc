/**
 * @file video-importer.cc
 * @brief Looks up native video importers by the exact context owning the destination.
 */

#if defined(XOS_UI_HAS_VIDEO)
#include "video-importer.h"

namespace XOS::UI::Detail {
namespace {
thread_local VideoImporter* importers = nullptr;
}

/**
 * @brief Register without allocating or retaining the native renderer.
 * @param context Context for the current operation.
 */
VideoImporter::VideoImporter(GrDirectContext& context) noexcept
    : context_(context), next_(importers) {
    importers = this;
}

/**
 * @brief Windows and their contexts may close in any order.
 */
VideoImporter::~VideoImporter() {
    auto** link = &importers;
    while (*link && *link != this) {
        link = &(*link)->next_;
    }
    if (*link) {
        *link = next_;
    }
}

/**
 * @brief Find an importer only on the calling device's owner thread.
 * @param context Context for the current operation.
 * @return Matching implementation, or null if unavailable.
 */
VideoImporter* VideoImporter::Find(GrDirectContext* context) noexcept {
    for (auto* entry = importers; entry; entry = entry->next_) {
        if (&entry->context_ == context && entry->Available()) {
            return entry;
        }
    }
    return nullptr;
}
}  // namespace XOS::UI::Detail
#endif
