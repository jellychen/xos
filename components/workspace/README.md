# Workspace 本地文件工作区

`XOS::Workspace` 把一个真实目录设为文件操作的起点。每个实例独立保存根目录，不改变进程当前目录。可以同时打开多个项目，也可以复制一个实例，让两个对象操作同一棵目录树。

在调用方的 xmake 目标中添加 `add_deps("workspace")`，包含 [workspace.h](workspace.h)。模块使用 C++20，复用 Common 的文件句柄、限量读取、原子替换和错误类型。

## 快速使用

下面的程序在当前目录下建立 `project`，写入 `project/notes/today.txt`，再读取并打印文件的绝对路径和内容。

```cpp
#include "components/workspace/workspace.h"

#include <iostream>

int main() {
    XOS::Workspace space;
    if (auto bound = space.SetRoot("project"); !bound) {
        std::cerr << bound.GetError().message() << '\n';
        return 1;
    }

    const auto saved = space.WriteText("notes/today.txt", "hello\n");
    if (!saved) {
        std::cerr << saved.GetError().message() << '\n';
        return 1;
    }

    const auto path = space.GetAbsolutePath("notes/today.txt");
    const auto text = space.ReadText("notes/today.txt", 1024);
    if (!path || !text) {
        std::cerr << (!path ? path.GetError() : text.GetError()).message() << '\n';
        return 1;
    }
    std::cout << path.GetValue() << '\n' << text.GetValue();
    return 0;
}
```

## 多个实例和子工作区

`Workspace::Open(root, createMissing)` 返回一个已经绑定根目录的实例，默认允许创建缺失的目录。可以同时持有任意多个实例。下面的两个项目分别保存自己的 `assets/model.txt`。

```cpp
auto first  = XOS::Workspace::Open("projects/one");
auto second = XOS::Workspace::Open("projects/two");
if (!first || !second) {
    return 1;
}

auto assets = first.GetValue().OpenSubdirectory("assets", true);
if (!assets || !assets.GetValue().WriteText("model.txt", "first") ||
    !second.GetValue().WriteText("assets/model.txt", "second")) {
    return 1;
}

first.GetValue().Reset();
const auto text = assets.GetValue().ReadText("model.txt");
if (!text || text.GetValue() != "first") {
    return 1;
}
```

- `OpenSubdirectory(path)` 默认要求子目录已存在，传 `true` 可以创建它。子工作区将该目录作为自己的根，不能使用 `..` 访问父工作区。父对象的切换、重置或析构不会改变已经创建的子工作区。
- 每个实例都可以独立切换根目录。指向相同目录的对象共享真实磁盘内容，一个实例修改文件后，其他实例会在下次读取时看到变更。复制对象不会复制磁盘文件。
- 多个线程可以共享一个实例，也可以各自持有副本。多个调用方抢占同一文件名时，可用 `CreateEmptyFile` 或 `WriteMode::CREATE_EXCLUSIVE`。其他冲突操作和目录树变更由调用方同步。子工作区也不会阻止父工作区从磁盘移除该子目录。

## 路径和生命周期

- `SetRoot(root)` 接受绝对路径或相对进程当前目录的路径，自动创建缺失目录。`SetRoot(root, false)` 只打开已有目录。传入的根路径应由调用方信任，根路径上的符号链接在绑定时解析。切换失败时原有绑定仍然有效。
- `GetRoot()` 按值返回规范绝对路径，切换或重置之后已经取得的路径仍然有效。`HasRoot()` 只查询是否已经绑定。根目录在外部被移除后，后续操作报错，不会自动重建它。
- `ValidateRoot()` 会访问文件系统，检查规范路径和目录类型。如果绑定时能取得卷标识和目录标识，后续解析还会核对两者。若原目录被另一个同名目录替换且标识不同，操作会失败。确认新目录可信后可显式调用 `SetRoot` 重新绑定。
- `Reset()` 解除绑定，保留磁盘数据。已经返回的文件句柄独立持有资源，直到主动关闭或析构。
- 工作区操作接收原生相对路径。用 `.` 表示根目录，允许重复分隔符和中间的 `.`。拒绝空路径、嵌入的 NUL、绝对路径和任何 `..` 分量，包括 `a/../b`。Windows 还拒绝驱动器相对路径、保留设备名和备用数据流。
- `GetAbsolutePath("new/data.bin")` 可以解析尚未创建的文件，不创建目录。`GetRelativePath(absolute)` 接受以 `GetRoot()` 的路径分量为前缀的绝对路径，返回可传回工作区的相对路径，根目录返回 `.`。不对根路径做大小写或别名猜测。

