# What is in this download, and its licences

There is nothing of Gotcha Force here: no executable, archives, sound, textures or code made from the game.
The program makes `code-en.dll` or `code-ja.dll` (and, if asked to, the language packs) on the player's
computer from their own disc. There is no BIOS or IPL of the GameCube either.

The source code of the program is at https://github.com/Quof/gatcha-force-windows (GPL-3.0), a version of
https://github.com/Crosus97/gatcha-force. How each part is built is in `runtime/` and `tools/win/`.

| Component | Files | Licence | Source |
|---|---|---|---|
| Gatcha Force | `Gatcha Force.exe`, `gatcha-en.dll`, `gatcha-ja.dll`, `build/module/`, `build/hooks-*.txt` | GPL-3.0-or-later | https://github.com/Quof/gatcha-force-windows |
| GXRuntime (RecompCore, with patches) | `build/module/GXRuntime/` and the two libraries | GPL-3.0-or-later | https://github.com/ExpansionPak/RecompCore, `patches/DolRecomp/` |
| DolRecomp (with patches) | `build/dolrecomp.exe` | GPL-3.0 | https://github.com/ExpansionPak/DolRecomp, `patches/DolRecomp/` |
| Dolphin (sound mixing sums, adapted) | the two libraries | GPL-2.0-or-later | https://github.com/dolphin-emu/dolphin |
| aurora (with patches) | the two libraries | MIT | https://github.com/encounter/aurora, `patches/aurora/` |
| Dawn | `webgpu_dawn.dll` | BSD-3-Clause | https://github.com/encounter/dawn |
| DirectX Shader Compiler | `dxcompiler.dll`, `dxil.dll` | University of Illinois/NCSA; `dxil.dll`, Microsoft's terms for distributable code | https://github.com/microsoft/DirectXShaderCompiler |
| SDL 3 | `SDL3.dll` | zlib | https://github.com/libsdl-org/SDL |
| nod | `nod.dll` | MIT or Apache-2.0 | https://github.com/encounter/nod |
| libpng, zlib-ng | `png16.dll`, `zlib1.dll` | libpng-2.0, zlib | https://github.com/pnggroup/libpng, https://github.com/zlib-ng/zlib-ng |
| Dear ImGui, FreeType, {fmt}, Abseil, xxHash, Zstandard, Tracy, JSON for Modern C++ | the two libraries | MIT, FTL or GPL-2.0, MIT, Apache-2.0, BSD-2-Clause, BSD-3-Clause, BSD-3-Clause, MIT | see `packaging/THIRD-PARTY.md` in the source code |
| SQLite | the two libraries | public domain | https://sqlite.org |
| Droid Sans, as the system font of the console | `font_ansi.bin` | Apache-2.0 | https://github.com/google/fonts |
| LLVM, clang and lld 23.1.8, as packed by llvm-mingw | `build/toolchain/` | Apache-2.0 with LLVM exceptions | https://github.com/mstorsjo/llvm-mingw, https://github.com/llvm/llvm-project |
| mingw-w64 headers and libraries | `build/toolchain/include/`, `build/toolchain/x86_64-w64-mingw32/`; parts in all the programs | ZPL-2.1 and public domain, see its files | https://www.mingw-w64.org |

The texts of the licences are next to this file.
