/**
 * @file
 * @brief Validates deposited automatic supports against editable contact records before export.
 */

#ifndef PRINTER_SLICER_FORMATS_SUPPORT_CONTACT_CHECK_H
#define PRINTER_SLICER_FORMATS_SUPPORT_CONTACT_CHECK_H

#include "../geometry/ring-index.h"

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Matches each contact to model material and an extruded support at its planned height.
 * @param layers Ordered print layers.
 * @param roof Receiving model layer.
 * @param firstEmpty Index of the first omitted internal layer, or layers.size() for no gap.
 * @param rings Optional prebuilt contour index for the roof.
 * @return True if all recorded contacts are present and any internal gap is fully explained.
 */
[[nodiscard]] bool CheckSupportContacts(
    std::span<const Layer> layers,
    std::size_t            roof,
    std::size_t            firstEmpty,
    const RingIndex*       rings);

}

#endif
