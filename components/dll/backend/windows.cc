/**
 * @file windows.cc
 * @brief Loads Windows DLLs and reads the mapped PE export directory.
 */

#include "platform.h"
#include "image-bytes.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <system_error>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>

namespace XOS::Dll::Detail {

namespace {

/**
 * @brief Reports a missing or malformed range inside the PE export directory.
 */
constexpr auto kInvalid = "Invalid PE export metadata";

/**
 * @brief Identifies a loaded Windows DLL and its virtual bounds.
 */
struct Image {
    /**
     * @brief Start address of the loaded PE image.
     */
    const std::byte* base_;

    /**
     * @brief Size of the loaded image including gaps between sections.
     */
    std::size_t size_;

    /**
     * @brief Find how many readable bytes remain in the memory region containing an RVA.
     * @param offset RVA being checked against image limits and mapped protection.
     * @return Readable bytes from offset, or zero when the address cannot be read.
     */
    [[nodiscard]] std::size_t ReadablePage(std::size_t offset) const noexcept {
        constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                    PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                                    PAGE_EXECUTE_WRITECOPY;
        MEMORY_BASIC_INFORMATION info{};
        if (offset >= size_ || !VirtualQuery(base_ + offset, &info, sizeof(info)) ||
            info.AllocationBase != base_ || info.State != MEM_COMMIT ||
            (info.Protect & PAGE_GUARD) != 0 || (info.Protect & kReadable) == 0) {
            return 0;
        }
        const auto address = reinterpret_cast<std::uintptr_t>(base_ + offset);
        const auto start   = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
        return std::min<std::size_t>(info.RegionSize - (address - start), size_ - offset);
    }

    /**
     * @brief Validate a range against the image and the containing mapped pages.
     * @param offset RVA of the first byte.
     * @param size Number of bytes requested.
     * @return Borrowed readable bytes, or an empty view when invalid.
     */
    [[nodiscard]] Bytes Region(std::size_t offset, std::size_t size) const noexcept {
        if (offset > size_ || size > size_ - offset) {
            return {};
        }

        // SizeOfImage includes inaccessible gaps. Validate each touched memory region.
        std::size_t cursor = offset;
        while (cursor < offset + size) {
            const auto advance = ReadablePage(cursor);
            if (advance == 0) {
                return {};
            }
            cursor += std::min(advance, offset + size - cursor);
        }
        return {base_ + offset, size};
    }

    /**
     * @brief Read an export name from successive readable regions in the image.
     * @param offset RVA of a null-terminated export name.
     * @return Owned name, or no value for an inaccessible or unterminated string.
     */
    [[nodiscard]] std::optional<std::string> Name(std::uint32_t offset) const {
        std::string name;
        std::size_t cursor = offset;
        // A name may cross page boundaries or a change of page protection.
        while (const auto length = ReadablePage(cursor)) {
            if (const auto tail = ReadString({base_ + cursor, length}, 0)) {
                name.append(*tail);
                return name;
            }
            name.append(reinterpret_cast<const char*>(base_ + cursor), length);
            cursor += length;
        }
        return std::nullopt;
    }

    /**
     * @brief Check the page protection at a direct, non-forwarded export.
     * @param offset RVA of the export.
     * @return Function for executable pages, data for mapped storage, otherwise unknown.
     */
    [[nodiscard]] ExportKind Classify(std::uint32_t offset) const noexcept {
        MEMORY_BASIC_INFORMATION info{};
        if (offset >= size_ || !VirtualQuery(base_ + offset, &info, sizeof(info)) ||
            info.AllocationBase != base_ || info.State != MEM_COMMIT) {
            return ExportKind::UNKNOWN;
        }
        switch (info.Protect & 0xff) {
        case PAGE_EXECUTE:
        case PAGE_EXECUTE_READ:
        case PAGE_EXECUTE_READWRITE:
        case PAGE_EXECUTE_WRITECOPY: return ExportKind::FUNCTION;
        case PAGE_NOACCESS:          return ExportKind::UNKNOWN;
        default:                     return ExportKind::DATA;
        }
    }
};

/**
 * @brief Format a native loader failure without relying on the current last-error slot.
 * @param operation Name of the operation that failed.
 * @param value Win32 error code captured at the failure site.
 * @return Portable status with the Win32 diagnostic.
 */
Error LoaderError(std::string_view operation, DWORD value) {
    std::string message(operation);
    message.append(": ");
    message.append(std::error_code(static_cast<int>(value), std::system_category()).message());
    const auto code = value == ERROR_NOT_SUPPORTED || value == ERROR_CALL_NOT_IMPLEMENTED
                          ? ErrorCode::UNSUPPORTED
                          : ErrorCode::FAILED;
    return Error{code, message};
}

/**
 * @brief Obtain the mapped image boundaries from the Windows loader.
 * @param handle Borrowed module handle.
 * @return Bounded view or a native diagnostic.
 */
Result<Image> GetImage(void* handle) {
    MODULEINFO info{};
    if (!K32GetModuleInformation(
            GetCurrentProcess(), static_cast<HMODULE>(handle), &info, sizeof(info))) {
        return Result<Image>::Failure(LoaderError("K32GetModuleInformation", GetLastError()));
    }
    return Result<Image>::Success(
        Image{static_cast<const std::byte*>(info.lpBaseOfDll), info.SizeOfImage});
}

/**
 * @brief Read the PE signature, COFF header and declared optional header.
 * @param image Loaded module whose mapped pages bound the span.
 * @return Validated PE header bytes, or an empty span on failure.
 */
Bytes ReadPeHeaders(const Image& image) noexcept {
    constexpr auto kPrefix = offsetof(IMAGE_NT_HEADERS, OptionalHeader);
    const auto     dos     = Read<IMAGE_DOS_HEADER>(image.Region(0, sizeof(IMAGE_DOS_HEADER)));
    if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0) {
        return {};
    }

