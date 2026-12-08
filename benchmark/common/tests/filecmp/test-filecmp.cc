/**
 * @file test-filecmp.cc
 * @brief Checks shallow and byte comparisons, cache invalidation and directory reports.
 */

#include "../../../../common/files/filecmp/filecmp.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/file.h"
#include "../../../../common/files/mapped-file.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"

#include <chrono>
#include <exception>
#include <new>
#include <span>
#include <sstream>
#include <streambuf>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Accept one directory report and fail as soon as a child report begins.
 */
class LimitedReportBuffer final : public std::streambuf {
public:

    /**
     * @brief Install the caller's bounded destination.
     * @param output Writable buffer that outlives this stream buffer.
     * @param failure Exception to raise at the byte limit, or empty for a short write.
     */
    explicit LimitedReportBuffer(std::span<char> output, std::exception_ptr failure = {})
        : failure_(std::move(failure)) {
        if (!output.empty()) {
            setp(output.data(), output.data() + output.size());
        }
    }

protected:

    /**
     * @brief Reject further output at the byte limit.
     * @return End-of-file status if the stream device does not throw.
     */
    int_type overflow(int_type) override {
        if (failure_) {
            std::rethrow_exception(failure_);
        }
        return traits_type::eof();
    }

private:

    const std::exception_ptr failure_;  ///< Optional simulated device exception.
};

/**
 * @brief Check the error code when a stream throws between reports.
 * @param directory Comparison with at least one common subdirectory.
 */
void CheckClosureWriteFailure(const FileCmp::DirCmp& directory) {
    std::ostringstream root;
    CHECK(!directory.Report(root));
    std::vector<char> storage(root.str().size());
    for (const auto& failure : {std::exception_ptr{}, std::make_exception_ptr(42)}) {
        LimitedReportBuffer empty({}, failure);
        std::ostream        rootStream(&empty);
        rootStream.exceptions(std::ios::badbit | std::ios::failbit);
        CHECK(directory.Report(rootStream) == std::errc::io_error);
        for (const auto report :
             {&FileCmp::DirCmp::ReportPartialClosure, &FileCmp::DirCmp::ReportFullClosure}) {
            LimitedReportBuffer buffer(storage, failure);
            std::ostream        stream(&buffer);
            stream.exceptions(std::ios::badbit | std::ios::failbit);
            CHECK((directory.*report)(stream) == std::errc::io_error);
        }
    }
    LimitedReportBuffer exhausted({}, std::make_exception_ptr(std::bad_alloc{}));
    std::ostream        stream(&exhausted);
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    bool allocationThrew = false;
    try {
        static_cast<void>(directory.Report(stream));
    } catch (const std::bad_alloc&) {
        allocationThrew = true;
    }
    CHECK(allocationThrew);
}

#ifdef _WIN32
/**
 * @brief Check folded names and preserve exact matches on case-sensitive volumes.
 * @param root Disposable test directory.
 */
void CheckWindowsNameMatching(const std::filesystem::path& root) {
    const auto left  = root / "case-left";
    const auto right = root / "case-right";
    CHECK(std::filesystem::create_directory(left) && std::filesystem::create_directory(right));
    const std::array<std::uint8_t, 1> upper{1}, lower{2};
    CHECK(WriteFileAtomically(left / "Name", upper) && WriteFileAtomically(right / "name", upper));
    FileCmp::DirOptions options;
    options.shallow_  = false;
    const auto folded = FileCmp::DirCmp::Create(left, right, options);
    CHECK(
        folded &&
        folded.GetValue().CompareFiles().match_ == (std::vector<std::filesystem::path>{"Name"}));

    // Case-sensitive directories can contain both names at the same time.
    if (Path::Exists(left / "name") || Path::Exists(right / "Name")) {
        return;
    }
    CHECK(
        WriteFileAtomically(left / "name", lower) && WriteFileAtomically(right / "name", lower) &&
        WriteFileAtomically(right / "Name", upper));
    const auto exact = FileCmp::DirCmp::Create(left, right, options);
    CHECK(exact);
    CHECK(
        exact.GetValue().CompareFiles().match_ ==
        (std::vector<std::filesystem::path>{"Name", "name"}));
    CHECK(
        exact.GetValue().Lists().left_only_.empty() &&
        exact.GetValue().Lists().right_only_.empty());
}
#endif

/**
 * @brief Read new content after an in-place rewrite that preserves the modification time.
 * @param root Disposable test directory.
 */
void CheckSameTimestampRewrite(const std::filesystem::path& root) {
    const auto                        left  = root / "rewrite-left";
    const auto                        right = root / "rewrite-right";
    const std::array<std::uint8_t, 4> a{1, 0, 3, 4}, b{8, 0, 3, 4};
    CHECK(WriteFileAtomically(left, a) && WriteFileAtomically(right, a));
    const auto stamp = std::filesystem::last_write_time(right);
    std::filesystem::last_write_time(left, stamp);
    const auto equal = FileCmp::Cmp(left, right, false);
    CHECK(equal && equal.GetValue());
    auto writable = File::Open(right, {FileAccess::WRITE});
    CHECK(writable);
    CHECK(writable.GetValue().WriteBestEffort(b).bytes_ == b.size());
    CHECK(!writable.GetValue().Close());
    std::filesystem::last_write_time(right, stamp);
    const auto shallow = FileCmp::Cmp(left, right);
    CHECK(shallow && shallow.GetValue());
    const auto different = FileCmp::Cmp(left, right, false);
    CHECK(different && !different.GetValue());
}

