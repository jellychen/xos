/**
 * @file media.cc
 * @brief Import real media into a fresh shared volume and export the closed library.
 */

#include "workspace-fixture.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <fcntl.h>

namespace {

using namespace XOS::Strata;
using Path  = std::filesystem::path;
using Bytes = std::vector<unsigned char>;

/**
 * @brief Stop on any partial result instead of measuring a truncated library.
 * @param valid Outcome of the guarded operation.
 * @param line Caller location for failure reports.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "media line %d errno %d\n", line, errno);
        std::exit(1);
    }
}

#define MEDIA_CHECK(expr) Check((expr), __LINE__)

/**
 * @brief Stream the exact source through a single copy-on-write revision per file.
 * @param volume Enclosing group transaction.
 * @param source Private staged input.
 * @param buffer Reusable transfer storage.
 */
void ImportFile(Volume& volume, const Path& source, Bytes& buffer) {
    const int fd = volume.Open("/" + source.filename().string(), O_CREAT | O_EXCL | O_WRONLY);
    MEDIA_CHECK(fd >= 0);
    auto* input = std::fopen(source.c_str(), "rb");
    MEDIA_CHECK(input);
    MEDIA_CHECK(volume.Edit(fd, [&](FileEdit& edit) {
        std::int64_t position = 0;
        while (const auto size = std::fread(buffer.data(), 1, buffer.size(), input)) {
            const auto length = static_cast<std::int64_t>(size);
            MEDIA_CHECK(edit.Pwrite(buffer.data(), size, position) == length);
            position += length;
        }
        MEDIA_CHECK(position > 0 && std::feof(input) && !std::ferror(input));
        return 0;
    }) == 0);
    MEDIA_CHECK(!std::fclose(input) && volume.Close(fd) == 0);
}

/**
 * @brief Bound group sizes while allowing a large video to use its own transaction.
 * @param volume Fresh empty workspace.
 * @param root Flat staged source directory.
 * @param buffer One shared transfer buffer.
 */
void Import(Volume& volume, const Path& root, Bytes& buffer) {
    std::vector<Path> names;
    std::error_code   error;
    for (const auto& entry : std::filesystem::directory_iterator(root, error)) {
        MEDIA_CHECK(!error && entry.is_regular_file(error) && !error);
        names.push_back(entry.path());
    }
    MEDIA_CHECK(!error && !names.empty());
    std::ranges::sort(names);
    for (std::size_t first = 0; first < names.size();) {
        auto           last  = first;
        std::uintmax_t total = 0;
        while (last < names.size() && last - first < 256) {
            const auto size = std::filesystem::file_size(names[last], error);
            MEDIA_CHECK(!error && size);
            if (last > first && total + size > (32U << 20)) {
                break;
            }
            total += size;
            ++last;
        }
        MEDIA_CHECK(volume.Batch([&](Volume& batch) {
            for (auto i = first; i < last; ++i) {
                ImportFile(batch, names[i], buffer);
            }
            return 0;
        }) == 0);
        first = last;
    }
    std::int64_t version = 0;
    MEDIA_CHECK(volume.CreateSnapshot(version) == 0 && version > 0 && volume.Flush() == 0);
}

/**
 * @brief Export to a new host directory for independent hash verification.
 * @param volume Reopened workspace.
 * @param root Fresh export target.
 * @param buffer Transfer storage shared by every file.
 */
void Export(Volume& volume, const Path& root, Bytes& buffer) {
    std::error_code error;
    MEDIA_CHECK(std::filesystem::create_directory(root, error) && !error);
    std::vector<std::string> names;
    MEDIA_CHECK(volume.Readdir("/", names) == 0 && !names.empty());
    for (const auto& name : names) {
        MEDIA_CHECK(name.starts_with('m') && name.find('/') == std::string::npos);
        const int fd = volume.Open("/" + name, O_RDONLY);
        MEDIA_CHECK(fd >= 0);
        auto* output = std::fopen((root / name).c_str(), "wb");
        MEDIA_CHECK(output);
        for (;;) {
            const auto count = volume.Read(fd, buffer.data(), buffer.size());
            MEDIA_CHECK(count >= 0);
            if (!count) {
                break;
            }
            const auto size = static_cast<std::size_t>(count);
            MEDIA_CHECK(std::fwrite(buffer.data(), 1, size, output) == size);
        }
        MEDIA_CHECK(!std::fclose(output) && volume.Close(fd) == 0);
    }
}

}

/**
 * @brief Run one side of an end-to-end media library round trip.
 * @param argc Program and three mandatory arguments.
 * @param argv Operation, volume path and directory.
 * @return Zero after a clean close.
 */
int main(int argc, char** argv) {
    MEDIA_CHECK(argc == 4);
    const std::string_view mode(argv[1]);
    const bool             create = mode == "import";
    MEDIA_CHECK(create || mode == "export" || mode == "usage");
    WorkspaceFixture session;
    Volume           volume;
    MEDIA_CHECK(session.Attach(volume, argv[2], Options{}, create));
    Bytes buffer(1 << 20);
    if (create) {
        Import(volume, argv[3], buffer);
    } else if (mode == "export") {
        Export(volume, argv[3], buffer);
    } else {
        Space space;
        MEDIA_CHECK(volume.Usage(space) == 0);
        std::printf(
            "%lld %lld %lld %lld\n",
            static_cast<long long>(space.payload_),
            static_cast<long long>(space.metadata_pages_),
            static_cast<long long>(space.metadata_log_),
            static_cast<long long>(space.reusable_));
    }
    MEDIA_CHECK(session.Detach(volume));
    return 0;
}