## 返回值和错误处理

可能失败的操作返回 `Workspace::Result<T>`，即 `XOS::Common::Result<T, std::error_code>`。先检查操作是否成功，再取 `GetValue()` 或 `GetError()`。在错误分支取值或在成功分支取错误会触发 `std::bad_variant_access`。

**判断文件是否存在时需要检查两层结果。** `if (space.Exists(path))` 只能判断查询是否成功。文件缺失时查询成功，值为 `false`。

```cpp
const auto found = space.Exists("notes/today.txt");
if (!found) {
    std::cerr << found.GetError().message() << '\n';
} else if (found.GetValue()) {
    std::cout << "Found\n";
} else {
    std::cout << "Missing\n";
}
```

| 用途 | 接口与行为 |
| --- | --- |
| 查询类型 | `GetType` 返回 `std::filesystem::file_type`，缺失为 `not_found`。`Exists` 包括悬空链接，`IsFile` 和 `IsDirectory` 不跟随链接。 |
| 查询属性 | `IsEmpty` 检查空文件或空目录。`GetFileSize` 返回字节数，`GetLastWriteTime` 返回文件系统时间，`GetSpace` 返回根目录所在文件系统的容量和可用空间。 |
| 读取 | `ReadFile` 返回字节向量，`ReadText` 返回字符串。文本保留换行、编码和嵌入的零字节。第二个参数指定最多读取的字节数，超限返回 `std::errc::file_too_large`。 |
| 写入 | `WriteFile` 借用字节序列，`WriteText` 借用 `std::string_view`。两者都自动创建父目录，第三个参数选择写入模式。 |
| 大文件 | `OpenFile` 默认只读，返回可移动的 [Common::File](../../common/files/file.h)。可传入 `Common::FileOpenOptions` 选择访问和创建方式。支持顺序读写、指定偏移读写、文件锁和刷新。`ResizeFile` 修改已有文件的字节长度。 |
| 目录 | `CreateDirectories` 逐级创建目录，已有目录视为成功。`List()` 列出根目录直接子项，`List("notes", true)` 递归列举。结果按原生路径排序，每项含相对工作区根目录的 `path_` 和类型 `type_`，可直接用于下一次操作。 |
| 复制与移动 | `CopyFileTo(source, destination)` 复制普通文件并补齐父目录。`Move(source, destination)` 在同一文件系统内移动或重命名文件、目录，要求目标父目录存在。两者都拒绝已存在的目标。 |
| 删除 | `Remove` 删除文件、链接或空目录，缺失时返回 `false`。`RemoveAll` 递归删除指定条目，返回含该条目在内的删除数量，缺失时返回零。两者都禁止删除根目录。 |

## 文件夹操作

`CreateDirectories("docs/draft")` 会自动创建缺失的父目录。`RenameDirectory("docs/draft", "final")` 把目录改名为 `docs/final`，保留其中所有内容。第二个参数只填新名字，若同名条目已存在，重命名失败。需要更换父目录时使用 `Move("docs/final", "archive/final")`。

| 调用 | 删除行为 |
| --- | --- |
| `DeleteDirectory("docs/final")` 或 `DeleteDirectory("docs/final", false)` | 只删除空目录。有任何子项，包括隐藏文件或空子目录，都会失败并保留内容。 |
| `DeleteDirectory("docs/final", true)` | 递归删除所有子项和目录本身。子项中的符号链接只删除链接，不访问其目标。 |

两种模式都返回删除的条目数，目录不存在时返回零。目标是工作区根目录、普通文件或符号链接时会失败。递归模式仍受文件系统权限限制，中途失败时可能已删除部分条目。

## 元数据、目录树和路径