    const auto offset    = static_cast<std::size_t>(dos->e_lfanew);
    const auto prefix    = image.Region(offset, kPrefix);
    const auto signature = Read<DWORD>(prefix);
    const auto file      = Read<IMAGE_FILE_HEADER>(prefix, sizeof(DWORD));
    if (!signature || *signature != IMAGE_NT_SIGNATURE || !file ||
        file->SizeOfOptionalHeader < sizeof(WORD)) {
        return {};
    }
    const auto bytes = image.Region(offset, kPrefix + file->SizeOfOptionalHeader);
    if (Read<WORD>(bytes, kPrefix) != IMAGE_NT_OPTIONAL_HDR_MAGIC) {
        return {};
    }
    return bytes;
}

/**
 * @brief Read the optional header's export directory data entry.
 * @param image Loaded image matching the current process bitness.
 * @return Export directory bounds, a zero entry when absent, or empty when malformed.
 */
std::optional<IMAGE_DATA_DIRECTORY> GetDirectory(const Image& image) noexcept {
    constexpr auto kPrefix = offsetof(IMAGE_NT_HEADERS, OptionalHeader);
    const auto     bytes   = ReadPeHeaders(image);
    const auto     count =
        Read<DWORD>(bytes, kPrefix + offsetof(IMAGE_OPTIONAL_HEADER, NumberOfRvaAndSizes));
    if (!count) {
        return std::nullopt;
    }
    if (*count == 0) {
        return IMAGE_DATA_DIRECTORY{};
    }
    return Read<IMAGE_DATA_DIRECTORY>(
        bytes, kPrefix + offsetof(IMAGE_OPTIONAL_HEADER, DataDirectory));
}

/**
 * @brief Validate that a caller-supplied ordinal refers to a nonempty PE export slot.
 * @param handle Borrowed native module handle.
 * @param ordinal One-based or library-defined ordinal requested by the caller.
 * @return True for a valid export address table entry.
 */
bool HasOrdinal(void* handle, std::uint32_t ordinal) {
    const auto mapped = GetImage(handle);
    if (!mapped) {
        return false;
    }
    const auto& image  = mapped.GetValue();
    const auto  bounds = GetDirectory(image);
    if (!bounds || !bounds->VirtualAddress || bounds->Size < sizeof(IMAGE_EXPORT_DIRECTORY)) {
        return false;
    }
    const auto table = Read<IMAGE_EXPORT_DIRECTORY>(
        image.Region(bounds->VirtualAddress, sizeof(IMAGE_EXPORT_DIRECTORY)));
    if (!table || ordinal < table->Base || ordinal - table->Base >= table->NumberOfFunctions) {
        return false;
    }

    // Some ordinal tables contain holes that GetProcAddress cannot diagnose reliably.
    const std::uint64_t offset =
        table->AddressOfFunctions + std::uint64_t{ordinal - table->Base} * sizeof(DWORD);
    return offset <= image.size_ &&
           Read<DWORD>(image.Region(static_cast<std::size_t>(offset), sizeof(DWORD))).value_or(0) !=
               0;
}

}  // namespace

/**
 * @brief Acquire a Windows loader reference from an absolute path.
 * @param path UTF-16 library path, made absolute before opening.
 * @return Owned module handle, or a native diagnostic.
 */
Result<void*> Open(std::filesystem::path& path) {
    if (const auto status = NormalizePath(path); !status) {
        return Result<void*>::Failure(status.GetError());
    }

    // Include adjacent dependencies and system-configured safe search directories.
    const auto handle = LoadLibraryExW(
        path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!handle) {
        return Result<void*>::Failure(LoaderError("LoadLibraryExW", GetLastError()));
    }
    // LoadLibraryExW also accepts executable images, for which it leaves imports unresolved.
    std::unique_ptr<void, decltype(&Close)> ownership(handle, Close);
    const auto                              image = GetImage(handle);
    if (!image) {
        return Result<void*>::Failure(image.GetError());
    }
    const auto header = Read<IMAGE_FILE_HEADER>(ReadPeHeaders(image.GetValue()), sizeof(DWORD));
    if (!header || (header->Characteristics & IMAGE_FILE_DLL) == 0) {
        return Result<void*>::Failure("The PE image is not a DLL");
    }
    return Result<void*>::Success(ownership.release());
}

