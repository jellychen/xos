/**
 * @file debian.cc
 * @brief Writes Debian binary packages without requiring dpkg on the build host.
 */

#include "package.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <memory>

#include <miniz.h>

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Flush a compressed block into the enclosing ar member.
 * @param bytes Borrowed compressed bytes.
 * @param size Block length in bytes.
 * @param context Destination output stream.
 * @return True when all bytes were written.
 */
mz_bool PutBlock(const void* bytes, int size, void* context) {
    /*
     * The stream stays owned by the surrounding ar writer.
     */
    auto& output = *static_cast<std::ofstream*>(context);
    output.write(static_cast<const char*>(bytes), size);
    return output.good();
}

/**
 * @brief Stream one gzip member into a Debian archive with a bounded working set.
 */
class Gzip final {
public:

    /**
     * @brief Begin a raw deflate stream following a gzip header.
     * @param output Borrowed stream that outlives this compressor.
     * @throws std::exception On compression initialization failure.
     */
    explicit Gzip(std::ofstream& output) : output_(output) {
        output_.write("\x1f\x8b\x08\0\0\0\0\0\0\x03", 10);
        Require(
            tdefl_init(state_.get(), PutBlock, &output_, TDEFL_DEFAULT_MAX_PROBES) ==
                TDEFL_STATUS_OKAY,
            "Cannot start gzip");
    }

    /**
     * @brief Compress one uncompressed tar fragment.
     * @param bytes Borrowed data consumed before return.
     * @throws std::runtime_error On compression or output failure.
     */
    void Append(std::string_view bytes) {
        crc_ = static_cast<std::uint32_t>(
            mz_crc32(crc_, reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()));
        size_ += static_cast<std::uint32_t>(bytes.size());
        Require(
            tdefl_compress_buffer(state_.get(), bytes.data(), bytes.size(), TDEFL_NO_FLUSH) ==
                TDEFL_STATUS_OKAY,
            "Cannot compress tar");
    }

    /**
     * @brief Terminate tar and emit the gzip integrity trailer once.
     * @throws std::runtime_error On compression or output failure.
     */
    void Finish() {
        Append(std::string(1024, '\0'));
        Require(
            tdefl_compress_buffer(state_.get(), nullptr, 0, TDEFL_FINISH) == TDEFL_STATUS_DONE,
            "Cannot finish gzip");

        /*
         * Both gzip trailer fields use little endian modulo 2^32.
         */
        for (auto value : {crc_, size_}) {
            for (int shift = 0; shift < 32; shift += 8) {
                output_.put(static_cast<char>(value >> shift));
            }
        }
        Require(output_.good(), "Cannot write gzip trailer");
    }

private:

    /**
     * @brief Borrowed ar stream and heap-owned deflate dictionary.
     */
    std::ofstream&                    output_;
    std::unique_ptr<tdefl_compressor> state_ = std::make_unique<tdefl_compressor>();

    /**
     * @brief Rolling CRC and uncompressed byte count for the gzip trailer.
     */
    std::uint32_t crc_  = 0;
    std::uint32_t size_ = 0;
};

/**
 * @brief Write a POSIX ustar header with root ownership and deterministic timestamps.
 * @param gzip Open tar destination.
 * @param name Member name, optionally preceded by a GNU long name record.
 * @param size Data byte count.
 * @param type Regular file, directory or GNU long name marker.
 * @param executable Include execute permission for all readers.
 * @throws std::exception For oversized members or write failures.
 */
void Header(Gzip& gzip, std::string_view name, std::uintmax_t size, char type, bool executable) {
    /*
     * Octal size must fit eleven digits plus a terminator. The checksum field is
     * treated as spaces until all other fields have been initialized.
     */
    Require(size < (1ULL << 33), "Tar member exceeds 8 GiB");
    std::string block(512, '\0');
    block.replace(0, std::min<size_t>(name.size(), 100), name.substr(0, 100));
    std::snprintf(block.data() + 100, 8, "%07o", executable ? 0755 : 0644);
    std::snprintf(block.data() + 108, 8, "%07o", 0);
    std::snprintf(block.data() + 116, 8, "%07o", 0);
    std::snprintf(block.data() + 124, 12, "%011llo", static_cast<unsigned long long>(size));
    std::snprintf(block.data() + 136, 12, "%011o", 0);
    block.replace(148, 8, 8, ' ');
    block[156] = type;
    block.replace(257, 5, "ustar");
    block.replace(263, 2, "00");

    /*
     * Sum unsigned bytes so UTF-8 names have the same checksum on all targets.
     */
    unsigned checksum = 0;
    for (unsigned char byte : block) {
        checksum += byte;
    }
    std::snprintf(block.data() + 148, 7, "%06o", checksum);
    gzip.Append(block);
}

