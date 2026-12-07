# 原生网络验收

在隔离设备或虚拟机中运行。测试使用文档保留地址 `198.51.100.29` 和 `198.51.100.30`，只添加测试路由。包探针要求收到精确的 UDP 回包，并检查虚拟网卡的双向包数和字节数。

## Windows 原生 Wintun 与 WinINet

```powershell
xmake f --net_proxy_only=y
xmake build net_proxy_windows_smoke
xmake run net_proxy_windows_smoke --proxy
xmake run net_proxy_windows_smoke --wintun 'C:\test\wintun.dll'
```

`--proxy` 在一次性 Windows 用户会话中比较应用前、应用后和恢复后的 WinINet 设置。测试应用阶段会临时指向本机端口 18080。`--wintun` 需要安装适配器的权限和与目标架构匹配的 Wintun DLL。失败时显示错误类别、编号和系统说明。Wine 结果仅用于记录 WinINet 兼容性。 [Wintun 签名二进制](https://www.wintun.net/)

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