#ifndef _WIN32
/**
 * @brief A deep comparison reads new bytes after a mapped page is already dirty.
 * @param root Disposable test directory.
 */
void CheckMappedWrite(const std::filesystem::path& root) {
    const auto                        left  = root / "mapped-left";
    const auto                        right = root / "mapped-right";
    const std::array<std::uint8_t, 4> expected{8, 0, 3, 4}, original{1, 0, 3, 4};
    CHECK(WriteFileAtomically(left, expected) && WriteFileAtomically(right, original));
    auto mapping = MappedFile::Open(right, original.size(), MappedFile::Access::READ_WRITE);
    CHECK(mapping);
    auto bytes       = mapping.GetValue().WritableBytes();
    bytes[0]         = expected[0];
    const auto equal = FileCmp::Cmp(left, right, false);
    CHECK(equal && equal.GetValue());
    bytes[0]             = original[0];
    const auto different = FileCmp::Cmp(left, right, false);
    CHECK(different && !different.GetValue());
}
#endif

}  // namespace

/**
 * @brief Compare files and directory groups in a disposable fixture.
 */
void TestFileCmp() {
    using namespace XOS::Common::FileCmp;
    const auto parent = TemporaryDirectory::Create();
    CHECK(parent);
    CheckSameTimestampRewrite(parent.GetValue().Path());
#ifndef _WIN32
    CheckMappedWrite(parent.GetValue().Path());
#else
    CheckWindowsNameMatching(parent.GetValue().Path());
#endif
    const auto left  = parent.GetValue().Path() / "left";
    const auto right = parent.GetValue().Path() / "right";
    std::filesystem::create_directories(left / "sub");
    std::filesystem::create_directories(right / "sub");
    std::filesystem::create_directory(right / "type");
    const std::array<std::uint8_t, 4> a{1, 0, 3, 4}, b{8, 0, 3, 4};
    CHECK(WriteFileAtomically(left / "same", a) && WriteFileAtomically(right / "same", a));
    CHECK(WriteFileAtomically(left / "diff", a) && WriteFileAtomically(right / "diff", b));
    CHECK(WriteFileAtomically(left / "left-only", a));
    CHECK(WriteFileAtomically(right / "right-only", b));
    CHECK(WriteFileAtomically(left / "type", a));
    CHECK(WriteFileAtomically(left / "sub" / "child", a));
    CHECK(WriteFileAtomically(right / "sub" / "child", b));
    CHECK(WriteFileAtomically(left / ".git", a));
    const auto stamp = std::filesystem::file_time_type::clock::now() - std::chrono::hours(1);
    std::filesystem::last_write_time(left / "diff", stamp);
    std::filesystem::last_write_time(right / "diff", stamp);
    CHECK(Cmp(left / "diff", right / "diff").GetValue());
    CHECK(!Cmp(left / "diff", right / "diff", false).GetValue());
    CHECK(Cmp(left / "same", right / "same", false).GetValue());
    CHECK(!Cmp(left, right, false).GetValue() && !Cmp(left / "missing", right / "same"));

    const auto batch = CmpFiles(left, right, {"same", "diff", "missing"}, false);
    CHECK(
        batch && batch.GetValue().match_.size() == 1 && batch.GetValue().mismatch_.size() == 1 &&
        batch.GetValue().errors_.size() == 1);

    DirOptions options;
    options.shallow_   = false;
    const auto compare = DirCmp::Create(left, right, options);
    CHECK(compare);
    const auto& directory = compare.GetValue();
    CHECK(directory.Lists().left_only_ == (std::vector<std::filesystem::path>{"left-only"}));
    CHECK(directory.Lists().right_only_ == (std::vector<std::filesystem::path>{"right-only"}));
    CHECK(directory.Lists().common_funny_ == (std::vector<std::filesystem::path>{"type"}));
    CHECK(directory.Lists().common_dirs_ == (std::vector<std::filesystem::path>{"sub"}));
    CHECK(directory.CompareFiles().mismatch_ == (std::vector<std::filesystem::path>{"diff"}));
    const auto children = directory.Subdirectories();
    CHECK(children && children.GetValue().at("sub").CompareFiles().mismatch_.size() == 1);
    std::ostringstream output;
    CHECK(!directory.ReportFullClosure(output));
    CHECK(output.str().find("Differing files: [\"child\"]") != std::string::npos);
    CheckClosureWriteFailure(directory);

    CHECK(WriteFileAtomically(right / "diff", a));
    CHECK(Cmp(left / "diff", right / "diff", false).GetValue());
    ClearCache();
    CHECK(Cmp(left / "diff", right / "diff", false).GetValue());
#ifndef _WIN32
    std::filesystem::create_directory_symlink(".", left / "cycle");
    std::filesystem::create_directory_symlink(".", right / "cycle");
    const auto cycled = DirCmp::Create(left, right, options);
    CHECK(
        cycled &&
        cycled.GetValue().ReportFullClosure(output) == std::errc::too_many_symbolic_link_levels);
#endif
}

}  // namespace XOS::Common::Tests
