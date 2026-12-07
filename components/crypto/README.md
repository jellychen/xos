# Crypto

`crypto` 是独立的 C++20 静态库。公共入口是 `<crypto/crypto.h>`，命名空间为
`XOS::Crypto`。实现直接使用目标平台的 OpenSSL `libcrypto`，无需 Node.js、V8、JavaScript
运行时或 OpenSSL 命令行。Node.js 用于生成部分参考测试向量。

## 构建与安装

~~~sh
python3 benchmark/run-clean.py --crypto_only=y -m release -- xmake test crypto_tests/crypto
~~~

根项目可用 `--crypto=y` 启用目标，其他目标通过 `add_deps("crypto")` 链接。
`--crypto_openssl_root=/path/to/openssl` 指定包含 `include` 和 `lib` 的目标 OpenSSL SDK。
未指定 SDK 时 xmake 使用包仓库的 `openssl3`。库需要 OpenSSL 3.6 或更新版本及其默认
provider。发布构建应使用上游仍提供安全修复的版本。

CMake 项目通过 `find_package(XOSCrypto CONFIG REQUIRED)` 和
`target_link_libraries(app PRIVATE XOS::crypto)` 连接已安装的 SDK。

~~~sh
cmake -S components/crypto -B build/crypto -DOPENSSL_ROOT_DIR=/path/to/openssl \
    -DCMAKE_BUILD_TYPE=Release -DXOS_CRYPTO_BUILD_TESTS=ON
cmake --build build/crypto --config Release
ctest --test-dir build/crypto -C Release --output-on-failure
cmake --install build/crypto --config Release --prefix /path/to/sdk
~~~

交叉构建需提供目标 C++ 工具链和对应的 OpenSSL SDK。交叉链接仅能确认可生成目标二进制。
WASI、浏览器及缺少兼容 OpenSSL SDK 的目标目前没有独立后端。

本轮测试在 macOS ARM64 和 Linux ARM64 虚拟机上运行通过。Windows x64 使用 Zig/MinGW
交叉编译，并在 Wine 上运行通过。Windows 实机、其他架构以及移动系统尚未运行验收。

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

重复计算短消息摘要时，可以用 `HashDataInto()` 写入可复用的缓冲区。流式摘要用
`DigestSize()` 查询所需字节数，再用 `DigestInto()` 写入。缓冲区过小时可以更换后重试。

~~~cpp
#include <array>
#include <crypto/crypto.h>

namespace Crypto = XOS::Crypto;

std::array<std::uint8_t, 32> digest;
Crypto::HashDataInto("sha256", Crypto::AsBytes("hello"), digest);
~~~

Ed25519、Ed448、X25519 和 X448 等支持原始格式的密钥，可以用 `Export("raw-public")`
直接取得公钥字节。导入时使用 `CreatePublicKey(bytes, "raw-public", "ed25519")`，
其中最后一个参数是密钥算法。

参数错误和 provider 失败通过 C++ 异常报告，签名和证书检查返回布尔值或可空值。
`Submit(scheduler, operation)` 可将耗时操作交给宿主管理的调度器，并返回
`std::future`。排队任务需持有要处理的数据。

[逐项 API 对照与覆盖边界](node-crypto-compatibility.md)
