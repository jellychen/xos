#!/bin/sh
# Run the actual upstream and wrapper tests on guests without an Xmake installation.
set -eu

upstream=${1:?Pass the path to the verified mimalloc source tree}
build=$(mktemp -d "${TMPDIR:-/tmp}/mimalloc-tests.XXXXXXXX")
trap 'rm -rf "$build"' EXIT

cc=${CC:-cc}
cxx=${CXX:-c++}
override=no
set --
case "$(uname -s)" in
    FreeBSD|NetBSD|OpenBSD|DragonFly|Linux)
        override=yes
        set -- -DMI_MALLOC_OVERRIDE=1
        ;;
    AIX)
        if [ "${OBJECT_MODE:-32}" = 64 ]; then
            set -- -DMI_DEFAULT_VIRTUAL_ADDRESS_BITS=59
        fi
        ;;
esac

# The upstream release build uses the single translation unit src/static.c.
"$cc" -std=gnu11 -O2 -DNDEBUG -DMI_STATIC_LIB -DMI_PROFILE=0 -I"$upstream/include" \
    -c "$upstream/src/static.c" -o "$build/static.o" "$@"
ar rcs "$build/libmimalloc.a" "$build/static.o"
set --
if [ "$override" = yes ]; then
    set -- -DCOMMON_MIMALLOC_OVERRIDES_MALLOC
elif [ "$(uname -s)" = SunOS ]; then
    set -- -lrt
fi
"$cxx" -std=c++20 -O2 -pthread -I. -I"$upstream/include" common/mimalloc/*.cc \
    benchmark/mimalloc/allocator-tests.cc "$build/libmimalloc.a" "$@" -o "$build/api"
"$build/api"

if [ "$override" = yes ]; then
    "$cxx" -std=c++20 -O2 -pthread -Wl,-u,mi_version benchmark/mimalloc/link-tests.cc \
        "$build/libmimalloc.a" -o "$build/link"
    "$build/link"
fi
