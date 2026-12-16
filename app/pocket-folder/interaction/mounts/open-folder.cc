/**
 * @file open-folder.cc
 * @brief Open a workspace in the system file manager without requiring mount configuration.
 */

#include "../main/pages.h"
#include "../dialog/fields.h"
#include "../../biz/settings/files.h"

namespace XOS::PocketFolder {

namespace {

/**
 * @brief Reserve a fresh desktop folder for the volume without reusing existing paths.
 * @param desktop Current session.
 * @param name Disk file stem.
 * @param target Receives the verified destination.
 * @param identity Receives the original directory identity.
 * @return True only for a new empty directory.
 */
bool ReserveDesktop(
    Desktop&               desktop,
    const std::string&     name,
    std::filesystem::path& target,
    std::string&           identity) {
    if (!desktop.desktop_directory_.is_absolute() || !ValidComponent(name)) {
        return false;
    }
    std::error_code error;
    const auto      parent = std::filesystem::canonical(desktop.desktop_directory_, error);
    if (error || desktop.InsideMount(parent)) {
        return false;
    }
    for (unsigned index = 1; index <= 999; ++index) {
        const auto suffix = index == 1 ? std::string{} : " (" + std::to_string(index) + ")";
        target            = parent / HostPath(name + suffix);
        if (desktop.InsideMount(target)) {
            continue;
        }
        if (std::filesystem::create_directory(target, error)) {
            identity = Platform::DiskIdentity(target);
            return !identity.empty() && std::filesystem::canonical(target, error) == target &&
                   !error && std::filesystem::is_empty(target, error) && !error;
        }
        if (error && error != std::errc::file_exists) {
            break;
        }
    }
    return false;
}

}  // namespace

/**
 * @brief Use the native file manager's name in the primary action.
 * @return Localized action title.
 */
std::string FolderCommand() {
#ifdef __APPLE__
    return Text("mountFolder");
#elif defined(_WIN32)
    return Text("openExplorer");
#else
    return Text("openFolder");
#endif
}

/**
 * @brief Reuse existing access or wait for the platform service to publish the folder.
 * @param desktop Owner of the selected disk and eventual reveal.
 * @param name Child to reveal, empty to reveal the disk itself.
 */
void OpenFolder(Desktop& desktop, const std::string& name) {
    auto* disk = desktop.disk_;
    if (!disk || !disk->Online() || !disk->SameFile() ||
        (!name.empty() && (!ValidComponent(name) || disk->Scope(name).empty()))) {
        desktop.Refresh(Text("diskChanged"));
        return;
    }
    auto* connection = disk->Connection();
    if (!connection) {
        std::filesystem::path target;
        std::string           identity;
        if (!ReserveDesktop(desktop, DisplayPath(disk->Path().stem()), target, identity)) {
            Mount::ReleaseDirectory(target, identity);
            desktop.Refresh(Text("folderUnavailable"));
            return;
        }
        const auto status = disk->Attach(DisplayPath(target), identity);
        if (status != Status::SUCCESS) {
            Mount::ReleaseDirectory(target, identity);
            desktop.Refresh(Explain(status));
            return;
        }
        connection = disk->Connection();
    }
    const auto path = name.empty() ? connection->Target()
                                   : DisplayPath(HostPath(connection->Target()) / HostPath(name));
    if (connection->State() == Strata::Platform::MountState::MOUNTED) {
        if (!desktop.show_folder_(path)) {
            desktop.Refresh(Text("folderOpenFailed"));
        }
    } else {
        if (!name.empty()) {
            connection->RevealWhenReady(path);
        }
        desktop.Refresh(Text(name.empty() ? "changing" : "openingFolder"));
    }
}

}  // namespace XOS::PocketFolder
