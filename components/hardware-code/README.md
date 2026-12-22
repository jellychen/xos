# Hardware Code

## 快速接入

**只读取机器码** 时链接 `hardware-code`，调用 `XOS::HardwareCode::Get()`。

**离线激活** 使用下面的 H2 接口。客户端只需保存一条激活码，申请码用完即可丢弃。不要把 `Get()` 的结果当作 H2 申请码。

### 准备

客户端和发行端的 xmake 目标都加入以下配置。Seal 需要启用 Crypto 的 hash 和 signature 后端。

```lua
set_languages("cxx20")
set_exceptions("cxx")
add_deps("hardware-code", "seal")
```

使用安装后的激活 SDK 时，将 hardware-code、Seal、Crypto 和 Common 安装到同一目录，并将该目录下的 `include` 加入头文件搜索路径。独立构建 Seal 时会随库安装所需的 Common Base64 和 Result 头文件。

两端使用相同的产品标识，按产品和授权档位区分。上线后保持不变。

```cpp
#include <hardware-code/activation.h>

namespace HC = XOS::HardwareCode;
constexpr std::string_view kProduct = "com.example.pet.pro";
```

### 1. 客户端生成申请码

用户点击“申请激活”时执行。将非空的 `application` 发给发行端。

```cpp
const auto application = HC::Apply(kProduct);
```

返回 134 个字符的字符串。空串表示申请失败，例如设备缺少受支持的硬件密钥或当前无权访问密钥。此时停止申请，不能自动改用低等级授权。

### 2. 发行端签发激活码

核对订单、授权档位和签发配额后调用。这里的 `application` 是收到的申请码，`privateKey` 只保存在发行端。产品标识由可信订单确定。

```cpp
const auto activation = HC::Issue(kProduct, application, privateKey);
```

返回 647 个字符的激活码，包含申请信息和发行签名。空串表示签发失败。把完整字符串交给用户，保留中间的点号。两种码都适合复制粘贴，不接受额外空格或换行。

### 3. 客户端验证激活码

用户粘贴激活码时验证，成功后只保存 `activation`。以后每次启动从本地读取它，调用同一行代码。公钥固定在应用中，不能从激活码或用户输入加载。

```cpp
const bool active = HC::Verify(kProduct, activation, publicKey);
```

只有 `true` 才能开放授权功能。验签和硬件操作在工作线程执行一次，业务代码复用本次运行的结果。用户、授权或产品发生变化时重新验证。不要把 `active` 持久化，也不要在渲染循环里反复验签。

### 首次准备签发密钥

用项目的 [Seal 工具](../seal/README.md) 在受限目录生成一对专用于授权的 RSA-3072 密钥。只需生成一次，保管好原密钥。更换公钥会影响已签发的激活码。

```sh
seal keygen private.pem public.pem
```

发行端从安全存储读取 `private.pem` 的文件内容到 `privatePem`，初始化一次。

```cpp
const auto privateKey = XOS::Crypto::CreatePrivateKey(XOS::Crypto::AsBytes(privatePem));
```

客户端只内置 `public.pem` 的文件内容 `publicPem`，初始化一次。

```cpp
const auto publicKey = XOS::Crypto::CreatePublicKey(XOS::Crypto::AsBytes(publicPem));
```

两个 PEM 参数都是文本内容，不能直接传文件路径。密钥解析异常时停止签发或拒绝激活。不要向客户端分发私钥。

## H2 平台要求与安全边界

验证先检查文本格式、产品和发行签名，再检查本地身份。匹配后用设备私钥签署全新随机挑战并验证，最后核对公钥摘要。启用 H2 的产品应禁用旧授权入口。

