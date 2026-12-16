/**
 * @file workspace-fixture.h
 * @brief Run the same independent model against a standalone file or a named workspace.
 */

#ifndef STRATA_BENCHMARK_WORKSPACE_FIXTURE_H
#define STRATA_BENCHMARK_WORKSPACE_FIXTURE_H

#include <components/strata/fs/dev-cxx.h>

#include <cstdlib>

namespace XOS::Strata {

/**
 * @brief Own the outer container while a caller operates its test workspace.
 * @details Call Close before an integrity check that depends on fresh host descriptors.
 */
class WorkspaceFixture {
public:

    /**
     * @brief Open both layers, requiring the named workspace to exist on recovery.
     * @param work Fresh destination session that must be closed before this fixture.
     * @param path Private physical file owned by this test.
     * @param options Options for the logical filesystem.
     * @param fresh True only for the first initialization.
     * @return Status of opening the directory or the child.
     */
    [[nodiscard]] Dev::Status Open(
        Dev::Workspace&              work,
        const std::filesystem::path& path,
        const Options&               options,
        bool                         fresh) {
        if (!shared_) {
            return work.Open(path, options);
        }
        const auto result = directory_.Open(path);
        if (result != Dev::Status::SUCCESS) {
            return result;
        }
        return fresh ? work.Create(directory_, "model", options)
                     : work.Open(directory_, "model", options);
    }

    /**
     * @brief Check both durability barriers before a new session or a physical copy.
     * @param work Workspace previously opened through this fixture.
     * @return First failed shutdown or success.
     */
    [[nodiscard]] Dev::Status Close(Dev::Workspace& work) {
        const auto result = work.Shutdown();
        return shared_ && result == Dev::Status::SUCCESS ? directory_.Shutdown() : result;
    }

    /**
     * @brief Attach a native descriptor client to the selected test layout.
     * @param volume Fresh target for live handle operations.
     * @param path Temporary host path.
     * @param options Backend, cache and writeback policy for this session.
     * @param fresh True for creation, false when verifying a closed file.
     * @param pages Shared metadata page allowance in bytes for controlled cache trials.
     * @return True only when both the physical and logical opens succeeded.
     */
    [[nodiscard]] bool Attach(
        Volume&                      volume,
        const std::filesystem::path& path,
        const Options&               options,
        bool                         fresh,
        std::int64_t                 pages = Options::default_metadata_cache_bytes_) {
        if (!shared_) {
            return volume.Attach(path, options) == 0;
        }
        if (directory_.Open(path, Options::default_cache_bytes_, pages) != Dev::Status::SUCCESS) {
            return false;
        }
        const auto result = fresh ? directory_.CreateWorkspace("model", volume, options)
                                  : directory_.OpenWorkspace("model", volume, options);
        return result == Dev::Status::SUCCESS;
    }

    /**
     * @brief Require a complete native shutdown before reopening with fresh caches.
     * @param volume Previously attached logical filesystem.
     * @return True if both layers closed cleanly.
     */
    [[nodiscard]] bool Detach(Volume& volume) {
        return volume.Shutdown() == 0 &&
               (!shared_ || directory_.Shutdown() == Dev::Status::SUCCESS);
    }

private:

    /**
     * @brief Fixed layout for every reopen and the optional physical file owner.
     */
    const bool           shared_ = std::getenv("STRATA_TEST_WORKSPACES") != nullptr;
    Dev::WorkspaceVolume directory_;
};

}

#endif
