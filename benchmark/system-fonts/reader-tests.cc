/**
 * @file reader-tests.cc
 * @brief Checks localized names, collection indexing and rejection of malformed metadata.
 */

#include "../../components/system-fonts/platform/files.h"
#include "../../components/system-fonts/system-fonts.h"

#include <array>
#include <chrono>
#include <fstream>
#include <utility>

namespace {

namespace fs    = std::filesystem;
namespace Fonts = XOS::SystemFonts;

/**
 * @brief Fixed space for a test collection containing only name tables.
 */
using Buffer = std::array<unsigned char, 1024>;

/**
 * @brief Writes a big-endian fixture value.
 * @param bytes Collection storage.
 * @param offset Absolute position of the two bytes.
 * @param value Unsigned record value.
 */
void Write16(Buffer& bytes, std::size_t offset, std::size_t value) noexcept {
    bytes[offset]     = static_cast<unsigned char>(value >> 8);
    bytes[offset + 1] = static_cast<unsigned char>(value);
}

/**
 * @brief Writes one directory and its UTF-16BE records.
 * @param bytes Collection storage with room for the record block.
 * @param offset File-relative face start.
 * @param bold Selects a bold face before the preferred regular member.
 */
void WriteFace(Buffer& bytes, std::size_t offset, bool bold) noexcept {
    /*
     * The legacy and preferred family names differ. A translated name exercises a surrogate pair.
     */
    using Record           = std::pair<unsigned, std::u16string_view>;
    const Record records[] = {
        { 1,                                 u"Legacy"},
        { 2,               bold ? u"Bold" : u"Regular"},
        { 4, bold ? u"Sample Bold" : u"Sample Regular"},
        { 6, bold ? u"Sample-Bold" : u"Sample-Regular"},
        {16,                                 u"Sample"},
        {16,                 u"\u6d4b\u8bd5\U00020000"},
    };

    /*
     * A single directory entry points to a name table using an absolute file offset.
     */
    const auto table   = offset + 28;
    const auto storage = 6 + 12 * std::size(records);
    Write16(bytes, offset, 1);
    Write16(bytes, offset + 4, 1);
    Write16(bytes, offset + 12, 0x6e61);
    Write16(bytes, offset + 14, 0x6d65);
    Write16(bytes, offset + 22, table);
    Write16(bytes, table + 2, std::size(records));
    Write16(bytes, table + 4, storage);

    /*
     * String offsets are relative to the table's shared string pool.
     */
    std::size_t size = 0;
    for (std::size_t i = 0; i < std::size(records); ++i) {
        /*
         * The last record uses the simplified Chinese language identifier.
         */
        const auto entry      = table + 6 + 12 * i;
        const auto [id, text] = records[i];
        Write16(bytes, entry, 3);
        Write16(bytes, entry + 2, 10);
        Write16(bytes, entry + 4, i == 5 ? 0x0804 : 0x0409);
        Write16(bytes, entry + 6, id);
        Write16(bytes, entry + 8, 2 * text.size());
        Write16(bytes, entry + 10, size);
        for (const auto unit : text) {
            Write16(bytes, table + storage + size, unit);
            size += 2;
        }
    }
    Write16(bytes, offset + 26, storage + size);
}

/**
 * @brief Creates a private test directory name shared with the fixture provider.
 * @return Borrowed path valid for the test process.
 * @throws std::exception If the temporary directory cannot be resolved.
 */
[[nodiscard]] const fs::path& GetRoot() {
    /*
     * Distinct runs must never reuse a previous test's files.
     */
    static const auto kRoot =
        fs::temp_directory_path() /
        ("font-test-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    return kRoot;
}

/**
 * @brief Verifies alias priorities, failed reads, valid paths and original member indices.
 * @return True when the controlled catalog has exactly the expected matches.
 * @throws std::bad_alloc If catalog construction fails.
 */
[[nodiscard]] bool CheckCatalog() {
    /*
     * The invalid member between the two valid records must leave a gap in face numbering.
     */
    const auto faces = Fonts::List();
    return faces.size() == 2 && faces[0].index_ == 0 && faces[1].index_ == 2 &&
           faces[1].family_ == "Sample" && Fonts::Find("SAMPLE") == &faces[1] &&
           Fonts::Find("Legacy") == &faces[1] &&
           Fonts::Find("\u6d4b\u8bd5\U00020000") == &faces[1] &&
           Fonts::Find("Sample Bold") == &faces[0] && Fonts::Find("sample-BOLD") == &faces[0] &&
           Fonts::GetPath("Fixture") == GetRoot() / "Fixture.TtC" &&
           Fonts::GetPath("fixture.ttc") == Fonts::GetPath("Sample") && !Fonts::Find("broken") &&
           !Fonts::Find("Sample Italic") && !Fonts::Find(std::string_view("Sample\0Bold", 11));
}

}

namespace XOS::SystemFonts::Detail {

/**
 * @brief Replaces native discovery for deterministic tests on hosts without fonts.
 * @return Controlled candidates including an unavailable path.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
Files Discover() {
    /*
     * Exercise the production scanner as well as a file removed before it can be opened.
     */
    Files files;
    Scan(files, GetRoot());
    files.insert(GetRoot() / "missing.ttf");
    return files;
}

}

/**
 * @brief Builds an isolated collection and removes it after checking the published catalog.
 * @return Zero on success or nonzero on a fixture or lookup failure.
 * @throws std::exception If temporary storage cannot be acquired.
 */
int main() {
    if (!fs::create_directory(GetRoot())) {
        return 1;
    }

    /*
     * The middle offset deliberately points beyond the end of the stream.
     */
    Buffer bytes{};
    Write16(bytes, 0, 0x7474);
    Write16(bytes, 2, 0x6366);
    Write16(bytes, 4, 1);
    Write16(bytes, 10, 3);
    Write16(bytes, 14, 32);
    Write16(bytes, 18, 2048);
    Write16(bytes, 22, 512);
    WriteFace(bytes, 32, true);
    WriteFace(bytes, 512, false);
    std::ofstream(GetRoot() / "Fixture.TtC", std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::ofstream(GetRoot() / "broken.ttf", std::ios::binary).write("ttcf", 4);

    /*
     * All streams must have been released by the time enumeration returns.
     */
    const bool passed = CheckCatalog();
    fs::remove_all(GetRoot());
    return passed ? 0 : 2;
}
