# Destruction Derby (PC, Windows 95 S3D version) – modern PC fix

A fix for the **Windows 95 S3D version of Destruction Derby** (Psygnosis, 1995), the one bundled with **Diamond Stealth 3D 2000** (S3 ViRGE) graphics cards. It makes the game run on modern Windows with any graphics card:

- **No S3 card needed:** the game's S3 ViRGE renderer is replaced by a Direct3D 9 one.
- **High resolution** at your screen size, optional supersampling, **smooth texture filtering**.
- **Widescreen races** (wider view, nothing stretched; menus stay 4:3).
- **Smooth GPU-drawn road and grass** instead of the 320 x 200 software road.
- **Steady scenery and cars** (new in 1.1): walls, buildings and cars no longer wobble, and their textures no longer bend or shimmer.
- **Sharper menus** (new in 1.1): redrawn lettering and sharpened pictures on the menu pages.
- **Full-detail cars** at every distance.
- **No CD needed;** CD music plays from `MUSIC\TrackNN.wav` / `.mp3` files you rip from your CD.
- **Crash fix** for leaving the attract demo on Windows NT/10/11.

**This is a patch only.** No game files or music are included. It's a drop-in `AYAPI.DLL`, plus a file of differences for the menu pictures that only works together with your own copy of the game; `DD.EXE` isn't changed. The DOS version of the game isn't supported.

## Download

Get `DestructionDerbyFix-v1.1.zip` from the [**Releases**](https://github.com/Ma77i7yahu/destruction-derby-pc-fixes/releases/latest) page. It holds the installer and its README. Use `SHA256SUMS.txt` on the release page to check your download.

Full instructions and settings are in [docs/README-installer.md](docs/README-installer.md).

## Status

Tested on Windows 10 with an Nvidia card on a 120 Hz widescreen monitor: attract demo, menus, races on several tracks and the arena, fullscreen and windowed, music from files. The save page, joystick pages and multiplayer pages haven't been checked with the sharper menus. The installer ships the exact `AYAPI.DLL` that was tested; the source here rebuilds the same code (the timestamp differs).

## How it works

The game's 3D goes through `AYAPI.DLL`, an S3 library that takes PlayStation-style primitive lists (flat/Gouraud/textured triangles and quads, sprites, lines: 32 types) and draws them with the S3D toolkit on a ViRGE card. The replacement exports the same `AY*` functions and draws those primitives with Direct3D 9Ex. Because the DLL is loaded into the game, it also fixes the rest of the game in memory:

- **Card and CD checks:** the game's import table is hooked. The Diamond driver escape (`ExtEscape 0x8057`) answers "present", the Game/Data Directory registry values point at the exe folder, and the CD-audio MCI device is emulated, including the track-length copy check. Music comes from `MUSIC\TrackNN.wav|mp3`.
- **Crash:** the Win95 `cli`/`sti` helper at `0x4177C8` is turned into a `ret` (a privileged instruction on NT).
- **Road and grass:** the game paints them on the CPU, one scanline at a time, into a 320 x 200 buffer. The patch records each scanline's texture stepping, builds a 4096 x 4096 atlas from the track's block map, and draws the floor as perspective strips on the GPU instead (`floor.inc`).
- **Widescreen (Hor+):** the game keeps its 512 x 384 frame. The projection's x scale (`0x418803`, smoke `0x4198F6`) is narrowed by the screen aspect, so a wider view fits the frame, which is then shown full screen. The HUD textures are tagged and drawn un-stretched. The view-plane cull jumps for cars and scenery are removed and the near cut-off is relaxed so nothing pops out at the screen edges; broken polygons from objects behind the camera are dropped (`wide.inc`).
- **Steady models:** the game rounds every projected model corner to a whole pixel of its 512 x 384 frame and passes no depth, which makes scenery wobble and textures bend. The transform (`0x410010`) is repeated in floating point and the model draw calls in `0x4120CA` draw the same faces with exact positions, perspective-correct textures and near clipping. The game's own rounded values are left alone, so sorting and game logic don't change (`precise.inc`). Smoke, shadows and other sprites aren't covered.
- **Menu pictures:** the DLL recognises the game's own menu pictures by a hash of their pixels. `hdmenus.pak` holds only the difference between each sharper picture and the enlarged original, scrambled with a key made from the original's pixels, so it can't be turned back into pictures without the game (`hdpack.h`). A picture that isn't recognised is drawn as before.
- **Car detail:** the model level-of-detail walk at `0x41E4D4` always picks the full-detail model (`lod.inc`).
- **In-between frames (optional, off):** the game steps at 23.8 Hz but already extrapolates positions in its draw. The patch re-runs the draw at the exact sub-tick time with the game state saved and restored around it (`interp.inc`).

## What's in this repo

- `docs/README-installer.md`: the README that comes with the installer.
- `src/ayapi/`: the replacement `AYAPI.DLL` (`ayapi.c` and its `.inc` parts) and `build.sh` (MSYS2 `mingw-w64-i686-gcc` and `mingw-w64-i686-zlib`).
- `src/installer/`: the installer's C# source, its default `ayapi.ini` and `build.cmd` (.NET Framework 4 `csc`). Build the DLL first and copy its `AYAPI.DLL` here, along with `hdmenus.pak` from an installed copy; the installer embeds both.
- `src/tools/`: small Python research helpers (PE reader, call finder, Watcom type decoder) and `mkpack.c`, which writes `hdmenus.pak`.

## Licence

The code and documentation here are under the [MIT licence](LICENSE): reuse or port them freely, with credit. The game itself isn't covered.

## Disclaimer

This is an unofficial, fan-made patch. It isn't affiliated with or endorsed by Psygnosis, Sony, Reflections, S3 or Diamond Multimedia, and Destruction Derby is the property of its owners. No game files are distributed here. Use it at your own risk.
