/**
 * @file io.h
 * @brief Ordered register access for identity-mapped devices.
 */

#ifndef MINIOS_COMPAT_DRIVER_IO_H
#define MINIOS_COMPAT_DRIVER_IO_H

#include "device.h"
#include "ioport.h"

MINIOS_DRIVER_API void __iomem* devm_ioremap_resource(struct device* dev, struct resource* res);
MINIOS_DRIVER_API u32           readl(const volatile void __iomem* address);
MINIOS_DRIVER_API void          writel(u32 value, volatile void __iomem* address);
MINIOS_DRIVER_API u8            readb(const volatile void __iomem* address);
MINIOS_DRIVER_API void          writeb(u8 value, volatile void __iomem* address);
MINIOS_DRIVER_API u16           readw(const volatile void __iomem* address);
MINIOS_DRIVER_API void          writew(u16 value, volatile void __iomem* address);

#define ioread8 readb
#define ioread16 readw
#define ioread32 readl
#define iowrite8 writeb
#define iowrite16 writew
#define iowrite32 writel

#if defined(__i386__) || defined(__x86_64__)
MINIOS_DRIVER_API u8   inb(unsigned short port);
MINIOS_DRIVER_API void outb(u8 value, unsigned short port);
#endif

#endif
