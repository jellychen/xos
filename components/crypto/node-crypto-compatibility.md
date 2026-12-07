# 与 node:crypto 的逐项对照

以 Node.js 26.14 的公共文档核对成员，以本机 26.4.0 生成参考向量。原生接口使用 C++ 类型
和所有权规则。JavaScript 字符串编码重载、异常码、Node.js 流和回调时序当前没有兼容层。
具体算法可用性受目标 OpenSSL provider 和构建配置影响。

## 模块函数和属性

- `argon2` → `Submit` 调度 `Argon2Sync`。
- `argon2Sync` → `Argon2Sync`。
- `checkPrime` → `Submit` 调度 `CheckPrimeSync`。
- `checkPrimeSync` → `CheckPrimeSync`，候选值使用大端无符号字节。
- `constants` → `GetCryptoConstant` 和 `DefaultCipherList`。无 Node.js 命令行覆盖。
- `createCipheriv` → `CreateCipheriv`。
- `createDecipheriv` → `CreateDecipheriv`。
- `createDiffieHellman` → `CreateDiffieHellman`，接受自定义素数或位数。
- `createDiffieHellmanGroup` → `CreateDiffieHellmanGroup`。
- `createECDH` → `CreateECDH`。
- `createHash` → `CreateHash`。
- `createHmac` → `CreateHmac`。
- `createMac` → `CreateMac`。provider 专有参数覆盖不全。
- `createPrivateKey` → `CreatePrivateKey` 和 `ImportJwk`。支持 PEM、DER 和部分 raw/JWK。
- `createPublicKey` → `CreatePublicKey` 和 `ImportJwk`。支持 PEM、DER、证书和部分 raw/JWK。
- `createSecretKey` → `CreateSecretKey`。
- `createSign` → `CreateSign`。
- `createVerify` → `CreateVerify`。
- `decapsulate` → `Decapsulate`，可用 `Submit` 调度。
- `diffieHellman` → `DeriveSharedSecret`，可用 `Submit` 调度。
- `encapsulate` → `Encapsulate`，可用 `Submit` 调度。
- `fips` → `GetFips` 和 `SetFips`，依赖宿主 FIPS 配置。
- `generateKey` → `Submit` 调度 `GenerateKeySync`。
- `generateKeySync` → `GenerateKeySync`，覆盖 AES 和 HMAC。
- `generateKeyPair` → `Submit` 调度 `GenerateKeyPairSync`。
- `generateKeyPairSync` → `GenerateKeyPairSync`。通过 `Export` 单独编码返回的密钥。
  此入口的 DH 生成使用命名组，显式域参数通过 `CreateDiffieHellman` 使用。
- `generatePrime` → `Submit` 调度 `GeneratePrimeSync`。
- `generatePrimeSync` → `GeneratePrimeSync`，返回大端无符号字节。
- `getCipherInfo` → `GetCipherInfo`。
- `getCiphers` → `GetCiphers`。
- `getCurves` → `GetCurves`。
- `getDiffieHellman` → `GetDiffieHellman`。
- `getFips` → `GetFips`。
- `getHashes` → `GetHashes`。
- `getMacs` → `GetMacs`。查询的算法名称和别名来自 provider。
- `getRandomValues` → `GetRandomValues`，填充至多 65,536 字节。
- `hash` → `HashData`，返回原始字节。
- `hkdf` → `Submit` 调度 `HkdfSync`。
- `hkdfSync` → `HkdfSync`。
- `parsePKCS12` → `ParsePKCS12`。支持范围依赖 OpenSSL。
- `pbkdf2` → `Submit` 调度 `Pbkdf2Sync`。
- `pbkdf2Sync` → `Pbkdf2Sync`。
- `privateDecrypt` → `PrivateDecrypt`。
- `privateEncrypt` → `PrivateEncrypt`。
- `publicDecrypt` → `PublicDecrypt`。
- `publicEncrypt` → `PublicEncrypt`。
- `randomBytes` → `RandomBytes`，可用 `Submit` 调度。
- `randomFill` → `Submit` 调度 `RandomFillSync`，任务需持有缓冲区。
- `randomFillSync` → `RandomFillSync`，偏移和长度均使用字节。
- `randomInt` → `RandomInt`，可用 `Submit` 调度。
- `randomUUID` → `RandomUUID`，直接使用 OpenSSL DRBG。
- `randomUUIDv7` → `RandomUUIDv7`，同毫秒使用独立随机位。
- `scrypt` → `Submit` 调度 `ScryptSync`。
- `scryptSync` → `ScryptSync`。
- `secureHeapUsed` → `SecureHeapUsed`，返回已用字节。总量、利用率和最小分配尺寸未映射。
- `setEngine` → `SetEngine`，依赖 OpenSSL 的旧版 ENGINE 构建选项，目前只接受引擎标识。
- `setFips` → `SetFips`，应在宿主启动阶段调用。
- `sign` → `SignData`，可用 `Submit` 调度。
- `subtle` → 待实现。缺少 SubtleCrypto、CryptoKey、用途和可导出性规则。
- `timingSafeEqual` → `TimingSafeEqual`。
- `verify` → `VerifyData`，可用 `Submit` 调度。
- `webcrypto` → 待实现。已提供原生 `GetRandomValues` 和 `RandomUUID`。

