#!/usr/bin/env bash
# Puts a playable copy of the MinGW build in a folder (Git Bash). It contains code translated from the
# player's own discs, and the language packs: for their use only, not for distribution.
# Usage: tools/win/package.sh <build folder> <output folder> <folder with en.gfpack and ja.gfpack> [pipeline_cache.db]
# Never touches saves/ or user/ in the output folder.
set -eu
build=$1 out=$2 packs=$3 cache=${4:-}
mkdir -p "$out/licenses" "$out/lang"
cp "$build/Gatcha Force.exe" "$out/"
for l in en ja; do
  llvm-strip -o "$out/gatcha-$l.dll" "$build/gatcha-$l.dll"
  cmp -s "$packs/$l.gfpack" "$out/lang/$l.gfpack" || cp "$packs/$l.gfpack" "$out/lang/"
done
for f in SDL3 nod webgpu_dawn dxcompiler dxil png16 zlib1; do cp "$build/$f.dll" "$out/"; done
cp "$build/font_ansi.bin" "$out/"
repo=$(cd "$(dirname "$0")/../.." && pwd)
cp "$build/font_ansi-LICENSE.txt" "$out/licenses/DroidSans-LICENSE.txt"
cp "$repo/LICENSE" "$out/licenses/GatchaForce-GPL-3.0.txt"
cp "$repo/packaging/THIRD-PARTY.md" "$out/licenses/"
cp "$repo/lib/aurora/LICENSE" "$out/licenses/aurora-LICENSE.txt"
cp "$build/_deps/imgui-src/LICENSE.txt" "$out/licenses/imgui-LICENSE.txt"
if [ -n "$cache" ]; then  # shaders seen in earlier sessions, compiled at start instead of in play
  python - "$cache" "$out/initial_pipeline_cache.db" <<'P'
import os, sqlite3, sys
if os.path.exists(sys.argv[2]): os.remove(sys.argv[2])
src, dst = sqlite3.connect(sys.argv[1]), sqlite3.connect(sys.argv[2])
src.backup(dst); dst.execute("pragma journal_mode=delete"); dst.close()
P
fi
