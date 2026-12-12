# 原生网络验收

在隔离设备或虚拟机中运行。测试使用文档保留地址 `198.51.100.29` 和 `198.51.100.30`，只添加测试路由。包探针要求收到精确的 UDP 回包，并检查虚拟网卡的双向包数和字节数。

## 发行前检查

从仓库根目录运行 `python3 benchmark/net-proxy/release-check.py`，验证构建、安装目录迁移、下游运行和卸载。Linux 隔离环境可加 `--native`，同时验证真实 TUN 的描述符接入、IPv4 回包、IPv6 地址、流量统计和吞吐。为 GNOME 发行时加 `--require-gsettings`，验证私有内存配置中的 IPv6 代理、恢复冲突和不兼容 schema。Windows 隔离会话可加 `--native --wintun <DLL>`，同时验证 WinINet 恢复和真实 Wintun 收发。

0.2 的 Linux 原生冒烟程序已通过 `AsyncVirtualNetwork` 反射实际 TUN 流量。Windows、Android、iOS 和 HarmonyOS 的 VPN 探针也调用这套异步接口。macOS 已验证迁移后 SDK 的 kqueue 分发、操作取消和 Apple 回调桥接。Windows x64 测试已在 Wine 中通过接收事件到 IOCP 的通知验证。签名后的 Packet Tunnel 授权和 Wintun 真机测试仍分别按下方步骤执行。

每次发行记录操作系统、架构、SDK 或驱动版本，以及各项测试的实际结果。签名、授权、原生网卡收发及代理恢复应在对应环境验证。以下是目前的验证范围。

- **Linux ARM64** 已在隔离虚拟机验证真实 TUN 和批量回退，迁移后的 SDK 也已通过交叉链接。
- **macOS ARM64** 已验证应用只使用迁移后的 SDK 即可编译运行，包括 Apple 桥接链接检查。签名的 Packet Tunnel 宿主仍待实际运行。
- **Windows x64** 已通过迁移后的 SDK 交叉链接。在 Wine 中已验证 WinINet 精确恢复和保留外部修改，原生 WinINet 与 Wintun 仍待在 Windows 验收。
- **Android 和 Wear OS** 已通过 Android NDK r28c 的 ARM64 和 32 位 ARM 测试程序链接。Android API 35 模拟器已完成授权、收发、计数和代理恢复。Wear OS 仅验证共用的构建路径，未在手表上申请 VPN 权限。
- **iOS、iPadOS、watchOS、tvOS 和 visionOS** 已用 iPhoneOS、WatchOS、AppleTVOS 和 XROS SDK 交叉构建并链接迁移后的 C++ 和 Objective-C++ 消费程序。iPadOS 共用 iPhoneOS SDK。watchOS 测试使用 `arm64_32`，验证桥接无需链接 NetworkExtension。iOS 另已完成扩展交叉构建。签名后装机和 VPN 授权仍待验收。
- **HarmonyOS/OpenHarmony** 已用 OpenHarmony API 12 Native SDK 交叉链接 ARM64 下游程序和 N-API 宿主动态库。宿主桥接的描述符、收发和计数已在独立测试中验证。ArkTS 应用装机和真机 VPN 授权仍待验收。
- **FreeBSD、NetBSD、OpenBSD** 已分别交叉编译静态库，目标架构为 ARM64、x86-64、x86-64。未在这些系统上执行。
- **Solaris、AIX、Haiku 和 Cygwin** 共用的 `poll` 路径已在 macOS 上用私有数据报对验证收发、超时、取消和截断处理。上述四个系统及 DragonFly BSD 和通用 BSD 尚未分别完成原生验收。
- **Emscripten、WASI 和 Generic** 已分别在 Node.js、Node.js WASI 和 macOS 的 Generic 构建中执行无原生后端的回归。覆盖不支持的操作、异步接管失败后的所有权和自定义设备流量统计。

用 `xmake lua benchmark/net-proxy/platform-tests.lua` 单独验证平台映射。该检查只验证配置逻辑。要复测 OpenHarmony 的两个链接目标，将 `OHOS_NATIVE` 指向包含 `llvm` 和 `sysroot` 的 Native SDK 目录。

```sh
python3 benchmark/net-proxy/release-check.py --build-only \
    --cmake-toolchain "$OHOS_NATIVE/build/cmake/ohos.toolchain.cmake" \
    --xmake-arg=-p --xmake-arg=harmony --xmake-arg=-a --xmake-arg=arm64-v8a \
    --xmake-arg=--toolchain=hdk --xmake-arg=--sdk="$OHOS_NATIVE"
cmake -S benchmark/net-proxy/harmonyos -B build/net-proxy-ohos \
    --toolchain "$OHOS_NATIVE/build/cmake/ohos.toolchain.cmake" -DOHOS_ARCH=arm64-v8a
cmake --build build/net-proxy-ohos
```

