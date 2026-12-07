/**
 * @file test-memory.cc
 * @brief Exercises Common's memory contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/memory/byte-reader.h"
#include "../../../../common/memory/byte-writer.h"
#include "../../../../common/memory/endian.h"
#include "../../../../common/memory/shared-bytes.h"
#include "../../../../common/memory/virtual-memory.h"

#include <array>
#include <cstdint>
#include <span>

namespace XOS::Common::Tests {

/**
 * @brief Check unaligned endian decoding.
 */
void TestMemory() {
    // Deliberately unaligned inputs must decode in either explicit byte order.
    constexpr std::array<std::uint8_t, 5> kBytes{0xff, 0x00, 0x00, 0x80, 0x3f};
    const auto                            bytes = std::span{kBytes}.subspan(1);
    CHECK(XOS::Common::ReadLittleEndian<float>(bytes) == 1.0f);
    CHECK(XOS::Common::ReadBigEndian<std::uint16_t>(bytes.subspan(2)) == 0x803f);
    CHECK(XOS::Common::ReadLittleEndian<std::int8_t>(kBytes) == -1);
    CHECK(!XOS::Common::ReadLittleEndian<std::uint64_t>(kBytes));
    // Bounded writes and reads preserve their cursor on failure.
    std::array<std::uint8_t, 6> buffer{};
    ByteWriter                  writer(buffer);
    CHECK(writer.WriteBig(std::uint16_t{0x1020}) && writer.WriteLittle(1.25f));
    CHECK(!writer.WriteBig(std::uint16_t{0x9999}) && writer.Size() == buffer.size());
    ByteReader reader(writer.Written());
    CHECK(reader.ReadBig<std::uint16_t>() == 0x1020);
    CHECK(!reader.ReadBig<std::uint64_t>() && reader.Offset() == 2);
    CHECK(reader.ReadLittle<float>() == 1.25f && reader.Remaining().empty());
    CHECK(reader.Seek(1) && reader.Peek(1)->data() == buffer.data() + 1);
    CHECK(!reader.Skip(buffer.size()) && reader.Offset() == 1);

    // Shared slices retain bytes after the original owner is released.
    std::vector<std::uint8_t> raw{1, 2, 3};
    const auto*               original = raw.data();
    auto                      owner    = SharedBytes::Take(std::move(raw));
    const auto                slice    = owner.Slice(1, 2);
    CHECK(slice && slice->Bytes().data() == original + 1);
    owner = {};
    CHECK(slice->Bytes()[0] == 2 && !slice->Slice(1, 2));

    // Page protection changes the writable API without changing readable contents.
    const auto page = VirtualMemory::PageSize();
    CHECK(page > 0 && !VirtualMemory::Allocate(0));
    auto allocation = VirtualMemory::Allocate(page + 1);
    CHECK(allocation && allocation.GetValue().Bytes().size() == page + 1);
    auto region = std::move(allocation).GetValue();
    CHECK(region.Bytes()[page] == 0 && allocation.GetValue().Bytes().empty());
    (*region.WritableBytes())[page] = 0x48;
    CHECK(
        !region.SetWritable(false) && !region.WritableBytes() && region.Bytes()[page] == 0x48);
    CHECK(!region.SetWritable(true) && region.WritableBytes());
    (*region.WritableBytes())[page] = 0x55;
    CHECK(region.Bytes()[page] == 0x55);
}

}  // namespace XOS::Common::Tests
