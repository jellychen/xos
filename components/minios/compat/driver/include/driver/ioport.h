/**
 * @file ioport.h
 * @brief Exclusive platform resources with inclusive endpoints.
 */

#ifndef MINIOS_COMPAT_DRIVER_IOPORT_H
#define MINIOS_COMPAT_DRIVER_IOPORT_H

#include "types.h"

#define IORESOURCE_IO 0x100
#define IORESOURCE_MEM 0x200
#define IORESOURCE_IRQ 0x400
#define IORESOURCE_TYPE_BITS 0x1f00
#define DEFINE_RES_MEM(base, size) \
    {.start = (base), .end = (base) + (size) - 1, .name = NULL, .flags = IORESOURCE_MEM}
#define DEFINE_RES_IO(base, size) \
    {.start = (base), .end = (base) + (size) - 1, .name = NULL, .flags = IORESOURCE_IO}
#define DEFINE_RES_IRQ(number) \
    {.start = (number), .end = (number), .name = NULL, .flags = IORESOURCE_IRQ}
#define DEFINE_RES_MEM_NAMED(base, size, label) \
    {.start = (base), .end = (base) + (size) - 1, .name = (label), .flags = IORESOURCE_MEM}
#define DEFINE_RES_IRQ_NAMED(number, label) \
    {.start = (number), .end = (number), .name = (label), .flags = IORESOURCE_IRQ}
#define resource_type(res) ((res)->flags & IORESOURCE_TYPE_BITS)
#define resource_size(res) ((res)->end - (res)->start + 1)

/**
 * @brief Borrowed board range or interrupt line in compatibility source layout.
 */
struct resource {
    /**
     * @brief First address claimed by this bus resource, inclusive.
     */
    resource_size_t start;

    /**
     * @brief Inclusive last address in the resource range.
     */
    resource_size_t end;

    /**
     * @brief Optional board label.
     */
    const char* name;

    /**
     * @brief Resource type and attribute bits.
     */
    unsigned long flags;
};

#endif
