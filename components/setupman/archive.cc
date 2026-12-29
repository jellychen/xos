/**
 * @file archive.cc
 * @brief Streams application files into standalone or executable-prefixed ZIP archives.
 */

#include "package.h"

#include <array>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <memory>

#include <miniz.h>

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Stream miniz output into an already opened native path.
 * @param context Borrowed output stream.
 * @param offset Absolute position including any executable prefix.
 * @param data Bytes provided by miniz.
 * @param size Requested byte count.
 * @return Byte count written, or zero on failure.
 */
size_t WriteBlock(void* context, mz_uint64 offset, const void* data, size_t size) {
    /*
     * The writer borrows this binary stream for the duration of compression.
     */
    auto& file = *static_cast<std::fstream*>(context);
    file.seekp(static_cast<std::streamoff>(offset));
    file.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    return file ? size : 0;
}

/**
 * @brief Compress a regular file without loading its entire contents into memory.
 * @param zip Active writer.
 * @param entry Member with its native source path.
 * @throws std::exception On read or compression failure.
 */
void AddFile(mz_zip_archive& zip, const Entry& entry) {
    /*
     * miniz's filename API uses the active ANSI code page on some Windows builds.
     */
#if defined(_WIN32)
    auto* handle = _wfopen(entry.source_.c_str(), L"rb");
#else
    auto* handle = std::fopen(entry.source_.c_str(), "rb");
#endif
    const std::unique_ptr<FILE, decltype(&std::fclose)> input(handle, &std::fclose);

    /*
     * An omitted timestamp produces an invalid month and day in some ZIP readers.
     */
    const auto timestamp = std::time(nullptr);
    Require(
        input &&
            mz_zip_writer_add_cfile(
                &zip,
                entry.name_.c_str(),
                input.get(),
                fs::file_size(entry.source_),
                &timestamp,
                nullptr,
                0,
                6,
                nullptr,
                0,
                nullptr,
                0) &&
            !std::ferror(input.get()),
        "Cannot compress " + entry.name_);
}

/**
 * @brief Publish Unix permissions in the central directory for macOS extractors.
 * @param file Finalized ZIP opened for random access.
 * @param offset First central directory record.
 * @param files Ordered entries matching miniz's insertion order.
 * @throws std::exception If a record is truncated or invalid.
 */
void SetModes(std::fstream& file, std::streamoff offset, const std::vector<Entry>& files) {
    /*
     * miniz has no mode setter. The creator OS and external attributes are fixed
     * fields in each central header, including for ZIP64 archives.
     */
    for (const auto& entry : files) {
        std::array<unsigned char, 46> header{};
        file.seekg(offset);
        file.read(reinterpret_cast<char*>(header.data()), header.size());
        Require(
            file.good() && header[0] == 'P' && header[1] == 'K' && header[2] == 1 && header[3] == 2,
            "Malformed ZIP directory");

        /*
         * Store the Unix creator id and type bits as well as the DOS directory flag.
         */
        const bool     directory = entry.name_.ends_with('/');
        const unsigned mode      = directory ? 0040755 : (entry.executable_ ? 0100755 : 0100644);
        header[5]                = 3;
        header[38]               = directory ? 16 : 0;
        header[40]               = static_cast<unsigned char>(mode);
        header[41]               = static_cast<unsigned char>(mode >> 8);
        file.seekp(offset);
        file.write(reinterpret_cast<const char*>(header.data()), header.size());

        /*
         * Skip the filename, optional extra fields and comment.
         */
        offset += header.size();
        for (const int index : {28, 30, 32}) {
            offset += header[index] + 256 * header[index + 1];
        }
    }
}

}

/**
 * @brief Preserve a pre-existing executable prefix and stream the compressed payload.
 * @param file Staged archive path.
 * @param files Validated members.
 * @throws std::exception If compression or finalization fails.
 */
void WriteZip(const fs::path& file, const std::vector<Entry>& files) {
    /*
     * An empty prefix produces a standalone ZIP. Only the staged template has data.
     */
    const auto   prefix = fs::exists(file) ? fs::file_size(file) : 0;
    std::fstream output(
        file,
        std::ios::binary | std::ios::in | std::ios::out |
            (prefix ? std::ios::ate : std::ios::trunc));
    Require(output.good(), "Cannot open staged archive");

    /*
     * All ZIP offsets are absolute so standard readers also understand the installer.
     */
    mz_zip_archive zip{};
    zip.m_pIO_opaque = &output;
    zip.m_pWrite     = WriteBlock;
    Require(mz_zip_writer_init(&zip, prefix), "Cannot initialize ZIP writer");
    const std::unique_ptr<mz_zip_archive, decltype(&mz_zip_writer_end)> owner(
        &zip, &mz_zip_writer_end);
    for (const auto& entry : files) {
        Require(
            entry.name_.size() < MZ_ZIP_MAX_ARCHIVE_FILENAME_SIZE,
            "Archive path too long: " + entry.name_);
        if (entry.name_.ends_with('/')) {
            Require(
                mz_zip_writer_add_mem(&zip, entry.name_.c_str(), "", 0, 0), "Cannot add directory");
        } else {
            AddFile(zip, entry);
        }
    }

    /*
     * Capture the directory offset before miniz appends the final records.
     */
    const auto directory = zip.m_archive_size;
    Require(mz_zip_writer_finalize_archive(&zip), "Cannot finalize ZIP");
    if (!prefix) {
        SetModes(output, static_cast<std::streamoff>(directory), files);
    }
    output.close();
    Require(output.good(), "Cannot close ZIP");
}

}
