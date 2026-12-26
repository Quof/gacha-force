#!/usr/bin/env bash
# Puts the public Windows release in a folder (Git Bash). It has nothing of the game: the program makes the
# rest on the player's computer from their disc (runtime/src/codebuild.cpp), with DolRecomp and the parts of
# llvm-mingw that this copies. Stops if something of the game got in.
# Usage: tools/win/release.sh <build folder> <llvm-mingw folder> <new output folder>
set -eu
build=$1 mingw=$2 out=$3
repo=$(cd "$(dirname "$0")/../.." && pwd)
[ ! -e "$out" ] || { echo "$out exists already"; exit 1; }
mkdir -p "$out/licenses" "$out/iso" "$out/build/module/GXRuntime" "$out/build/toolchain/bin"
export PATH="$mingw/bin:$PATH"

# The program
for f in "Gatcha Force.exe" gatcha-en.dll gatcha-ja.dll; do llvm-strip -o "$out/$f" "$build/$f"; done
for f in SDL3 nod webgpu_dawn dxcompiler dxil png16 zlib1; do cp "$build/$f.dll" "$out/"; done
cp "$build/font_ansi.bin" "$out/"
cp "$repo/packaging/win/README.txt" "$out/"
cp "$repo/packaging/win/iso.txt" "$out/iso/Put your disc image here.txt"

# What makes the code of the game
llvm-strip -o "$out/build/dolrecomp.exe" "$build/dolrecomp-build/dolrecomp.exe"
cp "$repo/runtime/sdk/GG4E08-hooks.txt" "$out/build/hooks-en.txt"
cp "$repo/runtime/sdk/GG4J08-hooks.txt" "$out/build/hooks-ja.txt"
cp "$repo/runtime/module/"{module_glue.c,gg4e08_module.h} "$out/build/module/"
cp -r "$repo/runtime/third_party/GXRuntime/"{include,src,LICENSE} "$out/build/module/GXRuntime/"

# The compiler: only the files that a library in C needs, asking clang and lld which ones.
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
tool() { cp "$mingw/bin/$1" "$out/build/toolchain/bin/"; }
for f in clang-23.exe ld.lld.exe libclang-cpp.dll libLLVM-23.dll libc++.dll libunwind.dll x86_64-w64-windows-gnu.cfg \
         mingw32-common.cfg; do tool "$f"; done
# lld is started with the name that clang looks for
cat > "$t/a.c" <<'C'
#include <immintrin.h>
#include <intrin.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
__declspec(dllexport) double f(double a, double b) { printf("%f", a); void* p = calloc(1, 9); free(p); return fma(a, b, a) + fmod(a, b) + ldexp(floor(a), 2); }
C
(cd "$t" && clang-23 -O2 -c a.c -o a.o -MD -MF a.d && clang-23 -shared -static -s -o a.dll a.o -Wl,--verbose > trace.txt 2>&1)
python - "$(cygpath -m "$mingw")" "$(cygpath -m "$t")" "$(cygpath -m "$out/build/toolchain")" <<'P'
import os, re, shutil, sys
root, t, out = sys.argv[1:]
root = os.path.realpath(root)
names = open(t + "/a.d", encoding="utf-8").read().replace("\\\n", " ").replace("\\ ", "\1").split()
names = [n.replace("\1", " ") for n in names]
names += re.findall(r"^ld\.lld: Reading (.*?)\r?$", open(t + "/trace.txt", encoding="utf-8").read(), re.M)
files = {os.path.realpath(n) for n in names if os.path.isfile(n)}
files = [f for f in files if os.path.normcase(f).startswith(os.path.normcase(root) + os.sep)]
if len(files) < 50:
    sys.exit("the list of files of the compiler is too short")
for f in files:
    to = os.path.join(out, os.path.relpath(f, root))
    os.makedirs(os.path.dirname(to), exist_ok=True)
    shutil.copyfile(f, to)
P

# Licences
cp "$repo/LICENSE" "$out/licenses/GatchaForce-GPL-3.0.txt"
cp "$repo/packaging/win/THIRD-PARTY.md" "$out/licenses/"
cp "$repo/lib/aurora/LICENSE" "$out/licenses/aurora-LICENSE.txt"
cp "$build/font_ansi-LICENSE.txt" "$out/licenses/DroidSans-LICENSE.txt"
cp "$build/dolrecomp-src/LICENSE" "$out/licenses/DolRecomp-LICENSE.txt" 2>/dev/null || cp "$repo/lib/DolRecomp/LICENSE" "$out/licenses/DolRecomp-LICENSE.txt"
cp "$mingw/LICENSE.TXT" "$out/licenses/LLVM-LICENSE.txt"
for f in "$mingw"/x86_64-w64-mingw32/share/mingw32/COPYING*; do cp "$f" "$out/licenses/mingw-w64-$(basename "$f" .txt).txt"; done
cp "$repo/packaging/licenses/"{Dawn,nod,DirectXShaderCompiler}-* "$out/licenses/"
d="$build/_deps"
for p in abseil-cpp:LICENSE fmt:LICENSE freetype:LICENSE.TXT imgui:LICENSE.txt nlohmann_json:LICENSE.MIT png:LICENSE \
         tracy:LICENSE xxhash:LICENSE zlib:LICENSE.md zstd:LICENSE; do
  cp "$d/${p%%:*}-src/${p#*:}" "$out/licenses/${p%%:*}-LICENSE.txt"
done
cp "$d"/sdl3_prebuilt-src/licenses/* "$out/licenses/" 2>/dev/null || cp -r "$d/sdl3_prebuilt-src/licenses" "$out/licenses/SDL3"

python "$repo/tools/win/check_release.py" "$out"
du -sh "$out"
