/**
 * @file mapped-file-code-image.cc
 * @brief Maps bounded Windows PE images without loading executable code.
 */

#include "mapped-file-native.h"

#ifdef _WIN32

#include "../functional/scope-exit.h"
#include "../memory/endian.h"
#include "../numerics/checked-math.h"

#include <array>
#include <cstddef>
#include <windows.h>

#endif

namespace XOS::Common::Detail {
#ifdef _WIN32
namespace {

/**
 * @brief Number of header bytes needed for the signature and PE32/PE32+ image size.
 */
constexpr std::size_t kOptionalHeader = offsetof(IMAGE_NT_HEADERS32, OptionalHeader);
constexpr std::size_t kSizeOfImage    = offsetof(IMAGE_OPTIONAL_HEADER32, SizeOfImage);
constexpr std::size_t kNtPrefixSize   = kOptionalHeader + kSizeOfImage + sizeof(std::uint32_t);
static_assert(kOptionalHeader == offsetof(IMAGE_NT_HEADERS64, OptionalHeader));
static_assert(kSizeOfImage == offsetof(IMAGE_OPTIONAL_HEADER64, SizeOfImage));

/**
 * @brief Position of the NT header and size of the entire PE virtual image.
 */
struct CodeImageLayout {
    /**
     * @brief Offset from the first byte of the DOS header.
     */
    std::size_t nt_offset_;

