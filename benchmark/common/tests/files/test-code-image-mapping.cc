/**
 * @file test-code-image-mapping.cc
 * @brief Exercises PE image bounds, native page protection and unavailable platforms.
 */

#include "../../../../common/files/mapped-file.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"
#include "../../../../common/memory/byte-writer.h"
#include "../run-tests.h"

#include <array>
#include <cstddef>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Access selector for native image mappings.
 */
constexpr auto kImageAccess = MappedFile::Access::READ_CODE_IMAGE;

#ifdef _WIN32
/**
 * @brief Read one native PE header from the test executable.
 * @tparam Header Fixed native header record corresponding to the test executable's machine.
 * @param file Borrowed file handle.
 * @param offset Byte offset of the header.
 * @return The requested header.
 */
template <class Header>
Header ReadFixtureHeader(const File& file, std::int64_t offset) {
    Header header{};
    std::span bytes(reinterpret_cast<std::uint8_t*>(&header), sizeof(header));
    const auto count = file.ReadAt(offset, bytes);
    CHECK(count && count.GetValue() == bytes.size());
    return header;
}

/**
 * @brief Write an image prefix to test PE32 and PE32+ virtual-size limits before mapping.
 * @param path Scratch path for a synthetic header.
 * @param magic PE32 or PE32+ optional header signature.
 * @param optionalSize Declared PE optional header length.
 */
void CheckHeaderLimit(
    const std::filesystem::path& path, std::uint16_t magic, std::uint16_t optionalSize) {
    constexpr std::uint32_t kImageSize = 64 * 1024;
    constexpr std::uint32_t kNtOffset = sizeof(IMAGE_DOS_HEADER);
    constexpr auto kOptional = kNtOffset + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER);
    std::array<std::uint8_t, kOptional + sizeof(IMAGE_OPTIONAL_HEADER64)> header{};
    std::span bytes(header);
    CHECK(ByteWriter(bytes).WriteLittle<std::uint16_t>(IMAGE_DOS_SIGNATURE));
    CHECK(ByteWriter(bytes.subspan(offsetof(IMAGE_DOS_HEADER, e_lfanew))).WriteLittle(kNtOffset));
    CHECK(ByteWriter(bytes.subspan(kNtOffset)).WriteLittle<std::uint32_t>(IMAGE_NT_SIGNATURE));
    constexpr auto kOptionalSize =
        kNtOffset + sizeof(DWORD) + offsetof(IMAGE_FILE_HEADER, SizeOfOptionalHeader);
    CHECK(ByteWriter(bytes.subspan(kOptionalSize)).WriteLittle(optionalSize));
    CHECK(ByteWriter(bytes.subspan(kOptional)).WriteLittle(magic));
    CHECK(ByteWriter(bytes.subspan(kOptional + offsetof(IMAGE_OPTIONAL_HEADER32, SizeOfImage)))
                  .WriteLittle(kImageSize));
    CHECK(WriteFileAtomically(path, header));
    const auto mapped = MappedFile::Open(path, kImageSize - 1, kImageAccess);
    CHECK(!mapped && mapped.GetError() == std::errc::file_too_large);
}

/**
 * @brief Test native section addressing when the host can guarantee non-executable views.
 * @param executable Test executable path.
 */
