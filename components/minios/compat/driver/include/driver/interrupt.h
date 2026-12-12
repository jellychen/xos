/**
 * @file interrupt.h
 * @brief Dedicated non-threaded platform interrupt handlers.
 */

#ifndef MINIOS_COMPAT_DRIVER_INTERRUPT_H
#define MINIOS_COMPAT_DRIVER_INTERRUPT_H

#include "device.h"

typedef enum {
    IRQ_NONE    = 0,
    IRQ_HANDLED = 1
} irqreturn_t;

typedef irqreturn_t (*irq_handler_t)(int, void*);
MINIOS_DRIVER_API int devm_request_irq(
    struct device* dev,
    unsigned       irq,
    irq_handler_t  handler,
    unsigned long  flags,
    const char*    name,
    void*          data);

#endif
