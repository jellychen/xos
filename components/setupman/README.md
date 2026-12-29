# SetupMan

一条命令把已编译的桌面程序打成安装包。可以把常用参数保存到 UTF-8 INI 文件中。Windows 用户双击生成的 EXE 即可打开 GDI+ 安装向导。

[浅色向导截图](../../benchmark/setupman/windows-wizard.png) · [深色向导截图](../../benchmark/setupman/windows-wizard-dark.png) · [配置编辑器](../../benchmark/setupman/project-editor.png)

## 直接生成

解压 Windows 工具包，保留 `runtime` 子目录。将工具所在目录加入 PATH，或在该目录下运行 `.\setupman.exe`。以下命令将一个独立的 EXE 打包。

```powershell
.\setupman.exe build --windows .\release\Orbit.exe --icon .\orbit.png
```

有 DLL、资源或子目录时加 `--with-files`。先将程序和所有依赖放在单独的发布目录，避免把无关文件打进去。下例一次生成三份安装包。

```powershell
.\setupman.exe build --windows release/windows/Orbit.exe --macos release/macos/Orbit --linux release/linux/orbit --with-files --icon orbit.png --version 1.2.0 --output dist
```

只填需要的平台。默认只打包选中的可执行文件，名称取自首个主程序，版本为 `1.0.0`，输出目录为 `dist`。默认 Linux 架构为 `amd64`，默认 macOS 格式为 `zip`。程序需要预先为目标平台编译。

| 要调整的内容 | 参数示例 |
| --- | --- |
| 应用名称、标识、版本 | `--name Orbit --id com.example.orbit --version 1.2.0` |
| 图标和输出目录 | `--icon orbit.png --output dist` |
| Windows 安装目录和配色 | `--directory "D:\Apps\Orbit" --theme dark` |
| 取消默认勾选的快捷方式 | `--no-desktop --no-start-menu` |
| macOS 原生安装包 | `--format pkg` 或 `--format dmg`，须在 Mac 上运行 |
| Linux 架构与维护人 | `--architecture arm64 --maintainer "Orbit Team <packages@example.com>"` |

## 保存配置，后续一条命令生成

在项目目录执行 `setupman init` 生成模板，或直接添加 UTF-8 文件 `setupman.ini`。最短配置只需第一行。

```ini
windows=release/windows/Orbit.exe
macos=release/macos/Orbit
linux=release/linux/orbit
icon=orbit.png
version=1.2.0
output=dist
files=directory
theme=dark

[windows.zh]
title=安装 {name}
install=立即安装

[windows.en]
title=Install {name}
install=Install
```

```powershell
.\setupman.exe build
.\setupman.exe build windows
.\setupman.exe build setupman.ini --version 1.2.1
```

`build` 默认读取当前目录的 `setupman.ini`。命令行可临时覆盖版本、输出目录等设置，原文件不变。直接传 `--windows`、`--macos` 或 `--linux` 时独立生成，不读取项目文件。命令行路径相对当前目录，配置内路径相对配置文件。标准输出每行一个产物路径，失败时向标准错误输出原因并返回非零退出码。

在 Windows 上也可以用 `setupman gui` 打开简版配置编辑器，选择应用、保存配置或直接生成。选择“包含整个程序目录”等同于 `files=directory` 或 `--with-files`。简版配置默认 `files=entry`。在 Windows 的安装目录中可使用 `%LOCALAPPDATA%` 等变量。

## 分平台高级配置

需要为不同平台分别指定图标、源目录或入口子路径时，使用下方完整格式。完整格式默认包含整个 `source` 目录。两种配置格式独立使用。

```ini
[app]
name=Orbit
id=com.example.orbit
version=1.0.0
icon=icons/orbit.png
output=dist

[windows]
source=release/windows
entry=Orbit.exe
directory=%LOCALAPPDATA%\Programs\Orbit
theme=light
desktop=true
start_menu=true

[windows.zh]
title=安装 {name}
subtitle=版本 {version}   ·   需要 {size} 磁盘空间
install=立即安装

[windows.en]
title=Install {name}
subtitle=Version {version}   ·   {size} required
install=Install

[macos]
source=release/macos
entry=Orbit
format=zip

[linux]
source=release/linux
entry=orbit
architecture=amd64
maintainer=Orbit Team <packages@example.com>
```

```powershell
.\setupman.exe build .\setupman.ini windows
.\setupman.exe build .\setupman.ini macos
.\setupman.exe build .\setupman.ini linux
.\setupman.exe build .\setupman.ini all
```

省略平台等同于 `all`，依次处理设置了 `source` 的平台。成功时逐行输出完整文件路径。每个包独立生成，失败时返回非零状态，保留此前已生成的包。

- `source`、`icon`、`output` 和 `wizard` 的相对路径以配置文件所在目录为基准。含空格的路径直接写入，无需引号。输出目录应放在所有源目录之外。
- `entry` 相对该平台的 `source`，文件名大小写须匹配。发布目录递归打包，包含隐藏文件与空目录，拒绝符号链接、Windows 重解析点和特殊文件。只放需要分发的内容。
- `name` 用于显示和快捷方式命名，使用合法的文件名。`id` 用小写字母、数字、点和连字符，建议使用反向域名。`version` 使用一至三段数字。
- `icon` 可省略。建议使用带透明通道的 1024 × 1024 PNG。Windows 生成 16 至 256 像素的七种尺寸，macOS 生成 ICNS，Linux 保留原 PNG。单个平台的 `icon` 优先于通用值，也可以为 Windows 指定 ICO、为 macOS 指定 ICNS。单个图标上限为 32 MiB。
- 各平台需要各自编译好的程序和依赖，SetupMan 不做跨平台编译、代码签名或公证。

