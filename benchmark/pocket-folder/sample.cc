/**
 * @file sample.cc
 * @brief Creates an isolated, fully functional disk for a local desktop walkthrough.
 */

#include <components/strata/fs/dev-cxx.h>
#include <filesystem>

/**
 * @brief Create a new demonstration disk without changing any existing file.
 * @param argc Must include one destination.
 * @param argv Output file path under the test directory.
 * @return Nonzero on any storage error.
 */
int main(int argc, char** argv) {
    using namespace XOS::Strata::Dev;
    if (argc != 2 || std::filesystem::exists(argv[1])) {
        return 1;
    }
    WorkspaceVolume volume;
    if (volume.Open(argv[1]) != Status::SUCCESS) {
        return 1;
    }
    for (const auto* name :
         {"山野影像", "品牌设计", "个人文档", "开发项目", "视频制作", "音乐素材", "归档资料"}) {
        Workspace space;
        if (volume.CreateWorkspace(name, space) != Status::SUCCESS) {
            return 1;
        }
        std::int64_t version = 0;
        for (const auto* title : {"导入项目资料", "整理工作清单", "确认交付内容"}) {
            if (space.WriteFile("/项目记录.md", std::string(name) + "\n\n" + title + "\n") !=
                    Status::SUCCESS ||
                space.CreateVersion(version, title, "时光小口袋 · 体验盘") != Status::SUCCESS) {
                return 1;
            }
        }
        if (space.CreateDirectory("/项目资料") != Status::SUCCESS ||
            space.WriteFile("/文件清单.csv", "文件,状态\n项目记录,就绪\n") != Status::SUCCESS ||
            space.WriteFile("/README", "PocketFolder\n") != Status::SUCCESS ||
            space.WriteFile("/项目资料/说明.txt", "可以在这个独立的体验盘上试用版本管理。") !=
                Status::SUCCESS ||
            space.Shutdown() != Status::SUCCESS) {
            return 1;
        }
    }
    return volume.Shutdown() == Status::SUCCESS ? 0 : 1;
}