void CheckNativeImage(const std::filesystem::path& executable) {
    auto file = File::Open(executable);
    CHECK(file);
    const auto dos = ReadFixtureHeader<IMAGE_DOS_HEADER>(file.GetValue(), 0);
    const auto header = ReadFixtureHeader<IMAGE_NT_HEADERS>(file.GetValue(), dos.e_lfanew);
    const auto imageSize = header.OptionalHeader.SizeOfImage;
    CHECK(imageSize > 0 && header.FileHeader.NumberOfSections > 0);
    const auto limited = MappedFile::Open(executable, imageSize - 1, kImageAccess);
    CHECK(!limited && limited.GetError() == std::errc::file_too_large);

    auto view = MappedFile::Open(executable, imageSize, kImageAccess);
    const bool runsOnWine =
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    if (runsOnWine) {
        CHECK(!view && view.GetError() == std::errc::operation_not_supported);
        const auto adopted = MappedFile::Map(std::move(file).GetValue(), imageSize, kImageAccess);
        CHECK(!adopted && adopted.GetError() == std::errc::operation_not_supported);
        return;
    }

    CHECK(view && view.GetValue().Bytes().size() == imageSize);
    CHECK(view.GetValue().WritableBytes().empty());
    CHECK(view.GetValue().Flush() == std::errc::operation_not_supported);
    const auto bytes = view.GetValue().Bytes();
    MEMORY_BASIC_INFORMATION info{};
    CHECK(VirtualQuery(bytes.data(), &info, sizeof(info)) != 0 && info.Type == MEM_IMAGE);
    const auto sections = dos.e_lfanew + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) +
                          header.FileHeader.SizeOfOptionalHeader;
    for (std::uint16_t index = 0; index < header.FileHeader.NumberOfSections; ++index) {
        const auto section = ReadFixtureHeader<IMAGE_SECTION_HEADER>(
            file.GetValue(), sections + index * sizeof(IMAGE_SECTION_HEADER));
        if (section.SizeOfRawData == 0 || section.VirtualAddress == section.PointerToRawData) {
            continue;
        }
        CHECK(section.VirtualAddress < bytes.size());
        std::array<std::uint8_t, 1> raw{};
        const auto count = file.GetValue().ReadAt(section.PointerToRawData, raw);
        CHECK(count && count.GetValue() == raw.size());
        CHECK(bytes[section.VirtualAddress] == raw[0]);
        break;
    }
    auto adopted = MappedFile::Map(std::move(file).GetValue(), imageSize, kImageAccess);
    CHECK(adopted && adopted.GetValue().Bytes().size() == imageSize);
    auto moved = std::move(adopted).GetValue();
    CHECK(adopted.GetValue().Bytes().empty() && moved.Bytes().size() == imageSize);
}
#endif

}  // namespace

/**
 * @brief Check complete-image mapping contracts and explicit unsupported statuses.
 * @param argvZero Name used to start the regression harness.
 */
void TestCodeImageMapping(const char* argvZero) {
    const auto temporary = TemporaryDirectory::Create();
    CHECK(temporary);
    const auto& root = temporary.GetValue().Path();
    const auto invalid = root / "invalid-pe";
    constexpr std::array<std::uint8_t, 3> kTruncated{0x4d, 0x5a, 0};
    CHECK(WriteFileAtomically(invalid, kTruncated));
    auto file = File::Open(invalid);
    CHECK(file);
    const auto region = MappedFile::Map(
        std::move(file).GetValue(), MappedFile::Region{0, 1}, kImageAccess);
    CHECK(!region && region.GetError() == std::errc::invalid_argument);

    const auto malformed = MappedFile::Open(invalid, 4096, kImageAccess);
#ifdef _WIN32
    CHECK(!malformed && malformed.GetError() == std::errc::executable_format_error);
    CheckHeaderLimit(root / "pe32", IMAGE_NT_OPTIONAL_HDR32_MAGIC, sizeof(IMAGE_OPTIONAL_HEADER32));
    CheckHeaderLimit(root / "pe32-plus", IMAGE_NT_OPTIONAL_HDR64_MAGIC,
                     sizeof(IMAGE_OPTIONAL_HEADER64));
    CheckNativeImage(ExecutablePath(argvZero));
#else
    static_cast<void>(argvZero);
    CHECK(!malformed && malformed.GetError() == std::errc::operation_not_supported);
    auto opened = File::Open(invalid);
    CHECK(opened);
    const auto adopted = MappedFile::Map(std::move(opened).GetValue(), 4096, kImageAccess);
    CHECK(!adopted && adopted.GetError() == std::errc::operation_not_supported);
    const auto missing = MappedFile::Open(root / "missing", 4096, kImageAccess);
    CHECK(!missing && missing.GetError() == std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::Common::Tests
