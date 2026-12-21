/**
 * @file board-reg.c
 * @brief Read-only board monitor using the compatibility platform driver API.
 */

#include <driver/io.h>
#include <driver/module.h>
#include <driver/platform_device.h>
#include <driver/slab.h>

/**
 * @brief A single published register handle valid for the binding lifetime.
 */
static void __iomem** active;

/**
 * @brief Withdraws the handle before managed memory is reclaimed.
 */
static void unpublish(void* handle) {
    if (active == handle) {
        active = NULL;
    }
}

/**
 * @brief Claims one read-only board window.
 */
static int board_probe(struct platform_device* pdev) {
    void __iomem** handle = devm_kzalloc(&pdev->dev, sizeof(*handle), GFP_KERNEL);
    if (!handle) {
        return -ENOMEM;
    }
    if (active) {
        return -EBUSY;
    }
    *handle = devm_platform_ioremap_resource(pdev, 0);
    if (IS_ERR(*handle)) {
        return PTR_ERR(*handle);
    }
    platform_set_drvdata(pdev, handle);
    active = handle;
    return devm_add_action_or_reset(&pdev->dev, unpublish, handle);
}

/**
 * @brief Returns PL031 elapsed seconds or the Malta switch value while attached.
 */
int MiniOSReadBoard(u32* value) {
    if (!active) {
        return -ENODEV;
    }
    *value = readl(*active);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    /*
     * Malta FPGA registers are native-endian.
     */
    *value = __builtin_bswap32(*value);
#endif
    return 0;
}

static const struct of_device_id board_ids[] = {
    {.compatible = "arm,pl031"},
#if defined(__riscv)
    {.compatible = "google,goldfish-rtc"},
#endif
    {.compatible = "mti,malta-switch"},
    {}};
MODULE_DEVICE_TABLE(of, board_ids);

static struct platform_driver board_driver = {
    .probe  = board_probe,
    .driver = {.name = "board-reg", .of_match_table = board_ids},
};
module_platform_driver(board_driver);
MODULE_LICENSE("GPL");
