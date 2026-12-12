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
    static constexpr unsigned kSpan  = 8192;
    static constexpr unsigned kSlots = 4096 / sizeof(Descriptor);
    static constexpr unsigned kCount = kDescriptorCount / kSpan;

    /**
     * @brief Bitmap words, page pointers, and number of attached descriptors.
     */
    uint64_t    occupied_[kSpan / 64];
    Descriptor* pages_[kSpan / kSlots];
    unsigned    used_;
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
    unsigned          used_;
};

}  // namespace XOS::MiniOS::Detail
#endif