## Windows 原生 Wintun 与 WinINet

```powershell
xmake f --net_proxy_only=y
xmake build net_proxy_windows_smoke
xmake run net_proxy_windows_smoke --proxy
xmake run net_proxy_windows_smoke --wintun 'C:\test\wintun.dll'
```

`--proxy` 在一次性 Windows 用户会话中比较应用前、应用后和恢复后的 WinINet 设置，并独立修改设置，验证恢复时会报告冲突并保留这一修改。测试期间代理会指向本机。`--wintun` 需要安装适配器的权限和与目标架构匹配的 Wintun DLL。失败时显示错误类别、编号和系统说明。Wine 结果仅用于记录 WinINet 兼容性。 [Wintun 签名二进制](https://www.wintun.net/)

## Android

用已安装的 Android 35 SDK、支持 ARM64 的 NDK 和 JDK 构建一次性测试 APK。

```sh
python3 benchmark/net-proxy/android/build.py \
  --sdk /path/to/android-sdk --ndk /path/to/android-ndk \
  --java-home /path/to/jdk --build-tools 35.0.0 --output /tmp/xos-vpn-smoke.apk
adb install /tmp/xos-vpn-smoke.apk
adb shell am start -n org.xos.netproxy.smoke/.SmokeActivity
adb logcat -s XosVpnSmoke
```

在系统对话框先取消，确认日志出现 `DENIED`。重新启动并允许，检查 `PASS tunnel`。Android 29 或更新版本还会验证 VPN 作用域内的 HTTP 代理设置以及停止后恢复。重新构建会生成新的测试签名，再安装前可在**同一台隔离测试设备**卸载旧测试包。 [Android VPN 授权与生命周期](https://developer.android.com/develop/connectivity/vpn)

## iOS

在 Xcode 的隔离测试 App 中添加 Packet Tunnel App Extension，扩展 bundle ID 使用 App bundle ID 加 `.packet-tunnel`。App 编译 `ios/SmokeAppDelegate.swift` 和 `ios/VpnSmokeProfile.swift`，使用 App Delegate 的窗口时关闭场景清单。扩展编译 `ios/SmokePacketTunnelProvider.mm` 和 `udp-probe.cc`，链接 `net-proxy` 与 NetworkExtension。扩展 Info 使用 `ios/PacketTunnelInfo.plist`，两个目标用 `ios/PacketTunnel.entitlements` 对应的 Network Extensions 能力和真实设备的签名描述文件。若宿主触发本地网络授权，添加 `NSLocalNetworkUsageDescription` 并在测试设备确认。

安装签名 App 后运行测试，先拒绝系统配置，然后重新运行并允许。App 检查 UDP 回包并移除自己创建的配置。扩展日志中的 `XOS VPN PASS` 确认双向流量统计通过。未签名构建只用于编译和链接验证。 [Apple VPN 配置接口](https://developer.apple.com/documentation/networkextension/netunnelprovidermanager) · [Network Extension 部署规则](https://developer.apple.com/documentation/technotes/tn3134-network-extension-provider-deployment)

## HarmonyOS

在 DevEco Studio 的 Stage 测试应用加入 `harmonyos/SmokeVpnExtension.ets`，在 `module.json5` 的 `extensionAbilities` 注册名称为 `SmokeVpnExtension`、类型为 `vpn`、指向该源文件的条目，并声明 `ohos.permission.INTERNET`。将 `harmonyos/CMakeLists.txt` 作为该测试应用的 native 构建入口，把 `harmonyos/index.d.ts` 放到 `libxos_net_proxy_smoke.so` 对应的 types 模块下。使用实际装机签名与设备系统支持的 VPN 扩展能力。

从前台调用 `StartVpnSmoke(bundleName)`，系统接受后等待扩展日志 `XOS VPN READY`，再调用 `VerifyVpnSmokeUdp()`。扩展只将测试包交给 native 检查，并在结束时销毁自己的 VPN 连接。Native 层持有 fd 的副本，系统连接持有原 fd。失败日志保留 ArkTS 或 native 错误码。 [HarmonyOS VPN 扩展](https://developer.huawei.com/consumer/cn/doc/harmonyos-references/js-apis-net-vpnextension/) · [HarmonyOS UDP Socket](https://developer.huawei.com/consumer/cn/doc/harmonyos-references/js-apis-socket/)
