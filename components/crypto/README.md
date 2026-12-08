# Crypto

`crypto` 是独立的 C++20 静态库。公共入口是 `<crypto/crypto.h>`，命名空间为
`XOS::Crypto`。实现直接使用目标平台的 OpenSSL `libcrypto`，无需 Node.js、V8、JavaScript
运行时或 OpenSSL 命令行。Node.js 用于生成部分参考测试向量。

## 构建与安装

~~~sh
python3 benchmark/run-clean.py --crypto_only=y -m release -- xmake test
~~~

根项目可用 `--crypto=y` 启用目标，其他目标通过 `add_deps("crypto")` 链接。
`--crypto_openssl_root=/path/to/openssl` 指定包含 `include` 和 `lib` 的目标 OpenSSL SDK。
未指定 SDK 时 xmake 使用包仓库的 `openssl3`。库需要 OpenSSL 3.6 或更新版本及其默认
provider。发布构建应使用上游仍提供安全修复的版本。

CMake 项目通过 `find_package(XOSCrypto CONFIG REQUIRED)` 和
`target_link_libraries(app PRIVATE XOS::crypto)` 连接已安装的 SDK。预编译 SDK 要求使用
同一 OpenSSL 主版本，且次版本不早于构建时使用的版本。

~~~sh
cmake -S components/crypto -B build/crypto -DOPENSSL_ROOT_DIR=/path/to/openssl \
    -DCMAKE_BUILD_TYPE=Release -DXOS_CRYPTO_BUILD_TESTS=ON
cmake --build build/crypto --config Release
ctest --test-dir build/crypto -C Release --output-on-failure
cmake --install build/crypto --config Release --prefix /path/to/sdk
~~~

交叉构建需提供目标 C++ 工具链和对应的 OpenSSL SDK。交叉链接仅能确认可生成目标二进制。
WASI、浏览器及缺少兼容 OpenSSL SDK 的目标目前没有独立后端。

两套测试已在 macOS ARM64、macOS x86_64（Rosetta）、Linux ARM64 虚拟机、Windows x64
（Wine）、Android ARM64 API 35 模拟器及 tvOS 26 ARM64 模拟器上通过。
Android 测试程序以 API 24 为最低链接版本。iOS ARM64 模拟器目标完成了编译和链接。
Windows 实机、iOS 运行和其他目标仍待验证。

## xmake 算法开关

编辑 [xmake.config.lua](xmake.config.lua) 中的 `CRYPTO_ALGORITHMS`，然后重新配置并编译。
所有条目默认都是 `true`。例如，把 `argon2 = true` 改为 `argon2 = false` 即可移除
Argon2 的接口和实现。PBKDF2、HKDF、scrypt 和 Argon2 可以分别开关，其余条目按操作族开关。

已安装的 `<crypto/crypto.h>` 提供当前构建的 `XOS_CRYPTO_HAS_*` 宏，值为 `1` 或 `0`。
可以使用 `#if XOS_CRYPTO_HAS_ARGON2` 在调用处判断。关闭对应操作族后，`GetHashes()`、
`GetMacs()`、`GetCiphers()` 和 `GetCurves()` 返回空列表，`GetCipherInfo()` 返回空值。

`hash = false` 也会隐藏依赖流式摘要的 `CreateSign()`、`CreateVerify()` 和 X.509 指纹接口。
只要 `signature = true`，`SignData()` 和 `VerifyData()` 仍然可用。开关控制
`XOS::Crypto` 的接口和实现，底层 OpenSSL 的算法由 OpenSSL 自身的构建选项控制。

独立 CMake 构建也默认打开所有算法组。可以用 `-DXOS_CRYPTO_ENABLE_ARGON2=OFF` 等参数裁剪。
选项名为 `XOS_CRYPTO_ENABLE_` 加对应开关的大写名称。

## C++ 用法

~~~cpp
#include <crypto/crypto.h>

namespace Crypto = XOS::Crypto;

auto hash = Crypto::CreateHash("sha256");
hash.Update(Crypto::AsBytes("hello"));
const auto digest = hash.Digest();
~~~