| 用途 | 接口 |
| --- | --- |
| 路径校验 | `IsValidPath` 检查相对路径，`IsInsideWorkspace` 检查绝对路径。两者把无效路径和查询失败都视为 `false`，需要具体错误时使用 `GetAbsolutePath` 或 `GetRelativePath`。 |
| 路径组合 | `JoinPath`、`NormalizePath`、`ReplaceExtension` 只计算路径。用 `GetFileName`、`GetFileStem`、`GetExtension`、`GetParentPath` 和 `GetPathDepth` 拆分路径。 |
| 路径关系 | `IsSubpath(parent, child)` 判断严格的路径分量包含关系，相同路径返回 `false`。`IsSameFile` 查询两个已存在条目的文件系统身份。 |
| 文件信息 | `GetFileInfo` 支持文件和目录，`GetDirectoryInfo` 只接受目录。字段见 [file-info.h](file-info.h)。`SetPermissions` 设置宿主系统支持的权限位，不能修改工作区根目录。 |
| 目录大小 | `GetDirectoryStats` 和 `GetDirectorySize` 默认递归，传 `false` 只统计直接子项。统计不包括起始目录，文件大小以字节为单位，特殊节点和链接只计入 `other_count_`。见 [directory-stats.h](directory-stats.h)。 |
| 目录结构 | `GetDirectoryTree` 返回含起始目录的[嵌套树](directory-tree.h)。`ListFiles`、`ListDirectories` 默认只列直接子项，第二个参数控制递归。`GetChildCount` 包含所有直接子项。 |
| 目录维护 | `CreateSingleDirectory` 只创建一级，已存在则失败。`HasChildren` 和 `IsDirectoryEmpty` 只接受目录。`ClearDirectory` 清空指定子目录并保留目录本身，拒绝清空工作区根目录。`RemoveEmptyDirectories` 从最深处开始清理空目录，保留起始目录。 |

元数据中的 `creation_time_`、`access_time_`、`allocated_size_`、`volume_id_` 和 `file_id_` 是可选值，取决于系统支持。文件标识只在同一卷内有意义。修改时间使用文件系统时钟，创建时间和访问时间使用系统时钟。`read_only_` 根据写权限位判断，不能代替一次实际打开操作。

## 搜索与分页

```cpp
XOS::Workspace::SearchOptions options;
options.recursive_      = true;
options.include_hidden_ = false;
options.case_sensitive_ = false;
options.extensions_     = {".obj", ".stl", ".3mf"};
options.sort_by_        = XOS::Workspace::SortBy::SIZE;
options.descending_     = true;
options.limit_          = 50;

const auto page = space.Search("models", options);
if (page) {
    for (const auto& item : page.GetValue()) {
        std::cout << item.relative_path_ << " " << item.size_ << '\n';
    }
}
```

- [SearchOptions](search-options.h) 的 `pattern_` 匹配最后一级名称，支持 `*` 和 `?`。问号匹配一个原生路径编码单元。忽略大小写时只折叠 ASCII。扩展名、最小和最大字节数过滤只返回普通文件。
- `max_depth_` 从起始目录算起，直接子项深度为一。关闭隐藏项时不会进入隐藏目录。结果先过滤、排序，再应用 `offset_` 和 `limit_`。主排序键相同时按相对路径升序排列。分页仍需遍历候选项，排序时最多保留前 `offset_ + limit_` 条匹配记录。
- `FindFirst` 返回可选的第一条结果。`FindByName` 支持文件名通配符，`FindByExtension` 匹配完整扩展名。`SearchText` 按字节搜索非空文本，支持内嵌 NUL 和跨多个分块的匹配。一次搜索共用一份 KMP 前缀表，每个文件从头开始匹配，命中后停止读取该文件。

## 文件读写补充

- `CreateEmptyFile` 独占创建空文件，`Touch` 创建文件或更新修改时间，`ClearFile` 清空已有文件。`RenameFile` 在同一父目录中改名，`DeleteRegularFile` 拒绝目录和链接。
- `AppendFile` 和 `AppendText` 在末尾追加。`ReadRange(path, offset, length)` 遇到文件末尾返回实际读到的字节，`WriteRange(path, offset, bytes)` 修改已有文件的指定范围，可延长文件。
- `ReadLines`、`ReadFirstLines`、`ReadLastLines` 识别 LF 和 CRLF，保留空行，移除行尾分隔符。对有已知正长度的文件，`ReadLastLines` 从末尾按 64 KiB 分块向前读取，找到所需行数后停止。`WriteLines` 在每行后写入一个 LF。
- `ReadChunks` 默认使用 64 KiB 缓冲区，回调接收的字节只在当前回调期间有效。回调返回 `false` 会中止读取并报告 `operation_canceled`。
- `CompareFiles` 逐块比较实际内容。`CalculateChecksum` 和 `VerifyChecksum` 使用 CRC32C 检查意外损坏，不适用于来源认证。
- 在 Common 支持命名临时文件的平台上，`CreateTemporaryFile` 和 `CreateTemporaryDirectory` 在已有目录中创建临时条目，默认放在工作区根目录。返回的所有者析构时尝试清理。使用期间保持父目录结构稳定。