## 类和对象方法

- `Certificate` → `Certificate`。包含 `ExportChallenge`、`ExportPublicKey`、`VerifySpkac`。
- `Cipheriv` → `Cipheriv`。包含 `Update`、`Final`、`SetAAD`、`SetAutoPadding`、`GetAuthTag`。
- `Decipheriv` → `Decipheriv`。包含 `Update`、`Final`、`SetAAD`、`SetAutoPadding`、`SetAuthTag`。
- `DiffieHellman` → `DiffieHellman`。包含 `GenerateKeys`、`ComputeSecret`、`GetGenerator`、
  `GetPrime`、`GetPrivateKey`、`GetPublicKey`、`SetPrivateKey`、`SetPublicKey`、`VerifyError`。
- `DiffieHellmanGroup` → `DiffieHellmanGroup`，公开命名组查询、密钥生成和共享密钥计算。
- `ECDH` → `ECDH`。包含 `ConvertKey`、`ComputeSecret`、`GenerateKeys`、`GetPrivateKey`、
  `GetPublicKey`、`SetPrivateKey`、`SetPublicKey`。
- `Hash` → `Hash`。包含 `Update`、`Digest`、`Copy`。
- `Hmac` → `Hmac`。包含 `Update`、`Digest`。
- `KeyObject` → `KeyObject`。包含 `Type`、`AsymmetricKeyType`、`GetAsymmetricKeyDetails`、
  `SymmetricKeySize`、`Equals`、`Export`。JWK 覆盖 oct、RSA、EC 和经典 OKP。
  `from(CryptoKey)`、`toCryptoKey`、STORE loader 和各种原始密钥格式的完整覆盖待实现。
- `Mac` → `Mac`。包含 `Update`、`Final`。
- `Sign` → `Sign`。包含 `Update`、`Final`。
- `Verify` → `Verify`。包含 `Update`、`Final`。
- `X509Certificate` → `X509Certificate`。包含 `Subject`、`Issuer`、`SerialNumber`、`Raw`、
  `Tbs`、`Signature`、`SignatureAlgorithm`、`SignatureAlgorithmOid`、`Version`、`ToString`、
  `Fingerprint`、`ValidFromDate`、`ValidToDate`、`IsCa`、`PublicKey`、`CheckIssued`、
  `CheckPrivateKey`、`CheckHost`、`CheckEmail`、`CheckIP`、`KeyUsage`、`Verify`。
  另提供 `Extensions`、`SubjectName`、`IssuerName`、`Fingerprint256`、`Fingerprint512`、
  `ToJSON`、`ValidFrom` 和 `ValidTo`。替代名称文字、AIA 文字、签发链对象及旧版对象尚未完整映射。

[Node.js 26 Crypto API](https://nodejs.org/docs/latest-v26.x/api/crypto.html)
