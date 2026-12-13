# Seal

Seal 为插件、可执行文件和普通二进制生成独立的 **384 字节二进制 `.sig` 文件**。
签名只读取原文件，适用于 Windows `.dll`、Linux `.so` 和 macOS `.dylib`。

**发布时交付插件和对应的 `.sig`。宿主使用自己信任的公钥验签。**
私钥只保留在签名环境中。不要使用插件包提供的公钥来决定是否信任该插件。

## 构建

在项目根目录执行以下命令。需要 C++20、xmake 和项目 Crypto 组件支持的 OpenSSL 3.6+ SDK。
示例使用本机 Homebrew 路径，其他环境请指定包含 `include` 和 `lib` 的 SDK 目录。

```sh
xmake f --seal_only=y --crypto_openssl_root=/opt/homebrew/opt/openssl@3.6
xmake build seal-tool
xmake run seal-tool --help
```

工具目标为 `seal-tool`，生成的可执行文件为 `seal` 或 `seal.exe`。下文假设它已在
`PATH` 中。也可以把命令开头的 `seal` 换成工具的完整路径。

## 快速开始

以当前目录的 `plugin.dylib` 为例。其他平台只需替换插件文件名。

### 1. 首次生成密钥

```sh
seal keygen private.pem public.pem
```

- `private.pem` 是未加密的 PKCS#8 私钥。请在受限目录中生成并保管，禁止随产品发布。
- `public.pem` 是 SPKI 公钥。将它编译进宿主，或通过可信渠道预置到受保护的位置。

同一发布密钥可以签署多个版本。每次重新生成密钥都会产生不同的公钥。

### 2. 签署最终版本

```sh
seal sign private.pem plugin.dylib
```

默认在原文件旁生成 `plugin.dylib.sig`，保留完整文件名和扩展名。
先完成编译、裁剪和平台签名，再运行 Seal。之后只要插件内容发生变化，就需要重新签名。

如果插件已位于签名完成的 macOS `.app` 内，请把签名文件写到包外，避免改变包内容。
例如在 `MyApp.app` 所在目录执行以下命令。

```sh
seal sign private.pem MyApp.app/Contents/PlugIns/plugin.dylib release.sig
seal verify public.pem MyApp.app/Contents/PlugIns/plugin.dylib release.sig
```

### 3. 加载前验签

```sh
seal verify public.pem plugin.dylib plugin.dylib.sig
```

**必须显式传入公钥、原文件和签名文件。** 即使同名 `.sig` 就在原文件旁，也不能省略。
脚本应检查退出码，只有返回 `0` 才允许继续。

| 退出码 | 含义 |
| --- | --- |
| `0` | 命令成功，验签成功时输出 `OK` |
| `1` | 验签未通过，包括文件缺失、密钥无效、签名错配或内容被修改 |
| `2` | 命令参数有误，或生成密钥、签名、写入输出时出错 |

工具拒绝覆盖已有输出。重新签名时可以指定一个新的输出路径。
POSIX 新文件默认仅所有者可读写，Windows 继承目录权限。发布时确保宿主可读取签名文件。
写入中断或密钥生成失败时，检查并妥善处理已创建的文件。

## C++ 接入

在已加载 Seal 组件的 xmake 项目中，给宿主目标添加以下配置。

```lua
set_languages("cxx20")
set_exceptions("cxx")
add_deps("seal")
```

### 宿主验签

包含 `<seal/seal.h>`。注意参数顺序，C++ 接口先传原文件，命令行先传密钥。
下面的示例使用宿主预置的公钥文件。

```cpp
#include <seal/seal.h>

int main() {
    const bool valid = XOS::Seal::VerifyFile("plugin.dylib", "public.pem", "plugin.dylib.sig");
    return valid ? 0 : 1;
}
```

如果宿主内置公钥，可在启动时将可信的 PEM 文本 `publicKeyPem` 解析一次并复用。
以下代码放在宿主的验签函数内，`pluginPath` 和 `signaturePath` 分别指向插件与签名文件。

