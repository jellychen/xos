# macFUSE ABI headers

The three headers are unmodified copies from the [macFUSE library include directory](https://github.com/macfuse/library/tree/7a6cdd2b6e11071a706f4295aa931c65223ba953/include) at commit `7a6cdd2b6e11071a706f4295aa931c65223ba953`. The upstream notices are intact. The license file [COPYING.LIB](COPYING.LIB) is from the same revision.

Strata builds its macOS FSKit adapter against the FUSE 2.9 API without bundling an implementation. [mac-fuse.cc](../mac-fuse.cc) resolves the installed library at runtime. A custom build can supply compatible headers with `--strata_fuse_root`. See [macFUSE backends](https://github.com/macfuse/macfuse/wiki/FUSE-Backends).

| File | SHA-256 |
| --- | --- |
| fuse.h | `1713401655a852ec02499eae26180ff43b32eb6375ab2b89ca86801ad434a0f0` |
| fuse_common.h | `d5aeeda88627eab45aff24a285119e38f8bcb42af38422b9e2666f841e1889e7` |
| fuse_opt.h | `ae678aebb063aba3112c9b2f62c013e7490daaf29ee4a41edf602eb6775bb563` |
| COPYING.LIB | `dc626520dcd53a22f727af3ee42c770e56c97a64fe3adb063799d8ab032fe551` |
