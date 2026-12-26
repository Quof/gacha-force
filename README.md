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