二进制输入使用 `ByteView`，结果通常使用拥有存储的 `Bytes`。`AsBytes()` 借用字符串现有
字节。流式对象由单个线程依次使用，密钥可在多个独立操作间共享。AEAD 解密中，只有
`Final()` 成功后才能信任 `Update()` 返回的数据。密钥和明文导出结果由调用方管理。

单条 AEAD 消息可用 `EncryptAead()` 和 `DecryptAead()`。解密只在认证标签验证成功后
返回明文，默认要求 16 字节标签。若协议使用其他长度，调用方应显式指定该长度。
调用方负责保证同一个密钥下的 nonce 唯一。

~~~cpp
const auto key = Crypto::RandomBytes(32);
const auto nonce = Crypto::RandomBytes(12);
const auto message = Crypto::AsBytes("hello");
const auto aad = Crypto::AsBytes("header");
const auto sealed = Crypto::EncryptAead("aes-256-gcm", key, nonce, message, aad);
const auto opened = Crypto::DecryptAead(
    "aes-256-gcm", key, nonce, sealed.ciphertext_, sealed.tag_, aad);
~~~

连续处理大块数据时，可以先用 `UpdateBufferSize()` 确定容量，再用
`UpdateInto()` 复用调用方的输出缓冲区。返回值是本次实际写入的字节数。
输入和可写区域需要分开，缓冲区过小时可以换一个缓冲区重试。

重复计算短消息摘要时，可以用 `HashDataInto()` 写入可复用的缓冲区。流式摘要用
`DigestSize()` 查询所需字节数，再用 `DigestInto()` 写入。缓冲区过小时可以更换后重试。
对同一算法连续处理独立消息时，可用 `ResetAndDigestInto()` 同时复用 digest 上下文和输出缓冲区。
`Reset()` 用于开始下一条流式消息。

~~~cpp
#include <array>
#include <crypto/crypto.h>

namespace Crypto = XOS::Crypto;

std::array<std::uint8_t, 32> digest;
auto hash = Crypto::CreateHash("sha256");
hash.ResetAndDigestInto(Crypto::AsBytes("hello"), digest);
hash.ResetAndDigestInto(Crypto::AsBytes("world"), digest);
~~~

Ed25519、Ed448、X25519 和 X448 等支持原始格式的密钥，可以用 `Export("raw-public")`
直接取得公钥字节。导入时使用 `CreatePublicKey(bytes, "raw-public", "ed25519")`，
其中最后一个参数是密钥算法。

参数错误和 provider 失败通过 C++ 异常报告，签名和证书检查返回布尔值或可空值。
`Submit(scheduler, operation)` 可将耗时操作交给宿主管理的调度器，并返回
`std::future`。排队任务需持有要处理的数据。

## 测试和基准

`crypto_tests` 运行功能回归测试。另一套 `crypto_provider_tests` 遍历当前 provider
公布的消息摘要、密码、MAC 和椭圆曲线名称，并测试签名、密钥协商、MODP 组和 KEM。
参考数据包含 Node.js 26.4.0 的 52 个摘要向量和 130 个密码向量，每个算例注明了算法名。
Node.js 只用于生成测试向量，测试程序直接读取仓库中的静态向量。默认 provider 的算法名称
数量会随 OpenSSL 版本变化。TLS 记录专用的密码和需签名密钥初始化的摘要不属于消息接口。

安装了匹配版本的 OpenSSL legacy provider 时，也可以扩展目录测试。通过
`OPENSSL_MODULES` 指定其模块目录，默认 provider 继续参与测试。

~~~sh
OPENSSL_CONF="$PWD/benchmark/crypto/legacy-provider.cnf" \
OPENSSL_MODULES=/path/to/ossl-modules build/crypto/xos_crypto_provider_tests
~~~

~~~sh
python3 benchmark/run-clean.py --crypto_only=y -m release -- \
    sh -c 'xmake build crypto_bench && xmake run crypto_bench'
~~~

CMake 构建可用 `cmake --build build/crypto --target xos_crypto_bench --config Release`
生成同一基准，比较 64 字节和 4 KiB 数据的摘要、流式加密耗时中位数。

[逐项 API 对照与覆盖边界](node-crypto-compatibility.md)
