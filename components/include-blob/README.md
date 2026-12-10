# Include Blob

Embed a file in an executable or library and read it directly from static, read-only storage.

## Add a file

In **xmake**, add this line inside the target that uses the file.

```lua
add_rules("include-blob", {files = "assets/logo.png"})
```

Use a Lua list for multiple files. In external projects, load the rule once with
`includes("path/to/pet/components/include-blob")`. The rule defaults the target to C++20
if it has no C++ standard set.

In **CMake**, load the module after `project()`, then register the file on your target.

```cmake
include(path/to/pet/components/include-blob/IncludeBlob.cmake)
xos_include_blob(app assets/logo.png)
```

Paths are relative to the build file. The filename determines the asset name, so
`logo.png` becomes `Logo` and `app-logo.png` becomes `AppLogo`. The build regenerates
the asset when the file changes. The build host needs Python 3.8 or newer.

## Read the file

```cpp
#include "include-blob/Logo.h"

const auto bytes = XOS::Assets::Logo.Bytes();
```

- `Bytes()` returns a `std::span<const std::byte>`. Use `Data()` and `Size()` for pointer/length APIs.
- `Text()` returns all original bytes as a `std::string_view`, including any embedded NUL bytes.
  `CStr()` returns a NUL-terminated pointer for C APIs. The appended terminator is outside
  the span, text view, and size. Empty files are valid.
- All views borrow the same storage for as long as the executable or library is loaded.
  Access performs no runtime file I/O, allocation, or copying.

## Set a name or alignment

Give each asset a name unique within its target. Names are compared case-insensitively.
If two paths produce the same name, or a filename has no ASCII letters or digits before its
extension, choose a PascalCase name explicitly.

```lua
add_rules("include-blob")
add_files("assets/logo.png", {rule = "include-blob", blob = "AppLogo", blob_alignment = 16})
```

```cmake
xos_include_blob(app assets/logo.png AS AppLogo ALIGNMENT 16)
```

Storage is aligned to 64 bytes by default. Choose a power of two supported by the target
compiler and linker, up to 8192.

## Toolchains and other build systems

GNU-style assemblers on supported Mach-O and ELF targets put the input bytes directly into a
read-only section. Windows and other targets can use the generated standard C++ source.
To force standard C++ on any toolchain, use `blob_portable = true` on the xmake file or add
`PORTABLE` to the CMake call. CMake also accepts `-DXOS_INCLUDE_BLOB_PORTABLE=ON` for all assets.

For other build systems, run the generator directly and compile the generated source once.

```sh
python3 path/to/pet/components/include-blob/generate.py assets/logo.png --output-dir generated
```

Add both `generated` and the Pet repository root to your include paths, and compile
`generated/include-blob/Logo.cc` with your target. Make the generation step depend on the
asset and the generator. Use `--scope <target-name>` if independently generated targets
linked into the same program use the same asset name.