/**
 * @brief Release an owned Windows loader reference.
 * @param handle Non-null native module handle.
 */
void Close(void* handle) noexcept {
    FreeLibrary(static_cast<HMODULE>(handle));
}

/**
 * @brief Resolve a Windows export by exact name or ordinal.
 * @param handle Borrowed module handle, or null for an empty library.
 * @param symbol Native name or ordinal-only export record.
 * @return Borrowed address, including resolved forwarders, or a diagnostic.
 */
Result<void*> Find(void* handle, const SymbolQuery& symbol) {
    if (const auto status = ValidateLookup(handle, symbol); !status) {
        return Result<void*>::Failure(status.GetError());
    }
    if (!symbol.version_.empty()) {
        return Result<void*>::Failure(
            Error{ErrorCode::UNSUPPORTED, "PE exports do not have ELF symbol versions"});
    }
    const char* name = symbol.name_.data();
    if (symbol.name_.empty()) {
        const auto ordinal = *symbol.ordinal_;
        if (ordinal == 0 || ordinal > std::numeric_limits<WORD>::max() ||
            !HasOrdinal(handle, ordinal)) {
            return Result<void*>::Failure("Invalid or missing PE export ordinal");
        }
        name = MAKEINTRESOURCEA(ordinal);
    }
    const auto address = GetProcAddress(static_cast<HMODULE>(handle), name);
    if (!address) {
        return Result<void*>::Failure(LoaderError("GetProcAddress", GetLastError()));
    }
    return Result<void*>::Success(std::bit_cast<void*>(address));
}

/**
 * @brief Enumerate named and ordinal-only definitions, preserving PE aliases and forwarders.
 * @param handle Borrowed module handle, or null for an empty library.
 * @return Owned export records, or a native or format diagnostic.
 */
Result<std::vector<Export>> ReadExports(void* handle) {
    if (!handle) {
        return Result<std::vector<Export>>::Failure(kLibraryNotLoaded);
    }
    const auto mapped = GetImage(handle);
    if (!mapped) {
        return Result<std::vector<Export>>::Failure(mapped.GetError());
    }
    const auto& image  = mapped.GetValue();
    const auto  bounds = GetDirectory(image);
    if (!bounds) {
        return Result<std::vector<Export>>::Failure(kInvalid);
    }
    std::vector<Export> exports;
    if (bounds->VirtualAddress == 0 || bounds->Size == 0) {
        return Result<std::vector<Export>>::Success(std::move(exports));
    }

    const auto table =
        Read<IMAGE_EXPORT_DIRECTORY>(image.Region(bounds->VirtualAddress, bounds->Size));
    if (!table || table->NumberOfFunctions > image.size_ / sizeof(DWORD) ||
        table->NumberOfNames > image.size_ / sizeof(DWORD) ||
        (table->NumberOfFunctions != 0 &&
         table->NumberOfFunctions - 1 > std::numeric_limits<DWORD>::max() - table->Base)) {
        return Result<std::vector<Export>>::Failure(kInvalid);
    }
    const auto slots =
        image.Region(table->AddressOfFunctions, table->NumberOfFunctions * sizeof(DWORD));
    const auto names = image.Region(table->AddressOfNames, table->NumberOfNames * sizeof(DWORD));
    const auto indexes =
        image.Region(table->AddressOfNameOrdinals, table->NumberOfNames * sizeof(WORD));
    if ((table->NumberOfFunctions != 0 && slots.empty()) ||
        (table->NumberOfNames != 0 && (names.empty() || indexes.empty()))) {
        return Result<std::vector<Export>>::Failure(kInvalid);
    }

    // An export RVA inside the export directory denotes a forwarder string, not code or data.
    const auto classify = [&image, &bounds](DWORD rva) noexcept {
        const auto start = bounds->VirtualAddress;
        return rva >= start && rva - start < bounds->Size ? ExportKind::UNKNOWN
                                                          : image.Classify(rva);
    };

    std::vector<bool> named(table->NumberOfFunctions);
    for (std::size_t i = 0; i < table->NumberOfNames; ++i) {
        const auto index = *Read<WORD>(indexes, i * sizeof(WORD));
        const auto rva   = Read<DWORD>(slots, static_cast<std::size_t>(index) * sizeof(DWORD));
        auto       name  = image.Name(*Read<DWORD>(names, i * sizeof(DWORD)));
        if (!rva || *rva == 0 || !name || name->empty()) {
            return Result<std::vector<Export>>::Failure(kInvalid);
        }
        named[index] = true;
        exports.push_back({std::move(*name), table->Base + index, {}, classify(*rva)});
    }

    // Keep every populated slot without a name and skip unused ordinal gaps.
    for (std::size_t i = 0; i < named.size(); ++i) {
        const auto rva = *Read<DWORD>(slots, i * sizeof(DWORD));
        if (!named[i] && rva != 0) {
            exports.push_back({{}, table->Base + static_cast<DWORD>(i), {}, classify(rva)});
        }
    }
    return Result<std::vector<Export>>::Success(std::move(exports));
}

}  // namespace XOS::Dll::Detail