## 复制、移动和批处理

`CopyDirectory` 保留空目录，拒绝重叠目录树、链接和特殊节点。`MoveDirectory` 要求目标父目录存在。两者默认拒绝重名。给 `CopyFileTo` 或 `Move` 传第三个参数也可以选择冲突策略。带策略的调用返回最终相对路径，跳过时返回空路径。

| `Workspace::ConflictPolicy` | 行为 |
| --- | --- |
| `FAIL` | 目标已存在则失败。 |
| `SKIP` | 遇到已占用的普通目标时保持双方不变。 |
| `AUTO_RENAME` | 按 `file (1).txt`、`file (2).txt` 等依次尝试建议名称。`GenerateUniquePath` 仅生成建议，不预留名称。 |
| `OVERWRITE` | 仅允许普通文件替换普通文件。复制覆盖先在目标目录旁暂存，再发布。 |
| `MERGE` | 仅用于复制目录。允许已有目录，预检时遇到同名文件则失败。 |

```cpp
using Operation = XOS::Workspace::Operation;
using Policy    = XOS::Workspace::ConflictPolicy;
const std::vector<XOS::Workspace::BatchRequest> requests{
    {Operation::COPY, "notes", "archive/notes", Policy::AUTO_RENAME},
    {Operation::COPY, "notes/today.txt", "latest.txt", Policy::OVERWRITE},
};

const auto report = space.RunBatch(requests, [](std::size_t done, std::size_t total) {
    std::cout << done << "/" << total << '\n';
    return true;
});
if (report && report.GetValue().failed_ != 0) {
    std::cerr << report.GetValue().items_.back().error_.message() << '\n';
}
```

`RunBatch` 按顺序执行，每项前调用进度回调，返回 `false` 取消后续操作。第三个参数 `stopOnError` 默认为 `true`。检查 [BatchReport](batch-report.h) 的 `items_`、`failed_` 和 `cancelled_` 判断实际处理情况。删除请求需显式设置 `recursive_` 才会递归删除。失败和取消均不回滚已完成项目。整个批次使用开始时的根目录，进度回调可以切换调用方的工作区。调用期间请保持请求数组和回调有效且内容不变。

## 写入模式

| `XOS::Workspace::WriteMode` | 目标不存在 | 目标为普通文件 |
| --- | --- | --- |
| `REPLACE`（默认） | 创建文件 | 在同一父目录内暂存，刷新后用重命名原子替换，使用新文件的元数据 |
| `CREATE_EXCLUSIVE` | 独占创建 | 返回失败，保留现有内容 |
| `APPEND` | 创建文件 | 在末尾追加 |

```cpp
using Mode = XOS::Workspace::WriteMode;
const auto appended = space.WriteText("logs/session.log", "started\n", Mode::APPEND);
if (!appended) {
    std::cerr << appended.GetError().message() << '\n';
}
```

`OpenFile` 拒绝无效的打开参数时不会创建父目录。默认替换在发布前失败会保留旧文件。断电后的目录持久性取决于底层文件系统。独占创建、追加、复制、递归删除可能部分完成，失败时已创建的父目录也可能保留。大文件建议用 `OpenFile` 分块处理，或为整文件读取显式设置上限。调用 `ReadAtBestEffort`、`WriteAtBestEffort` 时检查返回值中的 `bytes_` 和 `error_`。

Windows 上，若旧文件仍有读者，覆盖写入、复制和移动会在普通重命名失败时尝试系统的扩展重命名。在支持该操作的文件系统上，旧句柄继续读取原内容，重新打开路径可读到新内容。若系统或共享方式不允许替换，操作返回错误，保留原文件。

