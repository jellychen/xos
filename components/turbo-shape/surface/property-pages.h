/**
 * @file property-pages.h
 * @brief Separates page ownership on the caller before processing independent property ranges.
 */

#ifndef TS_SURFACE_PROPERTY_PAGES_H
#define TS_SURFACE_PROPERTY_PAGES_H

#include "mesh-property.h"
#include "base/parallel/parallel.h"

#include <algorithm>
#include <span>
#include <vector>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Edits disjoint initialized page spans without concurrent COW directory writes.
 * @param property Column owned by the working version.
 * @param slots Physical slot count including deleted entries.
 * @param grain Minimum number of pages per worker.
 * @param edit Receives the first slot and its page. The span expires at callback return.
 * @pre Do not snapshot, resize, remove or access the column through another writable handle.
 */
template <class Element, class T, class Edit>
void EditPropertyPages(
    ElementProperty<Element, T> property,
    size_t                      slots,
    size_t                      grain,
    const Edit&                 edit) {
    /*
     * A single mutable lookup detaches the complete fixed-size page. Finish
     * every lookup before starting workers, including the final partial page.
     */
    const size_t count = (slots + kSegmentCellSize - 1) / kSegmentCellSize;
    if (count == 1) {
        edit(0, std::span<T>(&property(Element(0)), slots));
        return;
    }
    std::vector<T*> data(count);
    for (size_t page = 0; page < count; ++page) {
        data[page] = &property(Element(page * kSegmentCellSize));
    }

    Base::ParallelFor(count, grain, [&](size_t page) {
        const size_t first = page * kSegmentCellSize;
        edit(first, std::span<T>(data[page], std::min(kSegmentCellSize, slots - first)));
    });
}

}

#endif
