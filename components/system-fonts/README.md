# XOS::SystemFonts

按字体名称获取可直接打开的本地绝对路径。模块使用 C++20 标准库和系统 SDK，可单独复制和构建。
在 xmake 目标中添加 `add_deps("system-fonts")`，公开接口见 [system-fonts.h](system-fonts.h)。

```cpp
#include "system-fonts.h"

#include <fstream>

namespace Fonts = XOS::SystemFonts;

const auto& path = Fonts::GetPath("PingFang SC");
std::ifstream file(path, std::ios::binary);
if (file) {
    // Read the original font file here.
}
```

| 接口 | 返回值 | 未找到 |
| --- | --- | --- |
| `GetPath(name)` | `const std::filesystem::path&`，保留系统原生路径编码 | 空路径 |
| `Find(name)` | `const Font*`，提供路径、集合索引、字族、样式、全名和 PostScript 名 | `nullptr` |
| `List()` | `std::span<const Font>`，按路径、集合索引排列 | 空视图 |

## 名称与字体集合

传入 UTF-8 字族名、全名、PostScript 名、文件名或去扩展名的文件名。支持字体内记录的本地化名称。
ASCII 字母忽略大小写，其余字节精确匹配。没有匹配时返回空结果，不替换为默认字体。

`Font::family_names_` 保存非英语字族别名和对应的 Windows 语言 ID。其他平台的名称记录使用 ID 0。
可用这些别名显示本地化字族名或建立搜索索引，无需再次打开字体文件。

按字族查询优先选择 Regular 等常规样式。查指定样式时，可直接使用 `List()` 中的全名或 PostScript 名。
同一文件中的多个字体共享路径。用 `Find()` 取得从零开始的 `index_`，传给支持集合的字体加载器。

```cpp
if (const auto* face = Fonts::Find("PingFangSC-Regular")) {
    const auto& path = face->path_;
    const auto index = face->index_;
    // Pass path and index to the font loader.
}
```

## 首次调用与并发

首次非空查询或调用 `List()` 时，调用线程枚举候选文件并读取字体头、表目录和名称表。
只收录成功打开且能解析出字族的文件，建索引后关闭文件。可在工作线程提前调用 `List()`。
其他线程在初始化完成后共享同一份只读索引。后续查询无需再次访问文件系统或分配临时字符串。
使用 `const auto&` 接收路径可避免复制。

借用的引用、指针和视图有效至模块卸载或静态对象析构。快照不会自动更新。
安装新字体后，下一次启动时才能发现。字体被移除或访问权限变化后，打开文件仍可能失败。

## 支持范围

支持 TTF、OTF、TTC 和 OTC，读取 Unicode、Windows Unicode 和 Macintosh Roman 名称记录。
可变字体按物理字体枚举。模块不下载字体，不展开可变轴，也不验证字形轮廓。
每个文件最多读取 256 个集合成员、4 MiB 编码名称，每个名称最多 1024 字节。

| 平台目录 | 查找来源 |
| --- | --- |
| macos | Core Text 文件 URL、系统和用户字体目录、已安装的语言字体资源 |
| ios、ipados、tvos、watchos、visionos | Core Text 描述符及沙箱允许读取的系统字体目录 |
| windows | Windows 字体目录和当前用户的本地字体目录 |
| android、wearos | 系统和厂商分区，编译目标 API 29 及以上同时使用 NDK 字体枚举 |
| harmonyos | HarmonyOS、OpenHarmony 的系统和产品字体目录 |
| linux、bsd、freebsd、openbsd、netbsd、dragonfly、cygwin、solaris、aix、haiku | 各系统常见字体目录、XDG 数据目录和用户字体目录 |
| wasi、emscripten、generic | 运行时已挂载或预加载的 `/fonts` 和 `/usr/share/fonts` |

各平台通过 [platform](platform/) 下各自的构建入口选择实现。只有当前进程可访问的本地文件才能返回路径。
仅由字体服务提供、保存在内存中、位于自定义目录或受沙箱保护的字体可能无法枚举。
浏览器和 WASI 环境需由宿主提供相应文件。

## 构建与测试

独立构建可在模块目录执行 `xmake build system-fonts`。在仓库根目录执行以下命令可运行并发、
文件可读性、名称匹配、损坏文件和字体集合测试，或输出本机热查询耗时。

```sh
python3 benchmark/run-clean.py --system_fonts_only=y -m release
python3 benchmark/run-clean.py --system_fonts_only=y -m release -- xmake run system-fonts-tests
```