## 同一实例的并发使用

每次操作取得一份不可变的根目录绑定。切换、重置和复制实例时同步这份绑定，执行文件 I/O 或用户回调时不持有工作区锁。并发调用 `SetRoot` 时，以最后一次成功发布的绑定为准。与 `Reset` 同时发生的操作如果取得了空绑定，会返回 `std::errc::bad_file_descriptor`。

如果一组调用必须使用同一根目录，可以先复制实例。复制只保留当时的根目录和标识，不会冻结目录里的文件内容。

```cpp
XOS::Workspace space;
if (space.SetRoot("project")) {
    const XOS::Workspace job = space;
    space.Reset();
    const auto written = job.WriteText("jobs/result.txt", "done");
    if (written) {
        const auto location = job.GetAbsolutePath("jobs/result.txt");
        if (location) {
            std::cout << location.GetValue() << '\n';
        }
    }
}
```

| 并发场景 | 行为 |
| --- | --- |
| 多线程访问不同文件 | 可以同时使用同一个实例。目录树应保持稳定。 |
| 多线程争用同一文件名 | 使用独占创建，避免先调用 `Exists` 再创建带来的竞争。 |
| 读写期间切换根目录 | 已经取得绑定的操作继续在原目录执行。独立的下一次调用可以看到新绑定。 |
| 回调内切换根目录 | `ReadChunks` 继续读取已打开的句柄，`RunBatch` 继续使用原绑定。 |
| 同一文件的读改写、同一目录的移动或删除 | 由调用方协调顺序。单次系统调用的原子性不能保证多个步骤共同成功。 |

对象销毁前须等待使用该实例的线程退出，或让每个线程持有自己的副本。调用方提供的参数、缓冲区和回调状态应在使用期间保持有效，跨线程共享时由调用方同步。

## 文件系统边界

路径解析逐层检查已有分量，拒绝跟随工作区内的符号链接和 Windows 重解析点。允许列出、检查和删除链接本身，递归操作不会进入链接指向的目录。对硬链接计数大于一的普通文件，允许查看条目和移除该名称，拒绝内容访问。设备和管道也不能作为普通文件打开。

工作区按路径绑定，调用期间需要保持目录结构稳定。路径检查和系统调用分开执行，外部进程若在中途替换目录，检查结果可能失效。该接口不能充当对抗恶意并发修改的安全沙箱。目录标识可能被文件系统复用，部分平台也不提供标识。把绝对路径交给外部 API 后，后续操作由外部 API 控制。

## 平台实现

项目内只依赖 Common。平台接口位于 [platform/native.h](platform/native.h)，由 xmake 按目标系统选择实现。macOS 和 Linux 复用 [POSIX 路径查验](platform/posix/native.cc)，再分别处理 [Apple 文件属性和重命名](platform/macos/native.cc) 与 [Linux 文件属性和重命名](platform/linux/native.cc)。[Windows](platform/windows/native.cc) 处理重解析点、设备名、文件标识和重命名。其余目标根据 Common 的平台分类使用 POSIX 或 [通用实现](platform/generic/native.cc)，可用的文件操作取决于 Common 后端。

## 构建和测试

仓库默认构建在启用 Common 时加载 `workspace`。可用 `--workspace=n` 关闭，或用 `--workspace_only=y` 只加载工作区、Common 和工作区测试。原生平台沿用 [Common 的 Abseil 配置](../../common/abseil-package.lua)。若本机未自动发现 20260817 版本，在下列命令中为配置阶段添加 `--abseil_root=<安装前缀>`。

在仓库根目录执行，测试脚本会自动清理构建目录和缓存。

```sh
python3 benchmark/run-clean.py --workspace_only=y
python3 benchmark/run-clean.py -P components/workspace -m debug -- xmake test -P components/workspace
```

[测试源码](../../benchmark/workspace/workspace-tests.cc) 使用独立临时目录，覆盖路径边界、文件读写、重命名冲突、链接、目录遍历和清理行为。[回归测试](../../benchmark/workspace/regression-tests.cc) 验证根目录替换、回调切换、打开失败、行读取与分页。[原生并发测试](../../benchmark/workspace/concurrency-tests.cc) 验证共享实例、独占创建、并发切换和回调重入。
