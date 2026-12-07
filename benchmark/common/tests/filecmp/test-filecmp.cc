/**
 * @file test-filecmp.cc
 * @brief Checks shallow and byte comparisons, cache invalidation and directory reports.
 */

#include "../../../../common/files/filecmp/filecmp.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"

#include <chrono>
#include <sstream>

namespace XOS::Common::Tests {

/**
 * @brief Compare files and directory groups in a disposable fixture.
 */
void TestFileCmp() {
    using namespace XOS::Common::FileCmp;
    const auto parent = TemporaryDirectory::Create();
    CHECK(parent);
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
