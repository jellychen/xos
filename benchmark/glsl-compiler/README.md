# GLSL compiler checks

Run from the project root. The compiler and its six built-in tests use the project libraries only.

```sh
python3 benchmark/run-clean.py --glsl_compiler_only=y -m release
python3 benchmark/run-clean.py --glsl_compiler_only=y -m release -- python3 benchmark/glsl-compiler/check-host.py
python3 benchmark/run-clean.py --glsl_compiler_only=y -m release -- python3 benchmark/glsl-compiler/validate.py --source
```

The host test uses a C++ compiler and Node.js. The last command needs `spirv-val` and
`glslangValidator` on PATH. Add `--vulkan` for compute execution with Vulkan headers and a
local driver. Add `--metal` on macOS for compute and offscreen rendering with Swift and Metal.
Only the project's bounded fixtures run on a device. The source and Vulkan tests also
use a small CPU evaluator for the three straight-line wide arithmetic fixtures. The
16-bit population count fixture explicitly widens the reference operand to 32 bits
for Vulkan 1.2 validation. The evaluator rejects unrecognized instructions.

With `--vulkan`, the runner compares the original compute source compiled by glslang
and the project's own emitter against the same CPU answers. It also executes the available
GLSL, ESSL and HLSL round trips. The specialization test reuses the same binaries
with default constants and with Boolean and integer overrides set at pipeline creation.
Two deliberate mismatches check the result and guard
comparisons. A separate offscreen test mixes both compilers' Picasso vertex and fragment
shaders in all four combinations and checks each pixel.

## Standalone Vulkan compiler

```sh
xmake build glsl-vk
xmake run glsl-vk -V --target-env vulkan1.2 -S vert -g0 -Os -o /tmp/example.spv example.vert
```

The optional target takes one complete source and an explicit output path. Stage suffixes
can replace `-S`. The default is Vulkan 1.0 and the CLI accepts Vulkan 1.0 through 1.3.
Vulkan 1.1 selects SPIR-V 1.3. For SPIR-V 1.4 on Vulkan 1.1, supply both
`--target-env vulkan1.1 --target-env spirv1.4` and enable the extension at runtime.
Ray and mesh stages select 1.4 automatically on Vulkan 1.2 and later. Classic stages
otherwise default to SPIR-V 1.0. The CLI accepts `-DNAME` and `-DNAME=value`.
Debug records are omitted and `-Os` uses the project's AST passes.
Unsupported flags and unsupported language constructs produce a nonzero exit status.
The CLI has no dependency on the external test libraries.

## Optional corpus replay

Build the independent test tools outside the repository. The following example uses macOS,
glslang 16.0.0 and SPIRV-Tools 2025.5. Set `EXTERNALS` to the directory containing local
checkouts of glslang, spirv-tools and spirv-headers. The test process links these libraries
to compare results. The runtime compiler does not use them.

```sh
export WORK="$(mktemp -d)"
export EXTERNALS
cmake -S "$EXTERNALS/glslang" -B "$WORK/ref" -DCMAKE_BUILD_TYPE=Release -DENABLE_OPT=OFF -DGLSLANG_TESTS=OFF
cmake --build "$WORK/ref" --parallel
cmake -S "$EXTERNALS/spirv-tools" -B "$WORK/val" -DCMAKE_BUILD_TYPE=Release -DSPIRV_SKIP_TESTS=ON -DSPIRV_WERROR=OFF -DSPIRV-Headers_SOURCE_DIR="$EXTERNALS/spirv-headers"
cmake --build "$WORK/val" --target spirv-val --parallel
python3 benchmark/run-clean.py --glsl_compiler_only=y -m release -- sh -ec '
    xmake build glsl-spir-v-tests
    xmake build codegen-tests
    c++ -std=c++20 -O2 -DNDEBUG -I"$EXTERNALS/glslang" -I"$WORK/ref/include" -I"$EXTERNALS/spirv-tools/include" \
        benchmark/glsl-compiler/corpus.cc "$NXR_TEST_RUN_DIR"/build/*/*/release/libglsl.a \
        "$NXR_TEST_RUN_DIR"/build/*/*/release/libglsl-*.a \
        "$WORK"/ref/glslang/*.a "$WORK/val/source/libSPIRV-Tools.a" -o "$WORK/worker"
'
rg --files -uu components -g '!**/.git/**' -g '*.{vert,frag,comp,tesc,tese,geom,mesh,task,rgen,rmiss,rahit,rchit,rcall,rint,glsl}' > "$WORK/files.txt"
python3 benchmark/glsl-compiler/run-corpus.py --worker "$WORK/worker" --list "$WORK/files.txt" --report "$WORK/results.jsonl.gz" --vulkan-report "$WORK/vulkan.jsonl.gz"
```

