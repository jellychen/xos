/**
 * @file descriptor-region.h
 * @brief Sparse directory of high descriptor numbers.
 */

#ifndef MINIOS_PROCESS_DESCRIPTOR_REGION_H
#define MINIOS_PROCESS_DESCRIPTOR_REGION_H

#include "process/descriptor.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief One occupied region indexes 8192 numbers, with frame allocation per leaf.
 * @details The first 1024 descriptors are owned directly by DescriptorTable.
 */
struct DescriptorRegion {
    /**
     * @brief Number of descriptor indices covered by one region.
     */
    static constexpr unsigned kSpan = 8192;

    /**
     * @brief Descriptor slots per backing page.
     */
    static constexpr unsigned kSlots = 4096 / sizeof(Descriptor);

    /**
     * @brief Directory entries required to cover the descriptor limit.
     */
    static constexpr unsigned kCount = kDescriptorCount / kSpan;

    /**
     * @brief Bitmap words, page pointers, and number of attached descriptors.
     */
    uint64_t occupied_[kSpan / 64];

    /**
     * @brief Lazily allocated slot pages in descriptor order.
     */
    Descriptor* pages_[kSpan / kSlots];

    /**
     * @brief Number of backing pages still allocated.
     */
    unsigned used_;
};

/**
 * @brief A process acquires this root only at the first high descriptor installation.
 */
class DescriptorDirectory {
public:

    /**
     * @brief Null for untouched regions. The last region removal releases the root.
     */
    DescriptorRegion* regions_[DescriptorRegion::kCount];

    /**
     * @brief Number of regions still present in the directory.
     */
    unsigned used_;
};

}  // namespace XOS::MiniOS::Detail

#endif
