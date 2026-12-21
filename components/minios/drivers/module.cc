/**
 * @file module.cc
 * @brief Registers a separately linked driver from the trusted system volume.
 */

#include "drivers/module.h"

#include "arch/arm64/driver-page.h"
#include "compat/driver/bindings.h"
#include "drivers/services.h"
#include "fs/rom.h"
#include "kernel/text.h"

namespace XOS::MiniOS {

namespace {

constexpr DriverServices  kServices{};
constinit DriverEntry     g_entry = nullptr;
constinit platform_driver g_module{};
constinit bool            g_changing = false;

/**
 * @brief Transfers control only after the code slot becomes read-only.
 */
int Probe(platform_device* board) noexcept {
    return g_entry(*board, kServices);
}

/**
 * @brief Checks the ABI, machine, full size, entry alignment and bounded public name.
 */
bool ValidModule(const Detail::RomFile& file) noexcept {
    if (file.executable_ || file.Size() < 68 || file.Size() > 4096 || file.Size() % 4) {
        return false;
    }
    u32 fields[4];
    __builtin_memcpy(fields, file.bytes_, sizeof(fields));
    if (fields[0] != 0x5652444d || fields[1] != 1 || fields[2] != 0xb7 ||
        fields[3] != file.Size()) {
        return false;
    }
    for (unsigned i = 16; i < 48; ++i) {
        const auto byte = file.bytes_[i];
        if (!byte) {
            return i > 16;
        }
        if (!(byte >= 'a' && byte <= 'z') && !(byte >= 'A' && byte <= 'Z') &&
            !(byte >= '0' && byte <= '9') && byte != '-' && byte != '_') {
            return false;
        }
    }

    return false;
}

/**
 * @brief Removes all references to code and metadata before returning the slot.
 */
void Discard() noexcept {
    g_entry  = nullptr;
    g_module = {};
    Detail::RetireDriverPage();
}

}  // namespace

int LoadDriver(const char* file) noexcept {
    if (g_changing || g_entry) {
        return -EBUSY;
    }
    if (!file) {
        return -EINVAL;
    }
    size_t length = 0;
    while (length < 32 && file[length]) {
        ++length;
    }
    if (length <= 4 || length >= 32 || !Detail::MatchesText(file + length - 4, ".drv")) {
        return -EINVAL;
    }
    const int   index = Detail::FindRomFile(file);
    const auto* image = index < 0 ? nullptr : Detail::GetRomFile(index);
    if (!image) {
        return -ENODEV;
    }
    if (!ValidModule(*image)) {
        return -EINVAL;
    }
    const auto* page = Detail::PublishDriverPage(image->bytes_, image->Size());
    if (!page) {
        return -EBUSY;
    }

    g_changing           = true;
    g_entry              = reinterpret_cast<DriverEntry>(reinterpret_cast<uintptr_t>(page + 64));
    g_module.probe       = Probe;
    g_module.driver.name = reinterpret_cast<const char*>(page + 16);
    const int status     = platform_driver_register(&g_module);
    if (status) {
        Discard();
    }
    g_changing = false;
    return status;
}

int UnloadDriver(const char* name) noexcept {
    if (g_changing) {
        return -EBUSY;
    }
    if (!g_entry || !name || !Detail::MatchesText(name, g_module.driver.name)) {
        return -ENODEV;
    }
    g_changing = true;
    platform_driver_unregister(&g_module);
    const bool busy = Detail::FindCompatDriver(g_module.driver.name) == &g_module;
    if (!busy) {
        Discard();
    }
    g_changing = false;
    return busy ? -EBUSY : 0;
}

const char* LoadedDriver() noexcept {
    return g_module.driver.name;
}

}  // namespace XOS::MiniOS