Repeat `--list` for newline-separated paths, `--archive` for lexical corpus ZIPs and
`--manifest` for JSON arrays with `id`, `source` or `source_b64`, and optional `stage`,
`default_version`, `profile` and `kind`. Static extraction of embedded strings is heuristic.
It does not run host code or supply application-specific bindings. The runner retains repeated
inputs, negative tests and incomplete templates. It treats preprocessing fixtures as compiler
inputs and does not compare their original token goldens.

Each gzip-compressed JSON line records a source digest, stage, fallback version and profile,
client mode and diagnostics. `reference` reports independent parse and single-stage link
success as 1, failure as 0, or an unavailable comparison as a dash. `frontend` records
the first local failure or `ok`. Backends only run for `ok`. SPIR-V validation uses Vulkan
1.2. GLSL and ESSL are recompiled at the parsed version in source mode. HLSL, MSL, C++
and JavaScript flags indicate generation only. A dash means the stage was skipped.
The exit code flags worker failures and unexpected compiler errors. Inspect the records
for disagreements, unsupported programs and validation failures even on a clean exit.

### Project integration

After building the worker, run the four production Vulkan generators on temporary copies.
The test requires a POSIX shell, Python, `spirv-val` and `glslangValidator`.

```sh
python3 benchmark/run-clean.py --glsl_compiler_only=y -m release -- sh -ec '
    xmake build glsl-vk
    python3 benchmark/glsl-compiler/check-project.py "$NXR_TEST_RUN_DIR"/build/*/*/release/glsl-vk "$WORK/worker"
'
```

Both compilers receive the same sources, defines and target environments. The local
compiler receives the original optimization flags. The glslang build above omits
the optimizer, so the test removes `-Os` from the reference command. The test validates
both binaries for the requested target and compares the interfaces described below.
The generated headers never replace the ones in the working tree.

### Reading the two reports

The first pass retains each case's client mode. For inputs that pass both frontends it also
asks glslang to produce Vulkan 1.2 SPIR-V from the unmodified source, without remapping
locations or bindings. Ordinary stages use SPIR-V 1.0 and ray and mesh stages use 1.4.
The optional second report repeats both compilations in Vulkan mode for all cases that
yielded independently validated reference binaries. The zero-based `id` joins both reports.
Use this second report for comparisons under the same client rules.

* `binary_comparison` distinguishes identical words, a difference only in the five-word
  header (`header-only`), and differing instructions (`different`). The remaining outcomes
  are `unavailable` for failed reference compilation, `reference-invalid` for a reference
  module rejected by the validator and `local-missing` for a missing or invalid local module.
* `slot_comparison` compares the execution model, literal local size, direct input/output
  locations with component and index, descriptor sets and bindings, push constants and direct scalar specialization IDs.
* `layout_comparison` compares the supported type trees for those variables, including
  scalar widths, signedness, vector and matrix dimensions, array lengths and strides,
  block member offsets, matrix strides, major order, member locations, components,
  indices, interpolation decorations and scalar specialization defaults. For explicitly captured user outputs,
  the comparison includes transform feedback mode, offset, buffer and stride. `empty` means neither side has
  any of those variables. Unresolved lengths and unsupported forms are `unavailable`.

These checks exclude built-in semantics, dynamic
execution modes, numerical equivalence and driver behavior. The worker never executes
external inputs. A matching layout is only one compatibility check.
