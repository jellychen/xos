/**
 * @file pci-uart.c
 * @brief Polled 16550 for the PCI serial window supplied by the PC board.
 */

#include <driver/io.h>
#include <driver/module.h>
#include <driver/platform_device.h>
#include <driver/slab.h>

static u16* active;

/**
 * @brief Initializes the auxiliary port, leaving its interrupt source masked.
 */
static int uart_probe(struct platform_device* pdev) {
    struct resource* io = platform_get_resource(pdev, IORESOURCE_IO, 0);
    if (!io || resource_size(io) != 8 || active) {
        return -ENODEV;
    }
    u16* port = devm_kzalloc(&pdev->dev, sizeof(*port), GFP_KERNEL);
    if (!port) {
        return -ENOMEM;
    }
    *port = io->start;
    outb(0x80, *port + 3);
    outb(1, *port);
    outb(0, *port + 1);
    outb(3, *port + 3);
    outb(0, *port + 1);
    outb(1, *port + 2);
    platform_set_drvdata(pdev, port);
    active = port;
    return 0;
}

/**
 * @brief Stops new transfers before returning the board window.
 */
static int uart_remove(struct platform_device* pdev) {
    if (platform_get_drvdata(pdev) == active) {
        active = NULL;
    }
    return 0;
}

/**
 * @brief Sends one string, bounding each transmitter-ready wait.
 */
int MiniOSAuxWrite(const char* text) {
    if (!active) {
        return -ENODEV;
    }
    while (*text) {
        unsigned limit = 100000;
        while (!(inb(*active + 5) & 0x20)) {
            if (!--limit) {
                return -EIO;
            }
        }
        outb(*text++, *active);
    }
    return 0;
}

/**
 * @brief Returns one incoming byte or a negative result when unavailable.
 */
int MiniOSAuxRead(void) {
    return active && (inb(*active + 5) & 1) ? inb(*active) : -ENXIO;
}

static struct platform_driver uart_driver = {
    .probe  = uart_probe,
    .remove = uart_remove,
    .driver = {.name = "pci-uart"},
};
module_platform_driver(uart_driver);
MODULE_LICENSE("GPL");
