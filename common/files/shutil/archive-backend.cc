/**
 * @file archive-backend.cc
 * @brief Calls a native BSD archiver without invoking a shell.
 */

#include "archive-backend.h"
#include "../temporary-directory.h"
#include "../util.h"
#include "../../path/detail.h"
#include "../../process/process.h"
#include "../../thread/scoped-blocking-call.h"

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace XOS::Common::Shutil::Detail {
namespace {

namespace Fs = std::filesystem;

/**
 * @brief Start the native archiver and retain its success or failure.
 * @param tool Absolute archiver path.
 * @param arguments Borrowed command arguments, passed directly to the native process API.
 * @return Empty error on a zero exit status.
 */
std::error_code Run(const NativePath& tool, std::span<const std::string_view> arguments) {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    auto                     task = Process::Launch(tool, arguments);
    if (!task) {
        return task.GetError();
    }
    const auto status = task.GetValue().Wait();
    if (!status) {
        return status.GetError();
    }
    return status.GetValue().kind_ == Process::ExitKind::EXITED && status.GetValue().code_ == 0
               ? std::error_code{}
               : Error(std::errc::io_error);
}

/**
 * @brief Build an exact BSD tar exclusion for an output entry under the archive root.
 * @param output Absolute destination whose parent already exists.
 * @param source Absolute directory used as the archiver's working directory.
 * @return Anchored pattern, an empty pattern for an external output, or a path error.
 */
Path::PathResult<std::string> ArchiveOutputPattern(
    const NativePath& output,
    const NativePath& source) {
    using Pattern = Path::PathResult<std::string>;
    std::error_code error;
    // Resolve the parent rather than the leaf: rename replaces the output entry itself.
    auto relative = Fs::relative(output.parent_path(), source, error);
    if (error) {
        return Pattern::Failure(error);
    }
    if (relative.empty() || *relative.begin() == "..") {
        return Pattern::Success(std::string{});
    }
    relative /= output.filename();
    const auto  spelling = Path::Detail::EncodeNative(relative.lexically_normal());
    std::string pattern("^");
    for (char byte : spelling) {
#ifdef _WIN32
        if (byte == '\\') {
            byte = '/';
        }
#endif
        // Archive patterns are globs. Escape filename bytes and anchor both ends.
        if (std::string_view("\\*?[]$").find(byte) != std::string_view::npos) {
            pattern.push_back('\\');
        }
        pattern.push_back(byte);
    }
    pattern.push_back('$');
    return Pattern::Success(std::move(pattern));
}

/**
 * @brief Validate extracted entry types and refuse existing link components in the destination.
 * @param stage Private root containing the extracted files.
 * @param target Trusted output root.
 * @return Empty error for a regular data tree or a rejection error.
 */
std::error_code ValidateExtraction(const NativePath& stage, const NativePath& target) {
    std::error_code                  error;
    Fs::recursive_directory_iterator entry(stage, error);
    for (; !error && entry != Fs::recursive_directory_iterator(); entry.increment(error)) {
        const auto& path   = entry->path();
        const auto  status = entry->symlink_status(error);
        if (error) {
            break;
        }
        if ((!Fs::is_regular_file(status) && !Fs::is_directory(status)) || Path::IsJunction(path)) {
            return Error(std::errc::operation_not_supported);
        }
        const auto destination = target / path.lexically_relative(stage);
        if (Path::IsLink(destination) || Path::IsJunction(destination)) {
            return Error(std::errc::too_many_symbolic_link_levels);
        }
    }
    return error;
}

}  // namespace

/**
 * @brief Select a system or explicitly PATH-discovered BSD archiver.
 * @return Absolute executable path or an empty path on unsupported platforms.
 */
NativePath ArchiveTool() {
#if defined(__APPLE__) && !TARGET_OS_OSX
    return {};
#elif defined(_WIN32)
    std::wstring buffer(32768, L'\0');
    const auto   length = GetSystemDirectoryW(buffer.data(), static_cast<UINT>(buffer.size()));
    if (!length || length >= buffer.size()) {
        return {};
    }
    buffer.resize(length);
    auto path = NativePath(std::move(buffer)) / L"tar.exe";
    return Path::IsFile(path) ? std::move(path) : NativePath{};
#elif defined(__APPLE__)
    const NativePath path("/usr/bin/bsdtar");
    return Path::IsFile(path) ? path : NativePath{};
#elif defined(__FreeBSD__)
    const NativePath path("/usr/bin/tar");
    return Path::IsFile(path) ? path : NativePath{};
#else
    if (const auto tool = Which("bsdtar")) {
        std::error_code error;
        return Fs::absolute(*tool, error);
    }
    return {};
#endif
}

/**
 * @brief Identify standard ZIP and TAR codecs and canonical filename suffixes.
 * @return Static configuration for the native archive backend.
 */
std::span<const BuiltinArchive> BuiltinArchives() noexcept {
    static constexpr BuiltinArchive kFormats[]{
        {  "bztar", ".tar.bz2",           "-j", ".tbz2"},
        {  "gztar",  ".tar.gz",           "-z",  ".tgz"},
        {    "tar",     ".tar",             "",      ""},
        {  "xztar",  ".tar.xz",           "-J",  ".txz"},
        {    "zip",     ".zip", "--format=zip",      ""},
        {"zstdtar", ".tar.zst",       "--zstd", ".tzst"}
    };
    return kFormats;
}

/**
 * @brief Co-locate temporary output and atomically publish the completed archive.
 * @param format Built-in archive description.
 * @param name Output basename without its format extension.
 * @param root Source root directory.
 * @param base Relative archive member root.
 * @return Published absolute archive or an error.
 */
FileResult WriteBuiltinArchive(
    const BuiltinArchive& format,
    const NativePath&     name,
    const NativePath&     root,
    const NativePath&     base) {
    const auto tool = ArchiveTool();
    if (tool.empty()) {
        return FileResult::Failure(Error(std::errc::operation_not_supported));
    }
    if (base.has_root_path()) {
        return FileResult::Failure(Error(std::errc::invalid_argument));
    }
    for (const auto& part : base) {
        if (part == "..") {
            return FileResult::Failure(Error(std::errc::invalid_argument));
        }
    }
    std::error_code error;
    auto            output = Fs::absolute(name, error);
    if (error) {
        return FileResult::Failure(error);
    }
    output += Path::Detail::MakeNative(format.extension_);
    const auto source = Fs::absolute(root, error);
    if (error) {
        return FileResult::Failure(error);
    }
    Fs::create_directories(output.parent_path(), error);
    if (error) {
        return FileResult::Failure(error);
    }
    const auto omitOutput = ArchiveOutputPattern(output, source);
    if (!omitOutput) {
        return FileResult::Failure(omitOutput.GetError());
    }
    const auto stage = TemporaryDirectory::Create(output.parent_path());
    if (!stage) {
        return FileResult::Failure(stage.GetError());
    }
    const auto candidate  = stage.GetValue().Path() / "archive";
    const auto targetText = Path::Detail::EncodeNative(candidate);
    const auto rootText   = Path::Detail::EncodeNative(source);
    // A leading dot directory prevents the archiver from interpreting @filename as an archive.
    const auto item    = Path::Detail::EncodeNative(NativePath(".") / base);
    const auto exclude = Path::Detail::EncodeNative(stage.GetValue().Path().filename());
    std::vector<std::string_view> args{"-c", "--no-mac-metadata"};
#ifndef __APPLE__
    args.pop_back();
#endif
    if (!format.flag_.empty()) {
        args.push_back(format.flag_);
    }
    args.insert(args.end(), {"-f", targetText, "--exclude", exclude});
    if (!omitOutput.GetValue().empty()) {
        args.insert(args.end(), {"--exclude", omitOutput.GetValue()});
    }
    args.insert(args.end(), {"-C", rootText, "--", item});
    if ((error = Run(tool, args))) {
        return FileResult::Failure(error);
    }
    Fs::rename(candidate, output, error);
    return error ? FileResult::Failure(error) : FileResult::Success(std::move(output));
}

/**
 * @brief Use default BSD tar traversal protection in an isolated extraction directory.
 * @param filename Source archive.
 * @param target Trusted destination directory, which may be created.
 * @return Empty code on success or an archive error.
 */
std::error_code ReadBuiltinArchive(const NativePath& filename, const NativePath& target) {
    const auto tool = ArchiveTool();
    if (tool.empty()) {
        return Error(std::errc::operation_not_supported);
    }
    std::error_code error;
    const auto      absolute = Fs::absolute(filename, error);
    if (error) {
        return error;
    }
    auto destination = target;
    while (!destination.has_filename() && destination != destination.root_path()) {
        destination = destination.parent_path();
    }
    if (Path::IsLink(destination) || Path::IsJunction(destination)) {
        return Error(std::errc::too_many_symbolic_link_levels);
    }
    const auto stage = TemporaryDirectory::Create();
    if (!stage) {
        return stage.GetError();
    }
    const auto input   = Path::Detail::EncodeNative(absolute);
    const auto scratch = Path::Detail::EncodeNative(stage.GetValue().Path());
    // Avoid privileged ownership, ACLs, modes and filesystem flags from the archive.
    const std::string_view args[]{
        "-x",
        "-f",
        input,
        "-C",
        scratch,
        "--safe-writes",
        "--no-same-owner",
        "--no-same-permissions",
        "--no-acls",
        "--no-fflags",
        "--no-xattrs"};
    if ((error = Run(tool, args)) ||
        (error = ValidateExtraction(stage.GetValue().Path(), destination))) {
        return error;
    }
    TreeOptions options;
    options.dirs_exist_ok_ = true;
    const auto copied      = CopyTree(stage.GetValue().Path(), destination, options);
    return copied ? std::error_code{} : copied.GetError();
}

}  // namespace XOS::Common::Shutil::Detail
