# Gotcha Force for Windows

![G Red at the start of a battle: "Defeat enemy Gotcha Borgs!"](docs/images/battle-start.webp)

An unofficial native Windows version of *Gotcha Force* (Capcom, GameCube, 2003), made by static recompilation.
It is built on [Crosus97/gatcha-force](https://github.com/Crosus97/gatcha-force), whose native runtime does most of
the work; this project adds a playable Windows build on top of it.

**There is no game here, nor in the downloads.** You need your own disc image, USA (`GG4E08`) or Japanese
(`GG4J08`), as an `.iso` or `.rvz` file.

## How to play

1. Download the zip from [Releases](https://github.com/Quof/gacha-force/releases) and extract the whole folder
   somewhere you can write to, like your documents.
2. Put your disc image in its `iso` folder. Any file name will do.
3. Open `Gotcha Force.exe`. The first time, it translates the game from your disc and builds it on your computer.
   That takes from one to several minutes, depending on the processor, and is only done once.

Windows may warn that it does not know the program, because it is not signed. It needs 64-bit Windows 10 or 11 and
a graphics card with DirectX 12.

![G Red in the middle of an attack, seen from above](docs/images/attack.webp)

## What it adds

- **F1 menu**: controls, picture, sound, language, speed and saves, in English or Japanese.
- Keyboard and gamepads (up to four), all buttons can be changed, vibration.
- Internal resolution, antialiasing, texture filtering, full screen (F11), and widescreen that shows more at the sides.
- 60 FPS as in the original. Higher rates add pictures in between: experimental, with some minor visual distortions.
- English and Japanese texts and voices. With both discs, add the other language once from the menu; after that
  either disc is enough, and voices change without starting again.
- Saves in a memory card image that both languages share, with automatic backups.
- Fast forward (hold Tab), game speed, skipping the logos.

| GameCube | Xbox controller | Keyboard |
|---|---|---|
| Stick | Left stick | W A S D |
| A, B, X, Y | A, B, X, Y | K or Space, J, L, I |
| L, R | LT, RT | Q, E |
| Z | RB | U |
| START | Menu | Enter |
| D-pad | D-pad | Arrow keys |
| C stick | Right stick | Numeric pad 8 5 4 6 |

## State

Story battles, saves, both languages and the options above have been tried. Whole playthroughs, the later story and
local multiplayer have had little or no testing: reports are welcome in Issues. Only Windows is tested here.

## Building it

With [llvm-mingw](https://github.com/mstorsjo/llvm-mingw), CMake 3.25, Ninja, Python and Git:

```sh
git clone --recurse-submodules=lib/aurora --recurse-submodules=lib/DolRecomp https://github.com/Quof/gacha-force.git
cd gacha-force
cmake -S runtime -B build/win-mingw -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
ninja -C build/win-mingw gatcha-launcher gatcha_dolrecomp
tools/win/release.sh build/win-mingw <llvm-mingw folder> <output folder>
```

`-DGATCHA_ISO=<USA image>` and `-DGATCHA_ISO_JP=<Japanese image>` also build the game code, to develop without the
first-launch step. Nothing of the game goes into the repository. The parts:

- `runtime/launcher`: `Gotcha Force.exe`, which starts the runtime of the chosen language.
- `runtime/src`: the runtime. `codebuild.cpp` makes the game code on the player's computer; `gamedata.cpp` puts
  together the disc the game sees; `menu.cpp` is the F1 menu; `interpolate.cpp`, the pictures in between.
- `runtime/region`, `tools/region`: from the addresses of the USA version to those of the Japanese one.
- `patches`: changes to aurora and DolRecomp, applied to copies when configuring.

## Credits and licence

GPL-3.0-or-later (`LICENSE`). By [Crosus97](https://github.com/Crosus97/gatcha-force), with
[DolRecomp](https://github.com/ExpansionPak/DolRecomp), [aurora](https://github.com/encounter/aurora),
[Dawn](https://dawn.googlesource.com/dawn), [nod](https://github.com/encounter/nod),
[SDL](https://libsdl.org), [Dear ImGui](https://github.com/ocornut/imgui) and parts of
[Dolphin](https://dolphin-emu.org); the whole list is in `packaging/win/THIRD-PARTY.md`. The Windows changes of
this project were written with Claude Code.

*Gotcha Force* belongs to Capcom. This project has no relation with Capcom or Nintendo.

---

The original README of the project, in Spanish, follows. It describes its Linux and Steam Deck version.

# Gatcha Force

Port nativo no oficial de *Gotcha Force* (Capcom, GameCube, 2003) a PC mediante recompilación estática.

- Objetivo principal: Linux x86_64, para jugarlo en Steam Deck.
- Objetivo secundario: Windows x64.

El repositorio no contiene ningún dato del juego. Hace falta un dump propio del disco
(`GG4E08`, versión USA, revisión 0).

Ese ISO es lo único que necesita el proyecto. Todo, incluidas las mejoras (panorámico,
interfaz, ajustes), se construye en tu máquina a partir de él: no hace falta BIOS de GameCube,
ni ficheros de otros juegos, ni packs de texturas o audio de terceros.

## Cómo funciona

El objetivo es un port nativo, no recompilación más emulación:

1. [DolRecomp](https://github.com/ExpansionPak/DolRecomp) traduce el código PowerPC de `main.dol` a C.
   El resultado es un módulo nativo que se ejecuta sin emulación de CPU.
2. Las funciones del SDK de GameCube que hablan con el hardware (OS, DVD, PAD/SI, CARD,
   AI/DSP/AX, VI…) se sustituyen por versiones nativas.
3. Un renderizador propio traduce las órdenes GX del juego a Vulkan o D3D12, y un mezclador
   nativo sustituye al DSP.
4. No se emula el hardware de la consola: ni GPU, ni DSP, ni reloj de ciclos (CoreTiming).

El diseño está en `docs/RUNTIME-NATIVO.md`. El runtime nativo todavía no existe.

**Estado actual (0.0.4).** El módulo corre sobre
[ModernGekko](https://github.com/ExpansionPak/ModernGekko), que reutiliza el núcleo de Dolphin
(GPU, DSP, reloj e interrupciones emulados). Es un andamio temporal: sirve de referencia y para
seguir probando mientras se construye el runtime nativo, y se retirará.
En la Steam Deck va a 60 FPS en combate y en la demo de batalla. Lo consiguen dos parches a la
traducción de DolRecomp (`patches/DolRecomp/`), el salto del bucle ocioso del OS y el doble
núcleo de Dolphin (`docs/ANALISIS.md`, "hito 0").

La estructura y el `Makefile` vienen de
[ModernGekko-Template](https://github.com/ExpansionPak/ModernGekko-Template)
(commit `c2553a99`). Su README original está en `docs/PLANTILLA-ModernGekko.md`,
con las dependencias por sistema operativo y todas las variables del `Makefile`.

## Uso rápido

```sh
git clone --recurse-submodules https://github.com/Crosus97/gatcha-force.git
cd gatcha-force
mkdir iso   # ignorada por git
# copiar aquí "Gotcha Force (USA).iso"
tools/verify-iso.sh "iso/Gotcha Force (USA).iso"
make check
make run ISO="iso/Gotcha Force (USA).iso"
```

Las siguientes veces: `make run GAME=Gotcha-Force-USA`.

El primer `make` descarga los submódulos (ModernGekko trae varios cientos de MB del árbol de Dolphin)
y compila las herramientas. El pipeline completo todavía no se ha probado con este juego:
ver `docs/ROADMAP.md`.

## Mandos

Al arrancar, `gatcha-force` crea el perfil de GameCube para el mando conectado (Xbox,
PlayStation, Switch, Steam Deck y cualquiera que reconozca SDL3), en la carpeta de datos del
juego. Botones por letra: A→A, B→B, X→X, Y→Y, START→START, RB/R1→Z, gatillos→L/R, stick
izquierdo→stick, stick derecho→stick C, cruceta→cruceta. Para salir del juego con el mando:
**View/Back + LB/L1** mantenidos un segundo.

`gatcha-force --input-test` lista los mandos y dice a qué botón de GameCube va cada botón que
pulsas.

## Documentación

- `docs/ANALISIS.md`: análisis del disco y del ejecutable, prueba de recompilación, mandos y
  controles del juego.
- `docs/PRUEBA-STEAMDECK.md`: cómo probar una release en la Deck.
- `patches/README.md`: parches propios sobre los submódulos.
- `docs/ROADMAP.md`: fases del proyecto y estado.
- `docs/RUNTIME-NATIVO.md`: diseño del runtime nativo.
- `CLAUDE.md`: contexto para trabajar en el repo con Claude Code.

## Licencia

El código propio de Gatcha Force se distribuye bajo GPL-3.0-or-later (`LICENSE`).
DolRecomp y ModernGekko son GPL-3.0 (ModernGekko, GPL-3.0-or-later por derivar de Dolphin),
y el núcleo de Dolphin que incluye ModernGekko es GPL-2.0-or-later.
Cualquier binario que se distribuya enlazado con ModernGekko queda sujeto a la GPL-3.0.
Las releases llevan las licencias de todo lo que redistribuyen en `licenses/` y el resumen
en `THIRD-PARTY.md`.
*Gotcha Force* es propiedad de Capcom.
