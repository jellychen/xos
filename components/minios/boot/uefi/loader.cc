/**
 * @file loader.cc
 * @brief Loads MiniOS and the read-only system volume via UEFI boot services.
 */

#include "boot/uefi/system-table.h"

#include "boot/uefi/configuration-entry.h"
#include "boot/uefi/file-system-protocol.h"
#include "boot/uefi/loaded-image.h"
#include "boot/uefi/payload-header.h"
#include "boot/uefi/text-output.h"
#include "fs/checksum.h"

using XOS::MiniOS::Efi::Handle;
using XOS::MiniOS::Efi::Status;
using XOS::MiniOS::Efi::SystemTable;

/**
 * @brief Leaves firmware execution mode and branches to the loaded kernel.
 * @param entry Identity-mapped address of the first kernel instruction.
 * @param tree Physical address of the private copy of the firmware device tree.
 * @param treeBytes Exact readable size of the copied device tree.
 */
extern "C" [[noreturn]] void
MiniOSEfiEnter(uintptr_t entry, uintptr_t tree, size_t treeBytes) noexcept;

namespace {

using namespace XOS::MiniOS::Efi;

/*
 * Fixed physical layout agreed on by the boot loader, linker and read-only mount.
 */
constexpr uintptr_t kKernel      = MINIOS_LINK_BASE;
constexpr uintptr_t kSystem      = MINIOS_SYSTEM_BASE;
constexpr size_t    kKernelBytes = kSystem - kKernel;
constexpr size_t    kSystemBytes = MINIOS_SYSTEM_CAPACITY;
constexpr size_t    kBootPages   = (kKernelBytes + kSystemBytes) / kPageBytes;
constexpr size_t    kMaximumTree = 1024 * 1024;
constexpr uintptr_t kRamLimit    = 0x7fffffff;
constexpr uint64_t  kOpenRead    = 1;

static_assert(kKernelBytes != 0 && kKernelBytes % kPageBytes == 0);
static_assert(kSystemBytes != 0 && kSystemBytes % kPageBytes == 0);

/**
 * @brief Prints an EFI diagnostic while the console service is available.
 * @param system Firmware system table.
 * @param text NUL-terminated UTF-16 message.
 */
void Print(const SystemTable& system, const char16_t* text) noexcept {
    if (system.output_ != nullptr) {
        static_cast<void>(system.output_->write_(system.output_, text));
    }
}

/**
 * @brief Opens the root of the same EFI volume that supplied BOOTAA64.EFI.
 * @param boot Active firmware services.
 * @param image Firmware handle for this application.
 * @param root Receives the owned root handle.
 * @return Firmware status.
 */
Status OpenRoot(BootServices& boot, Handle image, FileProtocol*& root) noexcept {
    void*  context = nullptr;
    Status status  = boot.handle_protocol_(image, &kLoadedImageGuid, &context);
    if (Failed(status)) {
        return status;
    }

    const auto* loaded   = static_cast<const LoadedImage*>(context);
    void*       protocol = nullptr;
    status               = boot.handle_protocol_(loaded->device_, &kFileSystemGuid, &protocol);
    if (Failed(status)) {
        return status;
    }

    auto* fileSystem = static_cast<FileSystemProtocol*>(protocol);
    return fileSystem->open_volume_(fileSystem, &root);
}

/**
 * @brief Fills a bounded buffer even if firmware returns a short successful read.
 * @param file Open firmware file handle.
 * @param output Writable buffer.
 * @param bytes Exact number of bytes to read.
 * @return Zero on success or an EFI error.
 */
Status ReadExact(FileProtocol& file, void* output, size_t bytes) noexcept {
    auto* next = static_cast<uint8_t*>(output);
    while (bytes != 0) {
        size_t       actual = bytes;
        const Status status = file.read_(&file, &actual, next);
        if (Failed(status)) {
            return status;
        }
        if (actual == 0 || actual > bytes) {
            return kLoadError;
        }
        next += actual;
        bytes -= actual;
    }
    return 0;
}

/**
 * @brief Queries an open file's byte size and resets its position.
 * @param file Open firmware file handle.
 * @param size Output byte size.
 * @return Zero on success or a firmware error.
 */
Status FileSize(FileProtocol& file, uint64_t& size) noexcept {
    Status status = file.set_position_(&file, UINT64_MAX);
    if (!Failed(status)) {
        status = file.get_position_(&file, &size);
    }
    if (!Failed(status)) {
        status = file.set_position_(&file, 0);
    }
    return status;
}

/**
 * @brief Reads and validates the fixed-address kernel envelope.
 * @param root Open boot volume.
 * @param loaded Exact number of initialized kernel bytes.
 * @return Zero on success or a firmware/load error.
 */
Status LoadKernel(FileProtocol& root, size_t& loaded) noexcept {
    FileProtocol* file   = nullptr;
    Status        status = root.open_(&root, &file, u"\\MINIOS.BIN", kOpenRead, 0);
    if (Failed(status)) {
        return status;
    }

    uint64_t      bytes = 0;
    PayloadHeader header{};
    status = FileSize(*file, bytes);
    if (!Failed(status)) {
        status = ReadExact(*file, &header, sizeof(header));
    }
    if (!Failed(status) &&
        (header.magic_ != kPayloadMagic || header.bytes_ == 0 || header.bytes_ > kKernelBytes ||
         bytes != sizeof(header) + header.bytes_)) {
        status = kLoadError;
    }
    if (!Failed(status)) {
        status = ReadExact(*file, reinterpret_cast<void*>(kKernel), header.bytes_);
    }
    static_cast<void>(file->close_(file));
    if (!Failed(status)) {
        const auto* image = reinterpret_cast<const uint8_t*>(kKernel);
        if (XOS::MiniOS::Detail::Checksum(image, header.bytes_) != header.checksum_) {
            return kLoadError;
        }
        loaded = header.bytes_;
    }
    return status;
}

/**
 * @brief Reads the independent MiniOS system volume into its reserved mount address.
 * @param root Open boot volume.
 * @param loaded Number of initialized system image bytes.
 * @return Zero on success or a firmware/load error.
 */
Status LoadSystem(FileProtocol& root, size_t& loaded) noexcept {
    FileProtocol* file   = nullptr;
    Status        status = root.open_(&root, &file, u"\\SYSTEM.IMG", kOpenRead, 0);
    if (Failed(status)) {
        return status;
    }

    uint64_t bytes = 0;
    status         = FileSize(*file, bytes);
    if (!Failed(status)) {
        if (bytes < 24 || bytes > kSystemBytes) {
            status = kLoadError;
        } else {
            status = ReadExact(*file, reinterpret_cast<void*>(kSystem), static_cast<size_t>(bytes));
        }
    }
    static_cast<void>(file->close_(file));
    if (!Failed(status)) {
        loaded = static_cast<size_t>(bytes);

        /*
         * The kernel validates the ROM record directory and checksums before exposing it.
         */
        auto* system = reinterpret_cast<uint8_t*>(kSystem);
        for (size_t index = loaded; index < kSystemBytes; ++index) {
            system[index] = 0;
        }
    }
    return status;
}

/**
 * @brief Decodes a big-endian device tree header field.
 * @param data Four readable bytes.
 * @return Host-order field value.
 */
uint32_t ReadBig32(const uint8_t* data) noexcept {
    return (static_cast<uint32_t>(data[0]) << 24) | (static_cast<uint32_t>(data[1]) << 16) |
           (static_cast<uint32_t>(data[2]) << 8) | data[3];
}

/**
 * @brief Encodes an FDT header field after compacting its blocks.
 * @param data Writable four-byte header field.
 * @param value Value in CPU byte order.
 */
void WriteBig32(uint8_t* data, uint32_t value) noexcept {
    for (unsigned byte = 0; byte < 4; ++byte) {
        data[byte] = static_cast<uint8_t>(value >> (24 - 8 * byte));
    }
}

/**
 * @brief Copies a firmware-owned FDT block into a disjoint buffer.
 * @param destination Writable bytes at the compacted offset.
 * @param source Borrowed readable bytes.
 * @param count Size in bytes.
 */
void CopyBytes(uint8_t* destination, const uint8_t* source, size_t count) noexcept {
    for (size_t index = 0; index < count; ++index) {
        destination[index] = source[index];
    }
}

/**
 * @brief Copies all meaningful FDT blocks without EDK2's extra editable space.
 * @param boot Active firmware allocation services.
 * @param source Firmware-provided flattened device tree.
 * @param address Receives the physical copy address.
 * @param size Receives its exact byte count.
 * @return Zero or an EFI error for invalid blocks or unavailable memory.
 */
Status
PackTree(BootServices& boot, const uint8_t* source, uint64_t& address, size_t& size) noexcept {
    constexpr size_t header = 40;
    if (source == nullptr || ReadBig32(source) != 0xd00dfeed || ReadBig32(source + 20) < 17) {
        return kLoadError;
    }

    const size_t total       = ReadBig32(source + 4);
    const size_t structure   = ReadBig32(source + 8);
    const size_t strings     = ReadBig32(source + 12);
    const size_t reserve     = ReadBig32(source + 16);
    const size_t stringBytes = ReadBig32(source + 32);
    const size_t structBytes = ReadBig32(source + 36);
    if (reserve < header || reserve % 8 != 0 || reserve > structure || structure % 4 != 0 ||
        structure > strings || strings > total || structBytes < 8 ||
        structBytes > strings - structure || stringBytes > total - strings ||
        stringBytes > kMaximumTree || structBytes > kMaximumTree) {
        return kLoadError;
    }

    /*
     * A reserved-memory map ends with one zero address and zero length pair.
     */
    size_t reservationBytes = 0;
    bool   terminated       = false;
    while (structure - reserve - reservationBytes >= 16 && reservationBytes < kMaximumTree) {
        const uint8_t* pair = source + reserve + reservationBytes;
        reservationBytes += 16;
        if ((ReadBig32(pair) | ReadBig32(pair + 4) | ReadBig32(pair + 8) | ReadBig32(pair + 12)) ==
            0) {
            terminated = true;
            break;
        }
    }

    const size_t packedStructure = header + reservationBytes;
    const size_t packedStrings   = packedStructure + structBytes;
    size                         = packedStrings + stringBytes;
    if (!terminated || size > kMaximumTree) {
        return kLoadError;
    }

    address             = kRamLimit;
    const Status status = boot.allocate_pages_(
        kAllocateMaxAddress, kLoaderData, (size + kPageBytes - 1) / kPageBytes, &address);
    if (Failed(status)) {
        return status;
    }

    auto* packed = reinterpret_cast<uint8_t*>(address);
    CopyBytes(packed, source, header);
    CopyBytes(packed + header, source + reserve, reservationBytes);
    CopyBytes(packed + packedStructure, source + structure, structBytes);
    CopyBytes(packed + packedStrings, source + strings, stringBytes);
    WriteBig32(packed + 4, static_cast<uint32_t>(size));
    WriteBig32(packed + 8, static_cast<uint32_t>(packedStructure));
    WriteBig32(packed + 12, static_cast<uint32_t>(packedStrings));
    WriteBig32(packed + 16, header);
    return 0;
}

/**
 * @brief Finds the EFI device tree and builds a compact copy below the kernel's map limit.
 * @param system EFI configuration table and allocation services.
 * @param tree Receives the physical copy address.
 * @param bytes Receives the FDT byte count after packing.
 * @return Zero or an EFI error when the FDT is absent or invalid.
 */
Status CopyTree(const SystemTable& system, uint64_t& tree, size_t& bytes) noexcept {
    for (size_t index = 0; index < system.table_count_; ++index) {
        const ConfigurationEntry& entry = system.configuration_[index];
        if (Matches(entry.format_, kDeviceTreeGuid)) {
            return PackTree(
                *system.boot_, static_cast<const uint8_t*>(entry.address_), tree, bytes);
        }
    }
    return kNotFound;
}

/**
 * @brief Cleans dirty cache lines containing a payload to the point of coherency.
 * @param address First identity-mapped payload address.
 * @param bytes Number of bytes in the payload.
 */
void CleanRange(uintptr_t address, size_t bytes) noexcept {
    uint64_t cache;
    asm volatile("mrs %0, ctr_el0" : "=r"(cache));
    const uintptr_t line = 4ull << ((cache >> 16) & 0xf);
    const uintptr_t end  = address + bytes;
    for (uintptr_t current = address & ~(line - 1); current < end; current += line) {
        asm volatile("dc cvac, %0" : : "r"(current) : "memory");
    }
    asm volatile("dsb sy" ::: "memory");
}

/**
 * @brief Exits boot services and retries if firmware changed the memory map key.
 * @param boot Active UEFI boot services.
 * @param image EFI loader handle used for ExitBootServices.
 * @return Zero after a successful exit. Errors returned before the first exit attempt.
 */
Status LeaveFirmware(BootServices& boot, Handle image) noexcept {
    size_t   size       = 0;
    size_t   key        = 0;
    size_t   descriptor = 0;
    uint32_t version    = 0;
    Status   status     = boot.get_memory_map_(&size, nullptr, &key, &descriptor, &version);
    if (status != kBufferTooSmall || descriptor == 0 || descriptor > 4096 || size > 1024 * 1024) {
        return kLoadError;
    }

    const size_t capacity = size + 16 * descriptor;
    void*        map      = nullptr;
    status                = boot.allocate_pool_(kLoaderData, capacity, &map);
    if (Failed(status)) {
        return status;
    }

    bool attempted = false;
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        size   = capacity;
        status = boot.get_memory_map_(&size, map, &key, &descriptor, &version);
        if (Failed(status)) {
            if (!attempted) {
                static_cast<void>(boot.free_pool_(map));
                return status;
            }
            break;
        }

        attempted = true;
        status    = boot.exit_boot_services_(image, key);
        if (!Failed(status)) {
            return 0;
        }
        if (status != kInvalidParameter) {
            break;
        }
    }

