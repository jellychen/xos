/**
 * @file install.cc
 * @brief Validates and extracts a Windows payload and creates shell shortcuts.
 */

#include "install.h"

#include "labels.h"
#include "language.h"

#include "../../ini/ini.h"

#include <cstdio>
#include <memory>
#include <vector>

#include <windows.h>
#include <shlobj.h>
#include <wrl/client.h>
#include <miniz.h>

namespace XOS::SetupMan::Detail {

namespace {

/**
 * @brief Keep an open installer file alive for its miniz reader.
 */
class Reader final {
public:

    /**
     * @brief Open the installer through the Unicode runtime.
     * @param path Full executable path.
     * @throws std::runtime_error If the ZIP cannot be opened.
     */
    explicit Reader(const fs::path& path) : file_(_wfopen(path.c_str(), L"rb"), std::fclose) {
        Require(
            file_ && mz_zip_reader_init_cfile(&zip_, file_.get(), 0, 0),
            Localize(
                "安装包不完整，请重新获取安装包。",
                "Incomplete installer. Please obtain a new copy."));
    }

    /**
     * @brief Release the index before the underlying stream.
     */
    ~Reader() {
        mz_zip_reader_end(&zip_);
    }

    /**
     * @brief Read one record, rejecting truncated names and hidden suffixes.
     * @param index Zero-based ZIP member.
     * @return Owned member metadata.
     * @throws std::runtime_error If the record cannot be represented unambiguously.
     */
    [[nodiscard]] mz_zip_archive_file_stat Stat(mz_uint index) {
        /*
         * Verify the filename length before using the fixed-size miniz buffer.
         */
        mz_zip_archive_file_stat item{};
        Require(
            mz_zip_reader_file_stat(&zip_, index, &item) &&
                mz_zip_reader_get_filename(&zip_, index, nullptr, 0) ==
                    std::string_view(item.m_filename).size() + 1,
            Localize("安装包中的文件名无效。", "Invalid file name in the installer."));
        return item;
    }

    /**
     * @brief Index used only while the associated file is open.
     */
    mz_zip_archive zip_{};

private:

    /**
     * @brief File handle owned until reader destruction.
     */
    std::unique_ptr<FILE, decltype(&std::fclose)> file_;
};

/**
 * @brief Map a ZIP member into the private staging tree.
 * @param item Validated ZIP metadata.
 * @return Relative path safe to join to the staging root.
 * @throws std::exception For an unknown or unsafe member.
 */
fs::path MemberPath(const mz_zip_archive_file_stat& item) {
    /*
     * Reserve a separate member for the installed shortcut icon.
     */
    std::string_view name(item.m_filename);
    if (name == "setupman.ico") {
        return L".setupman.ico";
    }
    Require(name.starts_with("app/"), Localize("未知的安装包文件。", "Unexpected installer file."));
    name.remove_prefix(4);
    if (item.m_is_directory && name.ends_with('/')) {
        name.remove_suffix(1);
    }
    CheckRelative(name, true);
    return Path(name);
}

/**
 * @brief Resolve a current-user shortcut destination.
 * @param folder Desktop or Start Menu programs folder identifier.
 * @param name Validated application name.
 * @return Absolute link path without replacing an existing link.
 * @throws std::exception If the shell folder is unavailable or a link exists.
 */
fs::path LinkPath(REFKNOWNFOLDERID folder, const std::wstring& name) {
    /*
     * The shell allocates the resolved path with the COM task allocator.
     */
    PWSTR      raw    = nullptr;
    const auto status = SHGetKnownFolderPath(folder, KF_FLAG_CREATE, nullptr, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owner(raw, CoTaskMemFree);
    Require(
        SUCCEEDED(status),
        Localize("无法读取快捷方式目录。", "Cannot locate the shortcut folder."));
    const auto file = fs::path(raw) / (name + L".lnk");
    Require(
        !fs::exists(file),
        Localize(
            "同名快捷方式已存在，请取消对应选项。",
            "A shortcut already exists. Clear the corresponding option."));
    return file;
}

/**
 * @brief Persist a shortcut with the correct launch directory and icon.
 * @param plan Published installation.
 * @param destination New shortcut path.
 * @throws std::exception On COM or shell failure.
 */
void CreateLink(const Installation& plan, const fs::path& destination) {
    /*
     * Keep both shell interfaces alive until the shortcut has been persisted.
     */
    using Microsoft::WRL::ComPtr;
    ComPtr<IShellLinkW>  link;
    ComPtr<IPersistFile> file;
    const auto           target = plan.directory_ / plan.entry_;
    const auto           icon   = plan.icon_ ? plan.directory_ / L".setupman.ico" : target;
    Require(
        SUCCEEDED(CoCreateInstance(
            CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) &&
            SUCCEEDED(link->SetPath(target.c_str())) &&
            SUCCEEDED(link->SetWorkingDirectory(target.parent_path().c_str())) &&
            SUCCEEDED(link->SetIconLocation(icon.c_str(), 0)) && SUCCEEDED(link.As(&file)) &&
            SUCCEEDED(file->Save(destination.c_str(), TRUE)),
        Localize("创建快捷方式失败。", "Could not create a shortcut."));
}

/**
 * @brief Track the file stream and cumulative archive progress during extraction.
 * @details All references are borrowed for the synchronous miniz callback.
 */
struct Extraction {
    /**
     * @brief Optional percentage observer and uncompressed size of all files.
     */
    const std::function<void(int)>& observer_;
    std::uint64_t                   total_;

    /**
     * @brief Current stream, null between members, and successfully written byte count.
     */
    FILE*         file_    = nullptr;
    std::uint64_t written_ = 0;

    /**
     * @brief Last posted percentage, limiting UI traffic for large file counts.
     */
    int percent_ = 0;
};

/**
 * @brief Write a block and report progress even for a single large payload file.
 * @param context Extraction state borrowed until this member completes.
 * @param offset Member offset, sequential for miniz extraction.
 * @param data Uncompressed bytes.
 * @param size Number of bytes in the current block.
 * @return Written byte count, or zero to abort on failure.
 */
size_t WriteChunk(void* context, mz_uint64 offset, const void* data, size_t size) noexcept {
    /*
     * Advance the byte counter by successful writes only.
     */
    auto&      state = *static_cast<Extraction*>(context);
    const auto count = std::fwrite(data, 1, size, state.file_);
    state.written_ += count;
    if (state.observer_ && state.total_) {
        /*
         * Reserve the last five percent for publication and shortcut creation.
         * Never propagate an observer exception through the C library.
         */
        const int percent = static_cast<int>(state.written_ * 95.0 / state.total_);
        if (percent != state.percent_) {
            state.percent_ = percent;
            try {
                state.observer_(percent);
            } catch (...) {
                return 0;
            }
        }
    }
    return count;
}

/**
 * @brief Extract every file to a newly reserved subdirectory.
 * @param plan Source installer and progress denominator.
 * @param root Empty private directory.
 * @param progress Optional synchronous progress observer.
 * @throws std::exception For collisions, damaged archives or I/O errors.
 */
void Extract(
    const Installation&             plan,
    const fs::path&                 root,
    const std::function<void(int)>& progress) {
    /*
     * Skip the first member, which contains only the wizard's configuration.
     */
    Reader     reader(plan.archive_);
    Extraction state{progress, plan.bytes_};
    for (mz_uint index = 1; index < reader.zip_.m_total_files; ++index) {
        const auto item = reader.Stat(index);
        const auto file = root / MemberPath(item);
        if (item.m_is_directory) {
            fs::create_directories(file);
            continue;
        }

        /*
         * Exclusive creation prevents overwriting colliding Windows names. miniz
         * validates the CRC before the completed tree can be published.
         */
        fs::create_directories(file.parent_path());
        std::unique_ptr<FILE, decltype(&std::fclose)> output(
            _wfopen(file.c_str(), L"wbx"), std::fclose);
        state.file_ = output.get();
        Require(
            output &&
                mz_zip_reader_extract_to_callback(&reader.zip_, index, WriteChunk, &state, 0) &&
                std::fclose(output.release()) == 0,
            Localize(
                "写入失败或文件已损坏，请检查安装包和磁盘空间。",
                "Extraction failed. Check the installer and free disk space."));
        state.file_ = nullptr;
    }
    Require(
        fs::is_regular_file(root / plan.entry_),
        Localize("找不到应用程序入口。", "Application executable missing."));
}

}

/**
 * @brief Validate configuration and member paths before displaying the wizard.
 * @return Expanded settings and total uncompressed size.
 * @throws std::exception For invalid installer data or missing environment paths.
 */
Installation ReadInstallation() {
    /*
     * Use the running image even if the user started it from another directory.
     */
    Installation plan;
    std::wstring path(32768, L'\0');
    const auto   size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    Require(
        size && size < path.size(), Localize("无法定位安装包。", "Cannot locate the installer."));
    path.resize(size);
    plan.archive_ = path;

    /*
     * Only the first record contains installer metadata. Bound its uncompressed
     * size before allocating and keep application files in a separate namespace.
     */
    Reader     reader(plan.archive_);
    const auto first = reader.Stat(0);
    Require(
        std::string_view(first.m_filename) == "setupman.ini" && first.m_uncomp_size <= 65536,
        Localize("安装配置无效。", "Invalid installation settings."));
    std::string text(static_cast<size_t>(first.m_uncomp_size), '\0');
    Require(
        mz_zip_reader_extract_to_mem(&reader.zip_, 0, text.data(), text.size(), 0),
        Localize("无法读取安装配置。", "Cannot read installation settings."));
    Ini settings;
    Require(
        settings.Load(text) == Ini::LoadStatus::LOADED,
        Localize("无法解析安装配置。", "Cannot parse installation settings."));
    const auto name  = settings.Get("name").value();
    const auto entry = settings.Get("entry").value();
    CheckRelative(name, true);
    CheckRelative(entry, true);
    Require(
        name.find('/') == name.npos && Path(entry).extension() == L".exe",
        Localize("程序名称或入口无效。", "Invalid application name or executable."));
    plan.name_    = Path(name).wstring();
    plan.entry_   = Path(entry);
    plan.version_ = Path(settings.Get("version").value()).wstring();
    plan.desktop_ = settings.Get<bool>("desktop").value();
    plan.menu_    = settings.Get<bool>("start_menu").value();

    /*
     * Resolve the target user's environment, never the build machine's profile.
     */
    const auto   directory = Path(settings.Get("directory").value());
    std::wstring expanded(32768, L'\0');
    const auto   length = ExpandEnvironmentStringsW(
        directory.c_str(), expanded.data(), static_cast<DWORD>(expanded.size()));
    Require(
        length > 1 && length <= expanded.size(),
        Localize("默认安装路径无效。", "Invalid default folder."));
    expanded.resize(length - 1);
    plan.directory_ = expanded;
    for (mz_uint index = 1; index < reader.zip_.m_total_files; ++index) {
        const auto item = reader.Stat(index);
        MemberPath(item);
        plan.icon_ |= std::string_view(item.m_filename) == "setupman.ico";
        plan.bytes_ += item.m_uncomp_size;
    }

    /*
     * Only substitute documented fields in the selected translation. Keep all
     * replacement strings literal, including braces in the application name.
     */
    plan.dark_         = settings.Get("theme").value_or("light") == "dark";
    const auto section = Localize("windows.zh", "windows.en");
    const auto space   = std::to_wstring((plan.bytes_ + 1048575) / 1048576) + L" MB";
    for (const auto& label : kLabels) {
        const auto value =
            settings.Get(section, label.key_).value_or(Localize(label.chinese_, label.english_));
        auto text = Path(value).wstring();
        for (const auto& [key, replacement] :
             std::initializer_list<std::pair<std::wstring_view, std::wstring_view>>{
                 {L"{version}", plan.version_},
                 {   L"{size}",         space},
                 {   L"{name}",    plan.name_}
        }) {
            size_t pos = 0;
            while ((pos = text.find(key, pos)) != text.npos) {
                text.replace(pos, key.size(), replacement);
                pos += replacement.size();
            }
        }
        plan.labels_.emplace(label.key_, std::move(text));
    }
    return plan;
}

/**
 * @brief Publish verified members without replacing the user's chosen directory.
 * @param plan Validated settings with the user's chosen location and shortcuts.
 * @param progress Optional percentage callback called synchronously during extraction.
 * @throws std::exception On an ambiguous destination, insufficient space or failed install.
 */
void Install(const Installation& plan, const std::function<void(int)>& progress) {
    /*
     * Require an explicit application directory and preserve unrelated contents.
     */
    const auto& destination = plan.directory_;
    Require(
        destination.is_absolute() && destination.has_filename() && destination.filename() != L"." &&
            destination.filename() != L"..",
        Localize("请选择完整的安装目录。", "Choose an absolute installation path."));
    const bool existing = fs::exists(destination);
    Require(
        !existing || (fs::is_directory(destination) && fs::is_empty(destination) &&
                      !(GetFileAttributesW(destination.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)),
        Localize(
            "安装目录非空或为链接，请选择新的目录。",
            "Choose a new or empty folder that is not a link."));

    /*
     * Inspect shortcut destinations before committing any application files.
     */
    std::vector<fs::path> links;
    if (plan.desktop_) {
        links.push_back(LinkPath(FOLDERID_Desktop, plan.name_));
    }
    if (plan.menu_) {
        links.push_back(LinkPath(FOLDERID_Programs, plan.name_));
    }

    /*
     * Stage the entire tree on the destination volume before publishing files.
     */
    Workspace  workspace(destination.parent_path());
    const auto root = workspace.Root() / "payload";
    fs::create_directory(root);
    Require(
        fs::space(root).available >= plan.bytes_,
        Localize("可用磁盘空间不足。", "Insufficient disk space."));
    Extract(plan, root, progress);

    /*
     * Publish a new tree in one rename. For an existing empty directory preserve
     * its permissions and identity by moving only the top-level application items.
     */
    std::vector<std::pair<fs::path, fs::path>> moves;
    if (existing) {
        for (const auto& file : fs::directory_iterator(root)) {
            moves.emplace_back(file.path(), destination / file.path().filename());
        }
    } else {
        moves.emplace_back(root, destination);
    }

    /*
     * MoveFileW refuses to replace a conflicting destination. Record only successful
     * operations so rollback never adopts files that predated this installation.
     */
    size_t moved   = 0;
    size_t created = 0;
    try {
        for (const auto& [from, to] : moves) {
            Require(
                MoveFileW(from.c_str(), to.c_str()),
                Localize(
                    "无法写入安装目录，请检查权限。",
                    "Cannot write to the installation directory. Check permissions."));
            ++moved;
        }
        for (const auto& link : links) {
            CreateLink(plan, link);
            ++created;
        }
    } catch (...) {
        while (created) {
            DeleteFileW(links[--created].c_str());
        }
        while (moved) {
            const auto& [from, to] = moves[--moved];
            MoveFileW(to.c_str(), from.c_str());
        }
        throw;
    }
}

}
