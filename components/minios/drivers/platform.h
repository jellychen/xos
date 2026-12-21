/**
 * @file platform.h
 * @brief Typed C++20 platform drivers with per-binding lifetime and optional callbacks.
 */

#ifndef MINIOS_DRIVERS_PLATFORM_H
#define MINIOS_DRIVERS_PLATFORM_H

#include "drivers/services.h"
#include "kernel/placement.h"

namespace XOS::MiniOS {

/**
 * @brief A copyable view valid only while probing or bound to this device.
 */
class DriverDevice {
public:

    /**
     * @brief Borrows the board identity and service table.
     */
    constexpr DriverDevice(platform_device& board, const DriverServices& services) noexcept
        : board_(&board), services_(&services) {
    }

    /**
     * @brief Returns the board instance number.
     */
    [[nodiscard]] int Id() const noexcept {
        return board_->id;
    }

    /**
     * @brief Obtains a 32-bit register bank after validating alignment and minimum size.
     * @param bytes Required byte count.
     * @return Mapped register pointer or null.
     */
    [[nodiscard]] volatile u32* Map(size_t bytes) const noexcept {
        resource* range = nullptr;
        auto*     base  = services_->map_(board_, 0, &range);
        if (IS_ERR_OR_NULL(base) || !range || (range->start & 3) || !bytes || (bytes & 3) ||
            bytes > resource_size(range)) {
            return nullptr;
        }
        return static_cast<volatile u32*>(base);
    }

    /**
     * @brief Reads a register from a successfully mapped window.
     */
    [[nodiscard]] u32 Read(const volatile u32* address) const noexcept {
        return services_->read_(address);
    }

    /**
     * @brief Writes a register from a successfully mapped window.
     */
    void Write(volatile u32* address, u32 value) const noexcept {
        services_->write_(value, address);
    }

    /**
     * @brief Allocates coherent DMA during probe. A null result leaves no allocation.
     */
    [[nodiscard]] void* Dma(size_t bytes, dma_addr_t& bus) const noexcept {
        return services_->dma_(&board_->dev, bytes, &bus, GFP_KERNEL);
    }

private:

    /**
     * @brief Borrowed platform instance, retained through destruction.
     */
    platform_device* board_;

    /**
     * @brief Trusted kernel callbacks shared by all instances.
     */
    const DriverServices* services_;
};

/**
 * @brief Constructs one state object per probe. Cleanup includes rejected and deferred probes.
 * @param board Board description supplied by the bus.
 * @param services Stable kernel dispatch table.
 * @return Zero after all callbacks have been installed, otherwise negative errno.
 */
template <typename State>
int StartDriver(platform_device& board, const DriverServices& services) noexcept {
    static_assert(alignof(State) <= 16 && sizeof(State) <= 512);
    static_assert(noexcept(State{
        DriverDevice{board, services}
    }));
    void* memory = services.allocate_(&board.dev, sizeof(State), GFP_KERNEL);
    if (!memory) {
        return -ENOMEM;
    }

    auto* state = new (memory) State{
        DriverDevice{board, services}
    };
    platform_set_drvdata(&board, state);
    int status = services.cleanup_(
        &board.dev, [](void* data) { static_cast<State*>(data)->~State(); }, state);
    if (status) {
        return status;
    }

    status = state->Probe();
    if (status) {
        return status;
    }
    if constexpr (requires(u32& reply) { state->Command(u32{}, u32{}, reply); }) {
        status = services.channel_(&board, [](void* data, u32 op, u32 value, u32* reply) {
            return static_cast<State*>(data)->Command(op, value, *reply);
        });
        if (status) {
            return status;
        }
    }
    if constexpr (requires { state->Interrupt(); }) {
        const int irq = services.irq_(&board, 0);
        if (irq < 0) {
            return irq;
        }
        return services.request_(
            &board.dev,
            irq,
            [](int, void* data) {
                static_cast<State*>(data)->Interrupt();
                return IRQ_HANDLED;
            },
            0,
            board.name,
            state);
    }

    return 0;
}

}  // namespace XOS::MiniOS

#if defined(MINIOS_LOADABLE_DRIVER)
#define MINIOS_DRIVER(type, label)                                                              \
    extern "C" __attribute__((used, section(".driver.entry"))) int MiniOSStartDriver(           \
        platform_device& board, const XOS::MiniOS::DriverServices& services) noexcept {         \
        return XOS::MiniOS::StartDriver<type>(board, services);                                 \
    }                                                                                           \
    extern "C" __attribute__((used, section(".driver.name"))) const char MiniOSDriverName[32] = \
        label
#else
#define MINIOS_DRIVER(type, label)                                    \
    static constinit platform_driver g_##type{                        \
        [](platform_device* board) {                                  \
            static constexpr XOS::MiniOS::DriverServices kServices{}; \
            return XOS::MiniOS::StartDriver<type>(*board, kServices); \
                                    },                                                            \
        nullptr,                                                      \
        nullptr,                                                      \
        {label, nullptr, nullptr} \
    };                                   \
    module_platform_driver(g_##type)
#endif

#endif