## 输出格式

| 平台 | 示例产物 | 说明 |
| --- | --- | --- |
| Windows | `com.example.orbit-1.0.0-setup.exe` | 单文件 ZIP Deflate 自解压安装包。带自定义图标的 EXE 在 Windows 上生成 |
| macOS | `com.example.orbit-1.0.0.app.zip` | 各桌面系统均可生成。解压后将应用拖到“应用程序” |
| macOS | `com.example.orbit-1.0.0.dmg` 或 `.pkg` | 在 Mac 上设置 `format=dmg` 或 `format=pkg`，分别调用系统的 hdiutil 或 pkgbuild |
| Linux | `com.example.orbit-1.0.0-amd64.deb` | 各桌面系统均可生成，适用于 Debian、Ubuntu 等支持 DEB 的发行版 |

macOS 的 `source` 是包含主程序的目录，主程序须位于顶层。目录原样放入 `Contents/MacOS`，工具生成 `Contents/Info.plist` 和图标资源。使用 `format=zip` 时会写入入口程序的 Unix 执行权限。DMG 内提供指向 Applications 的链接，PKG 的安装位置为 `/Applications`。

Linux 将程序安装到 `/opt/<id>`，在 `/usr/share/applications` 创建应用菜单入口。按实际二进制选择 `amd64`、`arm64` 等架构，发布前将 `maintainer` 替换为真实维护者信息。可在目标系统上用 `sudo apt install ./com.example.orbit-1.0.0-amd64.deb` 安装。

## Windows 向导

将生成的 `-setup.exe` 单独分发即可。向导在目标电脑展开 `directory` 中的环境变量。安装用户可以手动修改路径，也可以通过 Windows 系统文件夹选择器指定目录。安装到新的或已有的空目录，需要当前用户有写入权限。不会自动提权、覆盖非空目录或替换已有的同名快捷方式。当前版本不提供升级和自动卸载。

`theme=light` 使用浅色，`theme=dark` 使用深色。标题栏、窗口按钮、路径框与进度条由 GDI+ 绘制。`desktop` 和 `start_menu` 分别设置桌面、开始菜单快捷方式的初始勾选状态。图标应用于安装包、向导与快捷方式，应用本身的 EXE 保持原样。

向导根据安装用户的 Windows 显示语言选择文案，中文使用 `[windows.zh]`，其余语言使用 `[windows.en]`。两组都可以按键覆盖，省略时使用内置翻译。支持 `{name}`、`{version}` 和 `{size}` 占位符。文案写在单行内，过长时界面显示省略号。

| 用途 | 配置键 |
| --- | --- |
| 系统窗口名称、首页标题与副标题 | `caption`、`title`、`subtitle` |
| 安装位置、浏览按钮、系统对话框标题与确认按钮 | `location`、`browse`、`pick_folder`、`select` |
| 快捷方式选项 | `desktop`、`start_menu` |
| 安装与取消按钮 | `install`、`cancel` |
| 安装中标题与说明 | `installing`、`progress` |
| 完成页标题、说明与启动按钮 | `complete`、`ready`、`launch` |
| 出错标题、关闭与最小化 | `failure`、`close`、`minimize` |

非 Windows 构建主机可通过 `[windows]` 下的 `wizard` 指向提前构建的 `setupman-wizard.exe`，此方式须省略 Windows 图标配置或将该段的 `icon=` 留空。

### 静默安装

```powershell
$process = Start-Process -FilePath .\dist\com.example.orbit-1.0.0-setup.exe -ArgumentList '--silent --dir "D:\Apps\Orbit" --no-desktop --no-start-menu' -Wait -PassThru -WindowStyle Hidden
$process.ExitCode
```

可省略路径、桌面和开始菜单覆盖参数。退出码 0 表示成功，1 表示失败，2 表示用户取消。

## 从源码构建

在仓库根目录使用 xmake 3 和 C++20 编译器。使用仓库的 INI 组件，通过 xmake 获取 miniz 和 stb。Windows 发布构建使用静态运行库，避免目标电脑另装 VC 运行库。

```powershell
xmake f --setupman_only=y -m release --runtimes=MT -y
xmake build setupman
python3 benchmark/run-clean.py --setupman_only=y -m release --runtimes=MT -y -- xmake test setupman-tests/packages
```

macOS 和 Linux 省略 `--runtimes=MT`。独立构建可在仓库根目录执行 `xmake f -P components/setupman -m release --runtimes=MT -y` 和 `xmake build -P components/setupman setupman`。自动测试在临时目录检查包结构、图标转换、权限、配置错误和 Windows 静默安装。在 Mac 上还会验证 DMG 和 PKG，在具备 dpkg-deb 的系统上额外调用系统工具读取 DEB。