/**
 * @brief Stream one archive member with its 512-byte padding.
 * @param gzip Active compressor.
 * @param entry Directory or file record.
 * @throws std::exception On invalid size, changed input or write failure.
 */
void AddMember(Gzip& gzip, const Entry& entry) {
    /*
     * Debian archive paths start at the package root.
     */
    const auto name = "./" + entry.name_;
    if (name.size() > 100) {
        /*
         * A GNU long name record carries the full UTF-8 path including its terminator.
         */
        Header(gzip, "././@LongLink", name.size() + 1, 'L', false);
        gzip.Append(name);
        gzip.Append(std::string(512 - name.size() % 512, '\0'));
    }
    if (name.ends_with('/')) {
        Header(gzip, name, 0, '5', true);
        return;
    }

    const auto size = fs::file_size(entry.source_);
    Header(gzip, name, size, '0', entry.executable_);

    /*
     * Require every byte promised by the header, even if the source changes mid-build.
     */
    std::ifstream input(entry.source_, std::ios::binary);
    input.exceptions(std::ios::badbit | std::ios::failbit);
    std::array<char, 65536> buffer;
    for (auto remaining = size; remaining > 0;) {
        const auto count = static_cast<size_t>(std::min<std::uintmax_t>(remaining, buffer.size()));
        input.read(buffer.data(), count);
        gzip.Append({buffer.data(), count});
        remaining -= count;
    }
    if (size % 512) {
        gzip.Append(std::string(512 - size % 512, '\0'));
    }
}

/**
 * @brief Frame a gzip tar stream as one even-aligned ar member.
 * @param output Seekable Debian archive.
 * @param name Short ar member name.
 * @param files Ordered tar entries.
 * @throws std::exception On size overflow or compressor failure.
 */
void AddTar(std::ofstream& output, const char* name, const std::vector<Entry>& files) {
    /*
     * Reserve the fixed header. The compressed size is known only after finishing.
     */
    const auto start = output.tellp();
    output << std::string(60, ' ');
    Gzip gzip(output);
    for (const auto& file : files) {
        AddMember(gzip, file);
    }
    gzip.Finish();

    /*
     * Backpatch only the 60-byte ar header, leaving the compressed stream intact.
     */
    const auto           end  = output.tellp();
    const auto           size = static_cast<long long>(end - start) - 60;
    std::array<char, 61> header{};
    Require(
        std::snprintf(
            header.data(),
            header.size(),
            "%-16s%-12d%-6d%-6d%-8s%-10lld\x60\n",
            name,
            0,
            0,
            0,
            "100644",
            size) == 60,
        "Debian member too large");
    output.seekp(start);
    output.write(header.data(), 60);
    output.seekp(end);
    if (size % 2) {
        output.put('\n');
    }
}

}

/**
 * @brief Package an application below /opt and register its desktop entry.
 * @param package Validated files and target metadata.
 * @throws std::exception On unsupported launcher characters, compression or I/O failure.
 */
void BuildDebian(Package& package) {
    /*
     * The desktop command is a single quoted argument. Reject field codes and
     * characters that would require additional desktop-entry escaping.
     */
    Require(
        package.entry_.find_first_of("\"$%\x60") == std::string::npos,
        "Unsupported Linux entry character");

    /*
     * Keep generated metadata outside the source and separate from the payload.
     */
    const auto  control = package.stage_ / "control";
    const auto  desktop = package.stage_ / "launcher.desktop";
    const auto& id      = package.id_;
    WriteText(
        control,
        "Package: " + id + "\nVersion: " + package.version_ +
            "\nArchitecture: " + package.architecture_ + "\nMaintainer: " + package.maintainer_ +
            "\nDescription: " + package.name_ + "\n");
    WriteText(
        desktop,
        "[Desktop Entry]\nType=Application\nName=" + package.name_ + "\nExec=\"/opt/" + id + "/" +
            package.entry_ + "\"\nTerminal=false\nCategories=Utility;\n" +
            (package.icon_.empty() ? "" : "Icon=" + id + "\n"));
    /*
     * Explicit directory members let dpkg track ownership of the application root.
     */
    package.files_.insert(package.files_.begin(), Entry{"opt/" + id + "/", {}, true});
    package.files_.push_back({"usr/share/applications/" + id + ".desktop", desktop});
    if (!package.icon_.empty()) {
        package.files_.push_back({"usr/share/pixmaps/" + id + ".png", package.icon_});
    }

    /*
     * Debian mandates this member order and a newline-terminated format version.
     */
    std::ofstream output(package.artifact_, std::ios::binary);
    output << "!<arch>\ndebian-binary   0           0     0     100644  4         \x60\n2.0\n";
    AddTar(
        output,
        "control.tar.gz",
        {
            {"control", control}
    });
    AddTar(output, "data.tar.gz", package.files_);
    output.close();
    Require(output.good(), "Cannot write Debian package");
}

}