```cpp
const auto publicKey = XOS::Crypto::CreatePublicKey(XOS::Crypto::AsBytes(publicKeyPem));
const bool valid = XOS::Seal::VerifyFile(pluginPath, publicKey, signaturePath);
```

使用签名路径的 `VerifyFile` 返回 `bool`，任何读取或验证失败都返回 `false`。
`CreatePublicKey` 解析失败会抛出异常。宿主遇到异常或返回 `false` 时都应拒绝加载。

Seal 不加载或锁定插件。请将插件和依赖库放在受保护的目录，防止验签后文件被替换。
验签只覆盖指定文件，其他依赖库需要单独验证。

### 发布工具签名

以下代码可放在发布工具的函数内。生成密钥和写入签名失败时会抛出异常。

```cpp
XOS::Seal::GenerateKeyPair("private.pem", "public.pem");
XOS::Seal::SignFile("plugin.dylib", "private.pem");
```

如需自定义输出路径，使用 `SignFile("plugin.dylib", "private.pem", "release.sig")`。
更多文件和内存接口见 [seal.h](seal.h)。

## 字符串签名

[SignedString](signed-string.h) 把原文和签名放进同一个可传输的 ASCII 字符串。
**原文可被任何人读取。签名不提供保密性。** 文件签名仍单独保存为二进制 `.sig`。

### C++ 调用

包含 `<seal/signed-string.h>`。下面的示例使用已生成的 PEM 文件。

```cpp
#include <seal/signed-string.h>

int main() {
    using XOS::Seal::SignedString;

    const auto token = SignedString::Sign("插件授权", "private.pem");
    const auto text  = SignedString::VerifyAndExtract(token, "public.pem");
    return text && *text == "插件授权" ? 0 : 1;
}
```

| 方法 | 返回值 |
| --- | --- |
| `Sign(text, privateKey)` | 签名字符串。密钥或签名错误会抛出异常 |
| `Verify(token, publicKey)` | 格式和签名均有效时返回 `true` |
| `VerifyAndExtract(token, publicKey)` | 验签成功返回原文，失败返回 `std::nullopt` |
| `ExtractUnverified(token)` | 仅解码预览，格式错误返回 `std::nullopt`，不可用于授权 |

密钥参数可传 PEM 路径，也可传已加载的 `XOS::Crypto::KeyObject`。需要使用原文时，
直接调用 `VerifyAndExtract` 即可。合法空字符串返回有值的空字符串。
原文按字节处理，保留中文、换行和内嵌零字节。文件与字符串用于不同信任场景时建议使用不同密钥对。

### 命令行

命令从标准输入读取全部字节，结果写入标准输出，不附加换行。以下示例在 POSIX shell 下运行。

```sh
printf '%s' '插件授权' | seal sign-string private.pem > token.txt
seal verify-string public.pem < token.txt > verified.txt
seal extract-unverified < token.txt > preview.txt
```

`verify-string` 只有在验签通过后才输出原文。失败时退出码为 `1`，请检查退出码。
不要手动在 token 末尾添加换行。格式为 `seal1.<原文的Base64url>.<签名的Base64url>`，
两段编码均无填充。签名覆盖版本、首个点和编码后的原文。

## 文件签名格式和验证范围

- 算法为 RSA-3072、PSS、SHA-256、MGF1-SHA-256，盐长度为 32 字节。文件按 64 KiB 分块读取。
- `.sig` 只包含 384 字节原始签名，无文件头、Base64 编码或附加换行。存储和传输时按二进制处理。
- 签名绑定文件内容。重命名不影响验签，复制签名到内容不同的文件会验签失败。
- 旧插件配上原来的有效签名仍能通过。需要阻止回退时，宿主应另行检查允许的版本。
- Seal 验签独立于操作系统的代码签名和公证。

## 测试

```sh
python3 benchmark/run-clean.py --seal_only=y --crypto_openssl_root=/opt/homebrew/opt/openssl@3.6
PATH=/opt/homebrew/opt/openssl@3.6/bin:$PATH python3 benchmark/run-clean.py --seal_only=y --crypto_openssl_root=/opt/homebrew/opt/openssl@3.6 -- python3 benchmark/seal/smoke.py
```