| H2 平台 | 运行条件 |
| --- | --- |
| Windows | [平台密钥提供程序](https://learn.microsoft.com/en-us/windows/win32/api/ncrypt/nf-ncrypt-ncryptcreatepersistedkey) 提供硬件 ECDSA P-256 和禁止导出的用户密钥，另外校验 D1 来源。变更 Windows 用户、清除 TPM 或重装系统可能需要重新签发。 |
| Apple | 需要 [Secure Enclave](https://developer.apple.com/documentation/security/protecting-keys-with-the-secure-enclave) 和应用钥匙串访问权限。macOS 还要能读取平台和数据卷标识。模拟器或无安全硬件时无法使用。 |
| Linux | 构建时检测 TPM2-TSS 的 esys、tctildr 头文件和库。运行时需要 device 传输插件、/dev/tpmrm0 访问权限、允许空授权的 owner 层级和有效 machine-id。通过 [CreatePrimary](https://tpm2-tss.readthedocs.io/en/latest/group___esys___create_primary.html) 从 TPM 种子按产品派生临时密钥，校验后释放，无需读取受限 DMI。清除 TPM 会改变密钥。 |
| Android 和 Wear OS | 将 `platform/android/HardwareKey.java` 加入应用，使用 API 31 以上编译，运行时最低 API 23。保留类及成员名称，R8 规则为 `-keep class xos.hardwarecode.HardwareKey { *; }`。加载包含 JNI 入口的动态库后，在首次使用前调用 `xos.hardwarecode.HardwareKey.Initialize(context)`，检查返回值。由已附加到 JVM 的工作线程调用 H2。仅接受 [KeyInfo](https://developer.android.com/reference/android/security/keystore/KeyInfo) 判定为硬件保护的本机生成密钥。 |
| 其他目标 | 没有硬件证明后端，H2 拒绝签发和验证。基础机器码仍可用。 |

**信任边界**　H2 只在本机检查持有能力。请求中的公钥摘要和产品摘要可以自行构造，`IsRequestFor` 只检查格式与产品匹配。发行端没有收到硬件证明链，无法凭这 100 字节断言设备真实、未被修改或唯一。高风险在线业务还需要服务端随机挑战、平台证明与服务端权限检查，例如 [Android 密钥证明验证](https://developer.android.com/privacy-and-security/security-key-attestation)。本地验证无法阻止已被修改的客户端跳过检查，也无法处理离线撤销或整台虚拟机连同虚拟 TPM 一起克隆。

## 已有二进制接口的兼容性

原有 `Enroll(product)`、`IsRequestFor(product, request)` 和四参数 `Verify(product, request, signature, publicKey)` 继续可用。申请码是 100 字节 H2 请求的无填充 Base64url 编码。激活码拼接申请码、一个英文句点和 384 字节签名的无填充 Base64url 编码，签名覆盖原始 100 字节。请求依次包含标记 `58 48 32 00`、产品摘要、本地身份摘要和设备公钥摘要，三个摘要各 32 字节。普通接入无需手动编解码。

## 只获取基础机器码

```cpp
#include <hardware-code/hardware-code.h>

const auto code = XOS::HardwareCode::Get();
```

返回进程内有效的只读 `std::string_view`。成功后所有线程共用缓存。失败时返回空串，可稍后重试。

机器码由 2 字节类型和 64 个小写十六进制字符组成。激活码必须覆盖完整的 66 字节 ASCII 文本。不要去掉前缀，也不要信任激活文件中自带的机器码。

| 前缀 | 平台 | 使用的标识 |
| --- | --- | --- |
| D1 | Windows 桌面、MinGW、Cygwin | [RSMB](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getsystemfirmwaretable) Type 1 UUID 和注册表 64 位视图 MachineGuid |
| D1 | macOS | IOPlatformUUID 和 /System/Volumes/Data 卷 UUID |
| D1 | Linux | /sys/class/dmi/id/product_uuid 和 /etc/machine-id |
| I1 | iOS、iPadOS、watchOS、tvOS、visionOS | 应用钥匙串中的随机值，使用 [ThisDeviceOnly](https://developer.apple.com/documentation/security/ksecattraccessibleafterfirstunlockthisdeviceonly) |
| I1 | Android、Wear OS、HarmonyOS | 应用私有目录中的随机值 |
| I1 | BSD、FreeBSD、NetBSD、OpenBSD、DragonFly、AIX、Solaris、Haiku | 当前用户目录或应用私有目录中的随机值 |
| I1 | Emscripten | 浏览器主线程通过 Web Crypto 生成，保存在当前源的 localStorage |
| I1 | WASI | 系统随机源和预打开的持久目录 |
| I1 | generic | 宿主预置的随机值 |

D1 绑定设备和系统。Windows 不读取 CPU、内存、显卡、网卡和硬盘序列号。两项来源不变即可沿用原授权。更换主板、固件重写 UUID、重装系统或重建数据卷可能需要重新签发。Linux 普通用户常常无法读取 DMI，无权读取时返回空串，避免自动降低绑定强度。

I1 只绑定安装或用户存储。清除存储会改变机器码，复制存储可能复制授权。**要求设备间不可迁移的产品应在客户端和发行端同时拒绝 I1。** 类型前缀不提供硬件真实性证明。即使使用 D1，虚拟机克隆、伪造标识或修改客户端也可能绕过离线限制。要验证真实设备，还需硬件不可导出的密钥和服务端挑战验证。

## 存储初始化

- POSIX 共享实现用系统随机源创建仅本人可读写的 16 字节文件 `.xos-install-v1`。默认目录为 HOME。可以在进程初始化阶段将 `XOS_HARDWARE_CODE_DIR` 设为已存在的应用私有目录。禁止使用公共或跨设备同步的目录。
- Android 和 Wear OS 应在第一次调用前用 `android.system.Os.setenv("XOS_HARDWARE_CODE_DIR", context.getNoBackupFilesDir().getAbsolutePath(), true)` 指定应用目录。HarmonyOS 默认使用 `/data/storage/el2/base/files`。
- WASI 默认使用预打开的当前目录，需要持久读写权限。generic 缺少统一的系统随机源，由宿主在私有工作目录中预置同名文件，内容为安全随机源产生的 16 字节二进制数据。
- 浏览器禁用持久存储、钥匙串锁定、标识缺失或文件格式错误时，组件拒绝发码。请在真实存储可用后重试。

## 旧版 D1 离线签发和校验

机器码是公开请求。签发私钥只保存在受控发行端，客户端固定可信公钥。默认产品域为 XOS，每个产品和授权档位使用独立密钥。不要把机器码用作加密密钥，也不要用授权密钥签署任意数据。

使用项目的 `seal` 目标时，发行端先核对订单、授权范围、请求长度、类型和字符集，然后执行 `XOS::Seal::Sign(XOS::Crypto::AsBytes(code), privateKey)`。返回 384 字节 RSA-3072 PSS 签名，可用 Base64 传输。

下面的客户端示例只接受 D1，signature 为解码后的原始签名。启动或替换激活码时验签一次，业务逻辑复用当次结果。

```cpp
const auto code = XOS::HardwareCode::Get();
bool active = false;
try {
    active = code.starts_with("D1") &&
             signature.size() == XOS::Seal::kSignatureSize &&
             XOS::Seal::Verify(XOS::Crypto::AsBytes(code), pinnedPublicKey, signature);
} catch (...) {
    active = false;
}
```

机器码生成和 H2 请求生成可独立于 OpenSSL 运行。Seal 需要启用 Crypto 的 hash 和 signature。纯离线永久授权不含撤销、过期和次数控制。

## 自定义产品域

`Read("com.example.pet.pro")` 每次重新采集并返回可选的 32 字节摘要。宿主已有两个独立的 16 字节稳定标识时可调用 `Derive(product, device, installation)`。这些二进制接口保留原有协议，调用方需自行区分绑定级别，不要与 Get 的文本签名混用。

v1 摘要输入依次拼接 ASCII 前缀 `XOS/hardware-code/v1/`、产品标识原始字节（1 至 128 字节）、设备值和安装值，不含终止符。安装模式使用固定域标记代替设备字段。只传输结果，避免记录原始标识。

## 验证

```sh
python3 benchmark/run-clean.py --hardware_code_only=y -m release -y -- xmake test
```

可加 `--crypto_openssl_root=/path/to/openssl` 指向项目支持的 SDK。无原生加密后端时仍运行机器码测试，跳过 Seal 签名。测试输出首次采集、缓存查询、重复派生和验签耗时，不输出机器码。

H2 测试使用真实发行签名与测试专用的模拟设备，不改动本机密钥。它检查逐字节篡改、跨产品、错误发行方、机器复制和密钥丢失。运行性能测试可将最后的命令换成 `xmake run hardware-code-tests`，其中 Verify 数值仅包含 RSA 验签，不含设备操作。
