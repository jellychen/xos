/**
 * @file memory-view.h
 * @brief Reverse mapping of one named page, including reservations past the current end.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_MEMORY_VIEW_H
#define MINIOS_PROCESS_FOREGROUND_MEMORY_VIEW_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

struct ForegroundImage;

/**
 * @brief Keeps the object and offset alive across truncation, fork and descriptor close.
 */
struct ForegroundMemoryView {
    /**
     * @brief Next mapping of this object in any address space.
     */
    ForegroundMemoryView* next_;

    /**
     * @brief Incoming list link for constant-time removal on partial unmap.
     */
    ForegroundMemoryView** link_;

    /**
     * @brief Retained backend object, independent of its current name.
     */
    const void* object_;

    /**
     * @brief Stable owner of the reserved virtual page.
     */
    ForegroundImage* image_;

    /**
     * @brief Aligned byte offset into the named object.
     */
    size_t offset_;

    /**
     * @brief Private frame staged during growth until every alias can be published.
     */
    uintptr_t pending_;

    /**
     * @brief User window index, retained even for an inaccessible page.
     */
    unsigned index_;

    /**
     * @brief True to alias the object, false to maintain a private copy.
     */
    bool shared_;
};

}  // namespace XOS::MiniOS::Detail

#endif