    /**
     * @brief Declared SizeOfImage in bytes.
     */
    std::size_t size_;
};

/**
 * @brief Normalize errors from native PE section and view operations.
 * @param error Win32 status recorded immediately after a failure.
 * @return Portable image-mapping error or the original status.
 */
std::error_code ImageMappingError(DWORD error) noexcept {
    switch (error) {
    case ERROR_BAD_FORMAT:
    case ERROR_BAD_EXE_FORMAT:
    case ERROR_INVALID_EXE_SIGNATURE:
    case ERROR_EXE_MARKED_INVALID:    return std::make_error_code(std::errc::executable_format_error);
    case ERROR_INVALID_FUNCTION:
    case ERROR_INVALID_PARAMETER:
    case ERROR_NOT_SUPPORTED:
    case ERROR_CALL_NOT_IMPLEMENTED:
        return std::make_error_code(std::errc::operation_not_supported);
    case ERROR_ACCESS_DENIED: return std::make_error_code(std::errc::permission_denied);
    default:                  return {static_cast<int>(error), std::system_category()};
    }
}

/**
 * @brief Fill a small fixed header buffer without changing the file's logical position.
 * @param file Borrowed open file.
 * @param offset Offset of the first header byte.
 * @param buffer Buffer for the required prefix.
 * @return Empty status, a truncated-image error, or a read error.
 */
std::error_code
ReadHeader(const File& file, std::int64_t offset, std::span<std::uint8_t> buffer) noexcept {
    const auto read = file.ReadAtBestEffort(offset, buffer);
    if (read.error_) {
        return read.error_;
    }
    return read.IsComplete(buffer.size())
               ? std::error_code{}
               : std::make_error_code(std::errc::executable_format_error);
}

/**
 * @brief Decode the recorded address of the NT header from a DOS header.
 * @param dos Fixed-size DOS header from the file or verified view.
 * @return Offset of the signature, or zero when the prefix is invalid.
 */
std::size_t NtHeaderOffset(std::span<const std::uint8_t> dos) noexcept {
    const auto magic = ReadLittleEndian<std::uint16_t>(dos).value_or(0);
    const auto offset =
        ReadLittleEndian<std::int32_t>(dos.subspan(offsetof(IMAGE_DOS_HEADER, e_lfanew)))
            .value_or(0);
    if (magic != IMAGE_DOS_SIGNATURE ||
        offset < static_cast<std::int32_t>(sizeof(IMAGE_DOS_HEADER))) {
        return 0;
    }
    return static_cast<std::size_t>(offset);
}

/**
 * @brief Decode SizeOfImage after checking the fixed PE32/PE32+ prefix.
 * @param nt Validated-length prefix beginning at the PE signature.
 * @return Declared virtual size, or zero when the prefix is invalid.
 */
std::size_t DeclaredImageSize(std::span<const std::uint8_t> nt) noexcept {
    const auto signature = ReadLittleEndian<std::uint32_t>(nt).value_or(0);
    const auto optionalSize =
        ReadLittleEndian<std::uint16_t>(nt.subspan(
                                            offsetof(IMAGE_NT_HEADERS32, FileHeader) +
                                            offsetof(IMAGE_FILE_HEADER, SizeOfOptionalHeader)))
            .value_or(0);
    const auto optional = nt.subspan(kOptionalHeader);
    const auto magic    = ReadLittleEndian<std::uint16_t>(optional).value_or(0);
    if (signature != IMAGE_NT_SIGNATURE || optionalSize < optional.size() ||
        (magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC && magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)) {
        return 0;
    }
    return ReadLittleEndian<std::uint32_t>(optional.subspan(kSizeOfImage)).value_or(0);
}

/**
 * @brief Read the virtual image size before creating a section that would reserve it.
 * @param file Borrowed open file.
 * @param maxBytes Maximum size of the virtual image.
 * @return Validated layout, a format or size error, or a native I/O error.
 */
Result<CodeImageLayout, std::error_code> ReadCodeImageLayout(
    const File& file,
    std::size_t maxBytes) noexcept {
    using Layout       = Result<CodeImageLayout, std::error_code>;
    const auto invalid = std::make_error_code(std::errc::executable_format_error);
    std::array<std::uint8_t, sizeof(IMAGE_DOS_HEADER)> dos{};
    if (const auto error = ReadHeader(file, 0, dos)) {
        return Layout::Failure(error);
    }
    const auto ntOffset = NtHeaderOffset(dos);
    if (ntOffset == 0) {
        return Layout::Failure(invalid);
    }
    std::array<std::uint8_t, kNtPrefixSize> nt{};
    if (const auto error = ReadHeader(file, static_cast<std::int64_t>(ntOffset), nt)) {
        return Layout::Failure(error);
    }
    const auto size = DeclaredImageSize(nt);
    if (ntOffset > size || size - ntOffset < nt.size()) {
        return Layout::Failure(invalid);
    }
    if (size > maxBytes) {
        return Layout::Failure(std::make_error_code(std::errc::file_too_large));
    }
    return Layout::Success({ntOffset, size});
}

/**
 * @brief Confirm that every byte in the exposed image belongs to readable non-executable pages.
 * @param image Base address returned by MapViewOfFile.
 * @param size Declared virtual image size exceeding zero.
 * @return Empty status, an unexpected image layout, or an unavailable protection guarantee.
 */
std::error_code ValidateImageView(void* image, std::size_t size) noexcept {
    auto       cursor  = reinterpret_cast<std::uintptr_t>(image);
    const auto end     = CheckedAdd(cursor, static_cast<std::uintptr_t>(size));
    const auto invalid = std::make_error_code(std::errc::executable_format_error);
    if (!end) {
        return invalid;
    }
    while (cursor < *end) {
        MEMORY_BASIC_INFORMATION range{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &range, sizeof(range)) == 0) {
            return ImageMappingError(GetLastError());
        }
        const auto next = CheckedAdd(cursor, static_cast<std::uintptr_t>(range.RegionSize));
        if (range.AllocationBase != image ||
            reinterpret_cast<std::uintptr_t>(range.BaseAddress) != cursor || !next ||
            *next == cursor) {
            return invalid;
        }
        const DWORD protection = range.Protect & 0xff;
        const bool  readable   = protection == PAGE_READONLY || protection == PAGE_READWRITE ||
                              protection == PAGE_WRITECOPY;
        if (range.Type != MEM_IMAGE || range.State != MEM_COMMIT || !readable ||
            (range.Protect & PAGE_GUARD) != 0) {
            return std::make_error_code(std::errc::operation_not_supported);
        }
        cursor = *next;
    }
    return {};
}

/**
 * @brief Create an unnamed image section without granting executable view permissions.
 * @param handle Borrowed file handle.
 * @return Owned section handle, or null with the native failure status.
 */
HANDLE OpenCodeImageSection(HANDLE handle) noexcept {
    // This protection does not request a loader mapping or an executable view.
    return CreateFileMappingW(handle, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
}

}  // namespace
#endif

/**
 * @brief Map a regular Windows PE file in virtual layout with a validated maximum size.
 * @param file Borrowed native file owner.
 * @param maxBytes Maximum virtual view size.
 * @return Image base and length, unsupported, or a native or format error.
 */
Result<CodeImageView, std::error_code> MapNativeCodeImage(
    const File& file,
    std::size_t maxBytes) noexcept {
    using Image = Result<CodeImageView, std::error_code>;
#ifdef _WIN32
    const auto layout = ReadCodeImageLayout(file, maxBytes);
    if (!layout) {
        return Image::Failure(layout.GetError());
    }

    // Wine's image mapper currently grants executable pages for SEC_IMAGE_NO_EXECUTE.
    static const bool runsOnWine =
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    if (runsOnWine) {
        return Image::Failure(std::make_error_code(std::errc::operation_not_supported));
    }

    const auto native  = reinterpret_cast<HANDLE>(file.GetNativeHandle());
    auto       section = OpenCodeImageSection(native);
    if (!section && GetLastError() == ERROR_ACCESS_DENIED) {
        // Some systems require execute access on the handle even for a non-executable view.
        const auto reopened = ReOpenFile(
            native,
            GENERIC_READ | GENERIC_EXECUTE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            0);
        if (reopened == INVALID_HANDLE_VALUE) {
            return Image::Failure(ImageMappingError(GetLastError()));
        }
        section          = OpenCodeImageSection(reopened);
        const auto error = section ? ERROR_SUCCESS : GetLastError();
        CloseHandle(reopened);
        if (!section) {
            return Image::Failure(ImageMappingError(error));
        }
    } else if (!section) {
        return Image::Failure(ImageMappingError(GetLastError()));
    }
    const ScopeExit closeSection([section]() noexcept { CloseHandle(section); });
    auto*           address = MapViewOfFile(section, FILE_MAP_READ, 0, 0, 0);
    if (!address) {
        return Image::Failure(ImageMappingError(GetLastError()));
    }
    ScopeExit unmapOnFailure([address]() noexcept { UnmapViewOfFile(address); });
    const auto [ntOffset, size] = layout.GetValue();
    if (const auto error = ValidateImageView(address, size)) {
        return Image::Failure(error);
    }
    const std::span<const std::uint8_t> image(static_cast<const std::uint8_t*>(address), size);
    if (NtHeaderOffset(image.first(sizeof(IMAGE_DOS_HEADER))) != ntOffset ||
        DeclaredImageSize(image.subspan(ntOffset, kNtPrefixSize)) != size) {
        return Image::Failure(std::make_error_code(std::errc::executable_format_error));
    }
    unmapOnFailure.Release();
    return Image::Success({address, size});
#else
    static_cast<void>(file);
    static_cast<void>(maxBytes);
    return Image::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

}  // namespace XOS::Common::Detail