    /*
     * Firmware may have partially shut down after the first exit attempt.
     */
    asm volatile("msr daifset, #15" ::: "memory");
    for (;;) {
        asm volatile("wfe" ::: "memory");
    }
}

}  // namespace

/**
 * @brief Reads MiniOS from the EFI System Partition and enters the kernel.
 * @param image EFI image handle.
 * @param system EFI system table supplied by firmware.
 * @return EFI failure status when loading could not proceed.
 */
extern "C" Status EfiMain(Handle image, const SystemTable* system) noexcept {
    using namespace XOS::MiniOS::Efi;
    BootServices& boot = *system->boot_;
    Print(*system, u"MiniOS EFI: loading boot volume\r\n");

    uint64_t address = kKernel;
    Status   status  = boot.allocate_pages_(kAllocateAddress, kLoaderData, kBootPages, &address);
    if (Failed(status)) {
        Print(*system, u"MiniOS EFI: cannot reserve kernel and system RAM\r\n");
        return status;
    }

    FileProtocol* root = nullptr;
    status             = OpenRoot(boot, image, root);
    size_t kernelBytes = 0;
    size_t systemBytes = 0;
    if (!Failed(status)) {
        status = LoadKernel(*root, kernelBytes);
        if (!Failed(status)) {
            status = LoadSystem(*root, systemBytes);
        }
        static_cast<void>(root->close_(root));
    }
    if (Failed(status)) {
        Print(*system, u"MiniOS EFI: boot files missing, invalid or unreadable\r\n");
        static_cast<void>(boot.free_pages_(address, kBootPages));
        return status;
    }

    uint64_t tree      = 0;
    size_t   treeBytes = 0;
    status             = CopyTree(*system, tree, treeBytes);
    if (Failed(status)) {
        Print(*system, u"MiniOS EFI: device tree unavailable\r\n");
        static_cast<void>(boot.free_pages_(address, kBootPages));
        return status;
    }

    Print(*system, u"MiniOS EFI: entering kernel\r\n");
    status = LeaveFirmware(boot, image);
    if (Failed(status)) {
        Print(*system, u"MiniOS EFI: cannot obtain final memory map\r\n");
        static_cast<void>(boot.free_pages_(tree, (treeBytes + kPageBytes - 1) / kPageBytes));
        static_cast<void>(boot.free_pages_(address, kBootPages));
        return status;
    }

    CleanRange(kKernel, kernelBytes);
    CleanRange(kSystem, kSystemBytes);
    CleanRange(tree, treeBytes);
    MiniOSEfiEnter(kKernel, tree, treeBytes);
}
